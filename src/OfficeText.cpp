#include "OfficeText.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <sstream>

// miniz는 이 파일 안에서만 쓴다 (매크로가 다른 코드와 부딪히지 않게)
#define MINIZ_IMPLEMENTATION
#include "miniz_single.h"

namespace office {
namespace {

void appendUtf8(std::string& out, unsigned long cp) {
    if (cp < 0x80) {
        out += char(cp);
    } else if (cp < 0x800) {
        out += char(0xC0 | (cp >> 6));
        out += char(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += char(0xE0 | (cp >> 12));
        out += char(0x80 | ((cp >> 6) & 0x3F));
        out += char(0x80 | (cp & 0x3F));
    } else if (cp < 0x110000) {
        out += char(0xF0 | (cp >> 18));
        out += char(0x80 | ((cp >> 12) & 0x3F));
        out += char(0x80 | ((cp >> 6) & 0x3F));
        out += char(0x80 | (cp & 0x3F));
    }
}

// XML 글자 안의 &amp; &lt; &#44608; 같은 표기를 진짜 글자로
std::string decodeEntities(const char* s, size_t n) {
    std::string out;
    out.reserve(n);
    for (size_t i = 0; i < n;) {
        if (s[i] != '&') {
            out += s[i++];
            continue;
        }
        const char* semi = static_cast<const char*>(std::memchr(s + i, ';', std::min<size_t>(n - i, 12)));
        if (!semi) {
            out += s[i++];
            continue;
        }
        std::string ent(s + i + 1, semi);
        if (ent == "amp") out += '&';
        else if (ent == "lt") out += '<';
        else if (ent == "gt") out += '>';
        else if (ent == "quot") out += '"';
        else if (ent == "apos") out += '\'';
        else if (ent.size() > 1 && ent[0] == '#') {
            bool hex = ent[1] == 'x' || ent[1] == 'X';
            appendUtf8(out, std::strtoul(ent.c_str() + (hex ? 2 : 1), nullptr, hex ? 16 : 10));
        } else {
            out.append(s + i, semi + 1);
        }
        i = semi - s + 1;
    }
    return out;
}

// ---------------- 아주 작은 XML 읽개 ----------------
// 오피스 XML을 나무 모양으로 읽는다 (이름공간 접두사는 "p:sp"처럼 이름 그대로 둔다).
// 글자는 필요한 태그(…:t, wp:posOffset)에만 담아 메모리를 아낀다
struct XNode {
    std::string name;
    std::vector<std::pair<std::string, std::string>> attrs;
    std::vector<XNode> kids;
    std::string text;

    const XNode* child(const char* n) const {
        for (auto& k : kids)
            if (k.name == n) return &k;
        return nullptr;
    }
    const XNode* path(std::initializer_list<const char*> names) const {
        const XNode* cur = this;
        for (const char* n : names)
            if (!(cur = cur->child(n))) return nullptr;
        return cur;
    }
    std::string attr(const char* n) const {
        for (auto& [k, v] : attrs)
            if (k == n) return v;
        return {};
    }
};

class XmlReader {
public:
    explicit XmlReader(const std::string& s) : s_(s) {}
    XNode read() {
        XNode root;
        root.name = "#doc";
        content(root, 0);
        return root;
    }

private:
    static bool keepsText(const std::string& name) {
        return (name.size() > 2 && name.compare(name.size() - 2, 2, ":t") == 0) || name == "wp:posOffset";
    }
    void content(XNode& parent, int depth) {
        const bool keep = keepsText(parent.name);
        while (i_ < s_.size()) {
            if (s_[i_] != '<') {
                size_t lt = s_.find('<', i_);
                if (lt == std::string::npos) lt = s_.size();
                if (keep) parent.text += decodeEntities(s_.data() + i_, lt - i_);
                i_ = lt;
                continue;
            }
            if (s_.compare(i_, 4, "<!--") == 0) {
                size_t e = s_.find("-->", i_ + 4);
                i_ = e == std::string::npos ? s_.size() : e + 3;
                continue;
            }
            if (s_.compare(i_, 9, "<![CDATA[") == 0) {
                size_t e = s_.find("]]>", i_ + 9);
                if (e == std::string::npos) e = s_.size();
                if (keep) parent.text.append(s_, i_ + 9, e - i_ - 9);
                i_ = std::min(s_.size(), e + 3);
                continue;
            }
            if (i_ + 1 < s_.size() && (s_[i_ + 1] == '?' || s_[i_ + 1] == '!')) {
                size_t e = s_.find('>', i_);
                i_ = e == std::string::npos ? s_.size() : e + 1;
                continue;
            }
            if (i_ + 1 < s_.size() && s_[i_ + 1] == '/') {  // 부모의 닫는 태그
                size_t e = s_.find('>', i_);
                i_ = e == std::string::npos ? s_.size() : e + 1;
                return;
            }
            XNode n;
            bool selfClose = false;
            if (!startTag(n, selfClose)) return;
            // 너무 깊은 XML(망가졌거나 악의적인 파일)은 더 내려가지 않고 형제로 읽는다 (스택이 넘치지 않게)
            if (!selfClose && depth < 256) content(n, depth + 1);
            parent.kids.push_back(std::move(n));
        }
    }
    bool startTag(XNode& n, bool& selfClose) {
        auto space = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
        size_t j = i_ + 1;
        while (j < s_.size() && !space(s_[j]) && s_[j] != '>' && s_[j] != '/') ++j;
        n.name = s_.substr(i_ + 1, j - i_ - 1);
        for (;;) {
            while (j < s_.size() && space(s_[j])) ++j;
            if (j >= s_.size()) return i_ = s_.size(), false;
            if (s_[j] == '>') {
                ++j;
                break;
            }
            if (s_[j] == '/') {
                selfClose = true;
                size_t e = s_.find('>', j);
                j = e == std::string::npos ? s_.size() : e + 1;
                break;
            }
            size_t eq = s_.find('=', j);
            if (eq == std::string::npos) return i_ = s_.size(), false;
            size_t keyEnd = eq;
            while (keyEnd > j && space(s_[keyEnd - 1])) --keyEnd;
            std::string key = s_.substr(j, keyEnd - j);
            size_t q = eq + 1;
            while (q < s_.size() && space(s_[q])) ++q;
            if (q >= s_.size() || (s_[q] != '"' && s_[q] != '\'')) return i_ = s_.size(), false;
            size_t qe = s_.find(s_[q], q + 1);
            if (qe == std::string::npos) return i_ = s_.size(), false;
            n.attrs.emplace_back(std::move(key), decodeEntities(s_.data() + q + 1, qe - q - 1));
            j = qe + 1;
        }
        i_ = j;
        return true;
    }

    const std::string& s_;
    size_t i_ = 0;
};

// ---------------- 문서 안 파일 ----------------

// "ppt/slides/slide12.xml" → 12, 슬라이드 파일이 아니면 -1 (slideLayout 등은 제외)
int slideNumber(const char* name) {
    static const char kPrefix[] = "ppt/slides/slide";
    if (std::strncmp(name, kPrefix, sizeof kPrefix - 1) != 0) return -1;
    const char* p = name + sizeof kPrefix - 1;
    if (*p < '0' || *p > '9') return -1;
    int n = 0;
    while (*p >= '0' && *p <= '9') n = n * 10 + (*p++ - '0');
    return std::strcmp(p, ".xml") == 0 ? n : -1;
}

// 압축을 풀었을 때 이보다 큰 XML은 읽지 않는다 (압축 폭탄처럼 풀면 엄청 커지는 파일 막기)
constexpr size_t kMaxPart = 64ull * 1024 * 1024;

std::string extract(mz_zip_archive& zip, mz_uint index) {
    mz_zip_archive_file_stat st;
    if (!mz_zip_reader_file_stat(&zip, index, &st) || st.m_uncomp_size > kMaxPart) return {};
    size_t size = 0;
    void* p = mz_zip_reader_extract_to_heap(&zip, index, &size, 0);
    if (!p) return {};
    std::string s(static_cast<char*>(p), size);
    mz_free(p);
    return s;
}

std::string extractByName(mz_zip_archive& zip, const std::string& name) {
    int idx = mz_zip_reader_locate_file(&zip, name.c_str(), nullptr, 0);
    return idx < 0 ? std::string() : extract(zip, mz_uint(idx));
}

// "ppt/slides/" + "../media/image1.png" → "ppt/media/image1.png"
std::string resolvePath(const std::string& baseDir, const std::string& target) {
    if (!target.empty() && target[0] == '/') return target.substr(1);
    std::vector<std::string> parts;
    std::istringstream in(baseDir + target);
    for (std::string seg; std::getline(in, seg, '/');) {
        if (seg.empty() || seg == ".") continue;
        if (seg == "..") {
            if (!parts.empty()) parts.pop_back();
        } else {
            parts.push_back(seg);
        }
    }
    std::string out;
    for (auto& p : parts) out += (out.empty() ? "" : "/") + p;
    return out;
}

std::string readableSize(uint64_t b) {
    char buf[32];
    if (b < 1024) std::snprintf(buf, sizeof buf, "%lluB", (unsigned long long)b);
    else if (b < 1024 * 1024) std::snprintf(buf, sizeof buf, "%.1fKB", b / 1024.0);
    else std::snprintf(buf, sizeof buf, "%.1fMB", b / (1024.0 * 1024));
    return buf;
}

// 문서 한 부분(슬라이드 하나 / 본문)을 읽을 때 같이 들고 다니는 것
struct Part {
    mz_zip_archive* zip;
    std::string dir;                          // 이 XML이 있는 폴더 ("ppt/slides/")
    std::map<std::string, std::string> rels;  // 관계 Id → 대상 (그림 파일 찾기용)
    std::string prefix;                       // 줄 앞에 붙일 것 ("[2장] ")
    std::vector<std::string>* lines;
    int tables = 0;
};

void loadRels(Part& part, const std::string& xmlName) {
    auto slash = xmlName.find_last_of('/');
    part.dir = xmlName.substr(0, slash + 1);
    std::string rels = extractByName(*part.zip, part.dir + "_rels/" + xmlName.substr(slash + 1) + ".rels");
    if (rels.empty()) return;
    XNode root = XmlReader(rels).read();
    if (const XNode* r = root.child("Relationships"))
        for (auto& k : r->kids)
            if (k.name == "Relationship") part.rels[k.attr("Id")] = k.attr("Target");
}

// 그림 파일 이름 · 크기 (바꿔 끼운 그림을 알아보게)
std::string mediaOf(const Part& part, const std::string& rid) {
    auto it = part.rels.find(rid);
    if (it == part.rels.end()) return {};
    std::string path = resolvePath(part.dir, it->second);
    std::string name = path.substr(path.find_last_of('/') + 1);
    int idx = mz_zip_reader_locate_file(part.zip, path.c_str(), nullptr, 0);
    mz_zip_archive_file_stat st;
    if (idx < 0 || !mz_zip_reader_file_stat(part.zip, mz_uint(idx), &st)) return name;
    return name + " " + readableSize(st.m_uncomp_size);
}

// ---------------- 글자 ----------------

// 문단 안의 글자 (탭은 탭 글자). 그림 · 도형 · 글상자 안의 글자는 따로 보여 주니 건너뛴다
void gatherText(const XNode& n, const std::string& t, const std::string& tab, std::string& out) {
    for (auto& k : n.kids) {
        if (k.name == t) out += k.text;
        else if (k.name == tab) out += '\t';
        else if (k.name == "w:drawing" || k.name == "mc:AlternateContent" || k.name == "w:pict" ||
                 k.name == "w:object" || k.name == "w:txbxContent")
            continue;
        else gatherText(k, t, tab, out);
    }
}

std::string paraText(const XNode& p, char ns) {
    std::string out;
    gatherText(p, std::string(1, ns) + ":t", std::string(1, ns) + ":tab", out);
    return out;
}

// ---------------- 도형 · 그림 · 표 설명 ----------------

std::string cm(double emu) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.1f", emu / 360000.0);  // 1cm = 360000 EMU
    return buf;
}

long long num(const XNode* n, const char* a) { return n ? std::atoll(n->attr(a).c_str()) : 0; }

std::string geomName(const std::string& prst) {
    static const std::map<std::string, std::string> k = {
        {"rect", "직사각형"},
        {"roundRect", "둥근 직사각형"},
        {"ellipse", "타원"},
        {"triangle", "삼각형"},
        {"rtTriangle", "직각 삼각형"},
        {"diamond", "다이아몬드"},
        {"parallelogram", "평행 사변형"},
        {"trapezoid", "사다리꼴"},
        {"pentagon", "오각형"},
        {"hexagon", "육각형"},
        {"octagon", "팔각형"},
        {"star4", "별(4)"},
        {"star5", "별(5)"},
        {"star6", "별(6)"},
        {"rightArrow", "오른쪽 화살표"},
        {"leftArrow", "왼쪽 화살표"},
        {"upArrow", "위쪽 화살표"},
        {"downArrow", "아래쪽 화살표"},
        {"leftRightArrow", "양쪽 화살표"},
        {"chevron", "갈매기형"},
        {"homePlate", "오각형 화살표"},
        {"line", "선"},
        {"straightConnector1", "직선"},
        {"bentConnector3", "꺾인 연결선"},
        {"curvedConnector3", "곡선 연결선"},
        {"heart", "하트"},
        {"cloud", "구름"},
        {"plus", "더하기"},
        {"donut", "도넛"},
        {"can", "원통"},
        {"cube", "정육면체"},
        {"smileyFace", "웃는 얼굴"},
        {"wedgeRectCallout", "말풍선"},
        {"wedgeRoundRectCallout", "둥근 말풍선"},
        {"wedgeEllipseCallout", "타원 말풍선"},
        {"flowChartProcess", "순서도: 처리"},
        {"flowChartDecision", "순서도: 판단"},
        {"flowChartTerminator", "순서도: 단말"},
    };
    auto it = k.find(prst);
    return it == k.end() ? prst : it->second;
}

std::string colorOf(const XNode& fill) {
    if (auto* c = fill.child("a:srgbClr")) {
        std::string v = c->attr("val");
        for (char& ch : v) ch = char(std::toupper(static_cast<unsigned char>(ch)));
        return "#" + v;
    }
    if (auto* c = fill.child("a:schemeClr")) {
        static const std::map<std::string, std::string> k = {
            {"accent1", "강조 1"}, {"accent2", "강조 2"}, {"accent3", "강조 3"}, {"accent4", "강조 4"},
            {"accent5", "강조 5"}, {"accent6", "강조 6"}, {"tx1", "글자 1"},    {"tx2", "글자 2"},
            {"bg1", "배경 1"},     {"bg2", "배경 2"},     {"dk1", "어두운 1"},  {"dk2", "어두운 2"},
            {"lt1", "밝은 1"},     {"lt2", "밝은 2"}};
        auto it = k.find(c->attr("val"));
        return "테마 색 " + (it == k.end() ? c->attr("val") : it->second);
    }
    if (auto* c = fill.child("a:sysClr")) return "#" + c->attr("lastClr");
    if (auto* c = fill.child("a:prstClr")) return c->attr("val");
    return "색";
}

// 도형 속성(spPr): 모양 · 채우기 · 선
void styleParts(const XNode* spPr, bool withGeom, std::vector<std::string>& parts) {
    if (!spPr) return;
    if (withGeom) {
        if (auto* g = spPr->child("a:prstGeom")) parts.push_back(geomName(g->attr("prst")));
        else if (spPr->child("a:custGeom")) parts.push_back("자유형");
    }
    if (auto* f = spPr->child("a:solidFill")) parts.push_back("채우기 " + colorOf(*f));
    else if (spPr->child("a:noFill")) parts.push_back("채우기 없음");
    else if (spPr->child("a:gradFill")) parts.push_back("채우기 그라데이션");
    else if (spPr->child("a:blipFill")) parts.push_back("채우기 그림");
    else if (spPr->child("a:pattFill")) parts.push_back("채우기 무늬");
    if (auto* ln = spPr->child("a:ln")) {
        if (auto* f = ln->child("a:solidFill")) parts.push_back("선 " + colorOf(*f));
        else if (ln->child("a:noFill")) parts.push_back("선 없음");
    }
}

// 그룹 안 도형의 좌표는 그룹 기준이라 슬라이드 기준으로 바꿔 준다
struct Transform {
    double ox = 0, oy = 0, cx = 0, cy = 0, sx = 1, sy = 1;
    double x(double v) const { return ox + (v - cx) * sx; }
    double y(double v) const { return oy + (v - cy) * sy; }
};

// 위치 · 크기 · 회전 · 뒤집기
void boxParts(const XNode* xfrm, const Transform& tf, std::vector<std::string>& parts) {
    if (!xfrm) return;
    const XNode *off = xfrm->child("a:off"), *ext = xfrm->child("a:ext");
    if (off) parts.push_back("위치 " + cm(tf.x(num(off, "x"))) + ", " + cm(tf.y(num(off, "y"))) + "cm");
    if (ext) parts.push_back("크기 " + cm(num(ext, "cx") * tf.sx) + "×" + cm(num(ext, "cy") * tf.sy) + "cm");
    if (long long rot = std::atoll(xfrm->attr("rot").c_str())) {
        char buf[32];
        std::snprintf(buf, sizeof buf, "회전 %g°", rot / 60000.0);
        parts.push_back(buf);
    }
    if (xfrm->attr("flipH") == "1") parts.push_back("좌우 뒤집음");
    if (xfrm->attr("flipV") == "1") parts.push_back("상하 뒤집음");
}

std::string join(const std::vector<std::string>& parts) {
    std::string out;
    for (auto& p : parts) out += (out.empty() ? "" : " · ") + p;
    return out;
}

void objectLine(Part& part, const std::vector<std::string>& parts) {
    part.lines->push_back(part.prefix + kObjectMark + join(parts));
}

// 이름이 "p:nv"로 시작하는 자식(p:nvSpPr, p:nvPicPr …)
const XNode* nvOf(const XNode& n) {
    for (auto& k : n.kids)
        if (k.name.compare(0, 4, "p:nv") == 0) return &k;
    return nullptr;
}

std::string quoted(const std::string& s) { return "\"" + s + "\""; }

// ---------------- pptx ----------------

void slideTable(Part& part, const XNode& tbl, const std::string& name, const XNode* xfrm, const Transform& tf) {
    size_t cols = 0, rows = 0;
    if (auto* g = tbl.child("a:tblGrid"))
        for (auto& k : g->kids) cols += k.name == "a:gridCol";
    for (auto& k : tbl.kids) rows += k.name == "a:tr";
    std::vector<std::string> parts = {"표 " + quoted(name), std::to_string(rows) + "행 × " + std::to_string(cols) + "열"};
    boxParts(xfrm, tf, parts);
    objectLine(part, parts);
    int r = 0;
    for (auto& tr : tbl.kids) {
        if (tr.name != "a:tr") continue;
        ++r;
        int c = 0;
        for (auto& tc : tr.kids) {
            if (tc.name != "a:tc") continue;
            ++c;
            if (tc.attr("hMerge") == "1" || tc.attr("vMerge") == "1") continue;  // 합친 칸의 나머지
            std::string text;
            if (auto* body = tc.child("a:txBody"))
                for (auto& p : body->kids)
                    if (p.name == "a:p")
                        if (std::string t = paraText(p, 'a'); !t.empty()) text += (text.empty() ? "" : " / ") + t;
            if (!text.empty())
                part.lines->push_back(part.prefix + "표 " + quoted(name) + " " + std::to_string(r) + "행 " +
                                      std::to_string(c) + "열: " + text);
        }
    }
}

void slideTree(Part& part, const XNode& tree, const Transform& tf) {
    for (auto& k : tree.kids) {
        const XNode* nv = nvOf(k);
        const XNode* cNvPr = nv ? nv->child("p:cNvPr") : nullptr;
        const std::string name = cNvPr ? cNvPr->attr("name") : "";
        if (k.name == "p:sp") {
            const XNode* spPr = k.child("p:spPr");
            const XNode* xfrm = spPr ? spPr->child("a:xfrm") : nullptr;
            const bool placeholder = nv && nv->path({"p:nvPr", "p:ph"});
            const XNode* cNvSpPr = nv ? nv->child("p:cNvSpPr") : nullptr;
            const bool textBox = cNvSpPr && cNvSpPr->attr("txBox") == "1";
            std::vector<std::string> texts;
            if (auto* body = k.child("p:txBody"))
                for (auto& p : body->kids)
                    if (p.name == "a:p")
                        if (std::string t = paraText(p, 'a'); !t.empty()) texts.push_back(t);
            // 자리를 직접 정한 도형이거나, 글자 없는 도형만 줄로 (제목 · 본문 개체 틀은 글자 줄로 충분)
            if (xfrm || (texts.empty() && !placeholder)) {
                std::vector<std::string> parts = {
                    (placeholder ? "개체 틀 " : textBox ? "텍스트 상자 " : "도형 ") + quoted(name)};
                styleParts(spPr, !textBox, parts);
                boxParts(xfrm, tf, parts);
                objectLine(part, parts);
            }
            for (auto& t : texts) part.lines->push_back(part.prefix + t);
        } else if (k.name == "p:pic") {
            const XNode* spPr = k.child("p:spPr");
            std::vector<std::string> parts = {"그림 " + quoted(name)};
            boxParts(spPr ? spPr->child("a:xfrm") : nullptr, tf, parts);
            if (auto* blip = k.path({"p:blipFill", "a:blip"}))
                if (std::string m = mediaOf(part, blip->attr("r:embed")); !m.empty()) parts.push_back(m);
            objectLine(part, parts);
        } else if (k.name == "p:graphicFrame") {
            const XNode* xfrm = k.child("p:xfrm");
            const XNode* gd = k.path({"a:graphic", "a:graphicData"});
            const std::string uri = gd ? gd->attr("uri") : "";
            if (const XNode* tbl = gd ? gd->child("a:tbl") : nullptr) {
                slideTable(part, *tbl, name, xfrm, tf);
                continue;
            }
            std::vector<std::string> parts = {(uri.find("chart") != std::string::npos     ? "차트 "
                                               : uri.find("diagram") != std::string::npos ? "SmartArt "
                                                                                          : "개체 ") +
                                              quoted(name)};
            boxParts(xfrm, tf, parts);
            objectLine(part, parts);
        } else if (k.name == "p:cxnSp") {
            const XNode* spPr = k.child("p:spPr");
            std::vector<std::string> parts = {"연결선 " + quoted(name)};
            styleParts(spPr, true, parts);
            boxParts(spPr ? spPr->child("a:xfrm") : nullptr, tf, parts);
            objectLine(part, parts);
        } else if (k.name == "p:grpSp") {
            const XNode* xfrm = k.path({"p:grpSpPr", "a:xfrm"});
            std::vector<std::string> parts = {"그룹 " + quoted(name)};
            boxParts(xfrm, tf, parts);
            objectLine(part, parts);
            Transform inner = tf;
            if (xfrm) {
                const XNode *off = xfrm->child("a:off"), *ext = xfrm->child("a:ext");
                const XNode *chOff = xfrm->child("a:chOff"), *chExt = xfrm->child("a:chExt");
                inner.ox = tf.x(num(off, "x"));
                inner.oy = tf.y(num(off, "y"));
                inner.cx = double(num(chOff, "x"));
                inner.cy = double(num(chOff, "y"));
                const double cw = double(num(chExt, "cx")), ch = double(num(chExt, "cy"));
                inner.sx = cw > 0 ? num(ext, "cx") * tf.sx / cw : tf.sx;
                inner.sy = ch > 0 ? num(ext, "cy") * tf.sy / ch : tf.sy;
            }
            slideTree(part, k, inner);
        } else if (k.name == "mc:AlternateContent") {
            if (auto* choice = k.child("mc:Choice")) slideTree(part, *choice, tf);
        }
    }
}

// ---------------- docx ----------------

void docBlocks(Part& part, const XNode& container);

void docDrawing(Part& part, const XNode& drawing) {
    const XNode* holder = drawing.child("wp:inline");
    const bool inlined = holder != nullptr;
    if (!holder) holder = drawing.child("wp:anchor");
    if (!holder) return;
    const XNode* docPr = holder->child("wp:docPr");
    const std::string name = docPr ? docPr->attr("name") : "";
    const XNode* gd = holder->path({"a:graphic", "a:graphicData"});
    const std::string uri = gd ? gd->attr("uri") : "";
    const XNode* wsp = gd ? gd->child("wps:wsp") : nullptr;
    const std::string kind = uri.find("/picture") != std::string::npos                ? "그림 "
                             : wsp                                                     ? "도형 "
                             : uri.find("chart") != std::string::npos                  ? "차트 "
                             : uri.find("wordprocessingGroup") != std::string::npos    ? "그룹 "
                             : uri.find("wordprocessingCanvas") != std::string::npos   ? "그리기 캔버스 "
                             : uri.find("diagram") != std::string::npos                ? "SmartArt "
                                                                                       : "개체 ";
    std::vector<std::string> parts = {kind + quoted(name)};
    if (wsp) styleParts(wsp->child("wps:spPr"), true, parts);
    if (inlined) {
        parts.push_back("글 안");
    } else {  // 떠 있는 개체: 기준(쪽 · 여백 · 문단)에서 얼마나 떨어졌는지
        const XNode* h = holder->path({"wp:positionH", "wp:posOffset"});
        const XNode* v = holder->path({"wp:positionV", "wp:posOffset"});
        if (h && v) parts.push_back("위치 " + cm(std::atof(h->text.c_str())) + ", " + cm(std::atof(v->text.c_str())) + "cm");
        else parts.push_back("떠 있음");
    }
    if (const XNode* ext = holder->child("wp:extent"))
        parts.push_back("크기 " + cm(double(num(ext, "cx"))) + "×" + cm(double(num(ext, "cy"))) + "cm");
    if (const XNode* blip = gd ? gd->path({"pic:pic", "pic:blipFill", "a:blip"}) : nullptr)
        if (std::string m = mediaOf(part, blip->attr("r:embed")); !m.empty()) parts.push_back(m);
    objectLine(part, parts);
    // 도형 안 글상자의 글자
    if (const XNode* box = wsp ? wsp->path({"wps:txbx", "w:txbxContent"}) : nullptr) {
        std::vector<std::string> sub;
        Part inner = part;
        inner.lines = &sub;
        docBlocks(inner, *box);
        part.tables = inner.tables;
        for (auto& l : sub) part.lines->push_back(part.prefix + kind + quoted(name) + " 글자: " + l.substr(part.prefix.size()));
    }
}

// 문단 안에 박힌 그림 · 도형 찾기 (mc:AlternateContent는 새 형식(Choice)만, 옛 형식(Fallback)은 같은 것의 복사본)
void docInlineObjects(Part& part, const XNode& n) {
    for (auto& k : n.kids) {
        if (k.name == "w:drawing") docDrawing(part, k);
        else if (k.name == "mc:AlternateContent") {
            if (auto* choice = k.child("mc:Choice")) docInlineObjects(part, *choice);
        } else if (k.name == "w:pict") {  // 옛 형식(VML) 글상자: 안의 글자만
            std::function<void(const XNode&)> paras = [&](const XNode& x) {
                for (auto& c : x.kids) {
                    if (c.name == "w:p") {
                        if (std::string t = paraText(c, 'w'); !t.empty()) part.lines->push_back(part.prefix + t);
                    } else {
                        paras(c);
                    }
                }
            };
            paras(k);
        } else if (k.name != "w:txbxContent") {
            docInlineObjects(part, k);
        }
    }
}

void docTable(Part& part, const XNode& tbl) {
    const int n = ++part.tables;
    size_t cols = 0, rows = 0;
    if (auto* g = tbl.child("w:tblGrid"))
        for (auto& k : g->kids) cols += k.name == "w:gridCol";
    for (auto& k : tbl.kids) rows += k.name == "w:tr";
    const std::string label = "표 " + std::to_string(n);
    objectLine(part, {label, std::to_string(rows) + "행 × " + std::to_string(cols) + "열"});
    int r = 0;
    for (auto& tr : tbl.kids) {
        if (tr.name != "w:tr") continue;
        ++r;
        int c = 0;
        for (auto& tc : tr.kids) {
            if (tc.name != "w:tc") continue;
            ++c;
            const XNode* vm = tc.path({"w:tcPr", "w:vMerge"});
            if (vm && vm->attr("w:val") != "restart") continue;  // 위 칸과 합친 칸
            std::string text;
            std::vector<std::string> inner;  // 칸 안의 그림 · 표
            Part sub = part;
            sub.lines = &inner;
            for (auto& k : tc.kids) {
                if (k.name == "w:p") {
                    if (std::string t = paraText(k, 'w'); !t.empty()) text += (text.empty() ? "" : " / ") + t;
                    docInlineObjects(sub, k);
                } else if (k.name == "w:tbl") {
                    docTable(sub, k);
                }
            }
            part.tables = sub.tables;
            if (!text.empty())
                part.lines->push_back(part.prefix + label + " " + std::to_string(r) + "행 " + std::to_string(c) + "열: " + text);
            part.lines->insert(part.lines->end(), inner.begin(), inner.end());
        }
    }
}

void docBlocks(Part& part, const XNode& container) {
    for (auto& k : container.kids) {
        if (k.name == "w:p") {
            if (std::string t = paraText(k, 'w'); !t.empty()) part.lines->push_back(part.prefix + t);
            docInlineObjects(part, k);
        } else if (k.name == "w:tbl") {
            docTable(part, k);
        } else if (k.name == "w:sdt") {  // 콘텐츠 컨트롤: 안쪽을 그대로
            if (auto* c = k.child("w:sdtContent")) docBlocks(part, *c);
        } else if (k.name == "w:customXml" || k.name == "w:smartTag") {
            docBlocks(part, k);
        }
    }
}

}  // namespace

Kind kindOf(const std::string& name) {
    auto dot = name.find_last_of('.');
    if (dot == std::string::npos) return Kind::None;
    std::string ext = name.substr(dot + 1);
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return std::tolower(c); });
    return ext == "pptx" ? Kind::Pptx : ext == "docx" ? Kind::Docx : Kind::None;
}

