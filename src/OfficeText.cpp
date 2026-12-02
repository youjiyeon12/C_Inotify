#include "OfficeText.h"

#include <algorithm>
#include <cstring>
#include <fstream>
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

// XML에서 글자 태그(<a:t> / <w:t>)를 문단(</a:p> / </w:p>) 단위로 모은다.
// 빈 문단은 건너뛴다. 탭(<a:tab/> <w:tab/>)은 탭 글자로
void collectParagraphs(const std::string& xml, char ns, const std::string& prefix, std::vector<std::string>& lines) {
    const std::string t = std::string(1, ns) + ":t";
    const std::string closeT = "</" + t + ">";
    const std::string endP = std::string("/") + ns + ":p";
    const std::string tab = std::string(1, ns) + ":tab";
    std::string para;
    for (size_t lt = xml.find('<'); lt != std::string::npos; lt = xml.find('<', lt + 1)) {
        size_t nameEnd = xml.find_first_of(" />\t\r\n", lt + 1);
        if (nameEnd == std::string::npos) break;
        // "</a:p>"는 '/'에서 이름이 끊기니 따로 본다
        if (xml.compare(lt + 1, endP.size(), endP) == 0 && (xml[lt + 1 + endP.size()] == '>')) {
            if (!para.empty()) lines.push_back(prefix + para);
            para.clear();
            continue;
        }
        std::string name = xml.substr(lt + 1, nameEnd - lt - 1);
        if (name == tab) {
            para += '\t';
            continue;
        }
        if (name != t) continue;
        size_t gt = xml.find('>', lt);
        if (gt == std::string::npos) break;
        if (xml[gt - 1] == '/') continue;  // <w:t/> 빈 태그
        size_t close = xml.find(closeT, gt + 1);
        if (close == std::string::npos) break;
        para += decodeEntities(xml.data() + gt + 1, close - gt - 1);
        lt = close;
    }
    if (!para.empty()) lines.push_back(prefix + para);
}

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

std::string extract(mz_zip_archive& zip, mz_uint index) {
    size_t size = 0;
    void* p = mz_zip_reader_extract_to_heap(&zip, index, &size, 0);
    if (!p) return {};
    std::string s(static_cast<char*>(p), size);
    mz_free(p);
    return s;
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
        for (auto& [n, idx] : slides)
            collectParagraphs(extract(zip, idx), 'a', "[" + std::to_string(n) + "장] ", lines);
    } else {
        int idx = mz_zip_reader_locate_file(&zip, "word/document.xml", nullptr, 0);
        ok = idx >= 0;
        if (ok) collectParagraphs(extract(zip, mz_uint(idx)), 'w', "", lines);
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

}  // namespace office