std::optional<std::string> textFromBytes(Kind kind, const std::string& bytes) {
    if (kind == Kind::None || bytes.empty()) return std::nullopt;
    mz_zip_archive zip;
    std::memset(&zip, 0, sizeof zip);
    if (!mz_zip_reader_init_mem(&zip, bytes.data(), bytes.size(), 0)) return std::nullopt;  // 저장 도중 · 깨진 파일

    std::vector<std::string> lines;
    bool ok = true;
    if (kind == Kind::Pptx) {
        std::vector<std::pair<int, mz_uint>> slides;  // (장 번호, ZIP 안 위치)
        mz_uint count = mz_zip_reader_get_num_files(&zip);
        for (mz_uint i = 0; i < count; ++i) {
            mz_zip_archive_file_stat st;
            if (!mz_zip_reader_file_stat(&zip, i, &st)) continue;
            int n = slideNumber(st.m_filename);
            if (n > 0) slides.push_back({n, i});
        }
        std::sort(slides.begin(), slides.end());
        ok = !slides.empty();  // 장이 하나도 없으면 저장 도중으로 본다
        lines.push_back("슬라이드 " + std::to_string(slides.size()) + "장");
        for (auto& [n, idx] : slides) {
            Part part{&zip, {}, {}, "[" + std::to_string(n) + "장] ", &lines};
            loadRels(part, "ppt/slides/slide" + std::to_string(n) + ".xml");
            XNode root = XmlReader(extract(zip, idx)).read();
            if (const XNode* tree = root.path({"p:sld", "p:cSld", "p:spTree"})) slideTree(part, *tree, Transform{});
        }
    } else {
        int idx = mz_zip_reader_locate_file(&zip, "word/document.xml", nullptr, 0);
        ok = idx >= 0;
        if (ok) {
            Part part{&zip, {}, {}, "", &lines};
            loadRels(part, "word/document.xml");
            XNode root = XmlReader(extract(zip, mz_uint(idx))).read();
            if (const XNode* body = root.path({"w:document", "w:body"})) docBlocks(part, *body);
        }
    }
    mz_zip_reader_end(&zip);
    if (!ok) return std::nullopt;

    std::string out;
    for (auto& l : lines) out += l + '\n';
    return out;
}

std::optional<std::string> textOfFile(const std::string& path) {
    Kind kind = kindOf(path);
    if (kind == Kind::None) return std::nullopt;
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return std::nullopt;
    auto size = in.tellg();
    if (size < 0 || size_t(size) > kMaxBytes) return std::nullopt;
    in.seekg(0);
    std::string bytes(size_t(size), '\0');
    if (!in.read(bytes.data(), size)) return std::nullopt;
    return textFromBytes(kind, bytes);
}

int slideCount(const std::string& text) {
    static const char kHead[] = "슬라이드 ";
    if (text.compare(0, sizeof kHead - 1, kHead) != 0) return -1;
    return std::atoi(text.c_str() + sizeof kHead - 1);
}

// ---------------- 바뀐 것 요약 (실시간 설명용) ----------------

namespace {
// "[2장] ▸ 도형 "사각형 3" · 직사각형 · …" → 개체 줄이면 표시 이름("[2장] 도형 "사각형 3"")을 돌려준다
std::optional<std::string> objectKey(const std::string& line) {
    size_t at = 0;
    if (!line.empty() && line[0] == '[') {
        size_t close = line.find("] ");
        if (close == std::string::npos) return std::nullopt;
        at = close + 2;
    }
    const std::string mark = kObjectMark;
    if (line.compare(at, mark.size(), mark) != 0) return std::nullopt;
    size_t dot = line.find(" · ", at + mark.size());
    return line.substr(0, at) + line.substr(at + mark.size(), dot == std::string::npos ? std::string::npos
                                                                                       : dot - at - mark.size());
}

std::vector<std::string> splitLines(const std::string& s) {
    std::vector<std::string> v;
    std::istringstream in(s);
    for (std::string l; std::getline(in, l);) v.push_back(l);
    return v;
}
}  // namespace

bool isObjectLine(const std::string& line) { return objectKey(line).has_value(); }

std::string textOnly(const std::string& text) {
    std::string out;
    for (auto& l : splitLines(text))
        if (!isObjectLine(l)) out += l + '\n';
    return out;
}

std::string objectSummary(const std::string& before, const std::string& after, size_t maxLen) {
    // 개체 이름별로 줄을 모아 비교: 새로 생김(+) · 사라짐(-) · 바뀜
    auto collect = [](const std::string& t) {
        std::vector<std::pair<std::string, std::string>> v;  // (이름, 줄) 나온 순서대로
        for (auto& l : splitLines(t))
            if (auto k = objectKey(l)) v.emplace_back(*k, l);
        return v;
    };
    auto a = collect(before), b = collect(after);
    std::map<std::string, std::string> am(a.begin(), a.end()), bm(b.begin(), b.end());
    std::vector<std::string> pieces;
    for (auto& [k, l] : b) {
        auto it = am.find(k);
        if (it == am.end()) pieces.push_back("+" + k);
        else if (it->second != l) pieces.push_back(k + " 바뀜");
    }
    for (auto& [k, l] : a)
        if (!bm.count(k)) pieces.push_back("-" + k);
    std::set<std::string> seen;  // 같은 이름 도형이 여럿이면 한 번만
    std::string out;
    for (auto& p : pieces) {
        if (!seen.insert(p).second) continue;
        if (out.size() + p.size() > maxLen) {
            out += out.empty() ? "…" : ", …";
            break;
        }
        out += (out.empty() ? "" : ", ") + p;
    }
    return out;
}

}  // namespace office
