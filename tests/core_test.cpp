// 핵심 기능 자가 검사 (리눅스에서): ./build/core_test
#include <poll.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>

#include <random>
#include <thread>

#include "HardwareMonitor.h"
#include "LiveFeed.h"
#include "Log.h"
#include "OfficeText.h"
#include "Tracker.h"
#include "Watcher.h"

namespace fs = std::filesystem;

static int failures = 0;
#define CHECK(c)                                                       \
    do {                                                               \
        if (!(c)) {                                                    \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c);   \
            ++failures;                                                \
        }                                                              \
    } while (0)

static void put(const fs::path& p, const std::string& s) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << s;
}

static bool has(const std::vector<FileChange>& v, char st, const std::string& path) {
    for (auto& c : v)
        if (c.status == st && c.path == path) return true;
    return false;
}

static std::vector<FsEvent> drain(Watcher& w) {
    std::vector<FsEvent> all;
    pollfd pfd{w.fd(), POLLIN, 0};
    while (poll(&pfd, 1, 300) > 0) {
        auto e = w.readEvents();
        all.insert(all.end(), e.begin(), e.end());
    }
    return all;
}

static bool hasEv(const std::vector<FsEvent>& v, EventKind k, const std::string& path,
                  const std::string& from = "") {
    for (auto& e : v)
        if (e.kind == k && e.path == path && e.fromPath == from) return true;
    return false;
}

// ---- 테스트용 ZIP 만들기 (압축 없이 저장만: 오피스 문서 흉내) ----
static uint32_t crc32(const std::string& s) {
    uint32_t c = 0xFFFFFFFFu;
    for (unsigned char b : s) {
        c ^= b;
        for (int k = 0; k < 8; ++k) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1)));
    }
    return ~c;
}

static std::string makeZip(const std::vector<std::pair<std::string, std::string>>& files) {
    std::string out, central;
    auto le = [](std::string& s, uint32_t v, int bytes) {
        for (int i = 0; i < bytes; ++i) s += char((v >> (8 * i)) & 0xFF);
    };
    for (auto& [name, data] : files) {
        uint32_t offset = uint32_t(out.size()), crc = crc32(data), size = uint32_t(data.size());
        le(out, 0x04034b50, 4), le(out, 20, 2), le(out, 0, 2), le(out, 0, 2), le(out, 0, 4);
        le(out, crc, 4), le(out, size, 4), le(out, size, 4), le(out, uint32_t(name.size()), 2), le(out, 0, 2);
        out += name + data;
        le(central, 0x02014b50, 4), le(central, 20, 2), le(central, 20, 2), le(central, 0, 2), le(central, 0, 2);
        le(central, 0, 4), le(central, crc, 4), le(central, size, 4), le(central, size, 4);
        le(central, uint32_t(name.size()), 2), le(central, 0, 2), le(central, 0, 2), le(central, 0, 2);
        le(central, 0, 2), le(central, 0, 4), le(central, offset, 4);
        central += name;
    }
    uint32_t cdOffset = uint32_t(out.size());
    out += central;
    le(out, 0x06054b50, 4), le(out, 0, 2), le(out, 0, 2), le(out, uint32_t(files.size()), 2);
    le(out, uint32_t(files.size()), 2), le(out, uint32_t(central.size()), 4), le(out, cdOffset, 4), le(out, 0, 2);
    return out;
}

static std::string slideXml(const std::vector<std::string>& paras) {
    std::string x = "<?xml version=\"1.0\"?><p:sld><p:cSld><p:spTree><p:sp><p:txBody>";
    for (auto& p : paras) x += "<a:p><a:r><a:rPr lang=\"ko\"/><a:t>" + p + "</a:t></a:r></a:p>";
    return x + "</p:txBody></p:sp></p:spTree></p:cSld></p:sld>";
}

static std::string docXml(const std::vector<std::string>& paras) {
    std::string x = "<w:document><w:body>";
    for (auto& p : paras) x += "<w:p><w:r><w:t xml:space=\"preserve\">" + p + "</w:t></w:r></w:p>";
    return x + "<w:p/></w:body></w:document>";
}

// 줄 비교 결과로 양쪽 원문을 다시 만들 수 있는지 (빠뜨리거나 더한 줄이 없는지)
static bool rebuilds(const std::vector<DiffLine>& d, const std::vector<std::string>& a, const std::vector<std::string>& b) {
    std::vector<std::string> ra, rb;
    for (auto& l : d) {
        if (l.op != '+') ra.push_back(l.text);
        if (l.op != '-') rb.push_back(l.text);
    }
    return ra == a && rb == b;
}

static std::string joinLines(const std::vector<std::string>& v) {
    std::string s;
    for (auto& l : v) s += l + "\n";
    return s;
}

static size_t lcsLen(const std::vector<std::string>& a, const std::vector<std::string>& b) {
    std::vector<std::vector<size_t>> L(a.size() + 1, std::vector<size_t>(b.size() + 1, 0));
    for (size_t i = a.size(); i-- > 0;)
        for (size_t j = b.size(); j-- > 0;)
            L[i][j] = a[i] == b[j] ? L[i + 1][j + 1] + 1 : std::max(L[i + 1][j], L[i][j + 1]);
    return L[0][0];
}

static const FeedItem* findItem(const std::vector<FeedItem>& v, const std::string& path) {
    for (auto& i : v)
        if (i.ev.path == path) return &i;
    return nullptr;
}

static bool contains(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

static void testDiff() {
    // 무작위로 고친 두 글을 비교: 원문이 그대로 다시 만들어지고, 같은 줄 수가 가장 길어야(최소 변경) 한다
    std::mt19937 rng(7);
    for (int round = 0; round < 300; ++round) {
        std::vector<std::string> a, b;
        int n = int(rng() % 30);
        for (int i = 0; i < n; ++i) a.push_back(std::string(1, char('a' + rng() % 5)));
        b = a;
        int edits = int(rng() % 8);
        for (int e = 0; e < edits; ++e) {
            int op = int(rng() % 3);
            if (op == 0 || b.empty()) b.insert(b.begin() + (b.empty() ? 0 : rng() % (b.size() + 1)), std::string(1, char('a' + rng() % 5)));
            else if (op == 1) b.erase(b.begin() + rng() % b.size());
            else b[rng() % b.size()] = std::string(1, char('a' + rng() % 5));
        }
        auto d = Tracker::diffLines(joinLines(a), joinLines(b));
        CHECK(rebuilds(d, a, b));
        size_t same = 0;
        for (auto& l : d) same += l.op == ' ';
        CHECK(same == lcsLen(a, b));
    }
    // 큰 파일에서 한 줄만 바뀌어도 바로 끝나고, 바뀐 줄만 -/+ 로 나온다
    std::vector<std::string> big;
    for (int i = 0; i < 200000; ++i) big.push_back("line " + std::to_string(i));
    auto big2 = big;
    big2[123456] = "changed";
    auto t0 = std::chrono::steady_clock::now();
    auto d = Tracker::diffLines(joinLines(big), joinLines(big2));
    CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(3));
    size_t changed = 0;
    for (auto& l : d) changed += l.op != ' ';
    CHECK(changed == 2);
    CHECK(rebuilds(d, big, big2));

    // 글자 단위: 한글이 깨지지 않고 바뀐 글자만
    auto c = Tracker::diffChars("안녕하세요", "안녕히가세요");
    std::string del, add, a, b;
    for (auto& s : c) {
        if (s.op == '-') del += s.text;
        if (s.op == '+') add += s.text;
        if (s.op != '+') a += s.text;
        if (s.op != '-') b += s.text;
    }
    CHECK(del == "하" && add == "히가");
    CHECK(a == "안녕하세요" && b == "안녕히가세요");

    std::string sum = LiveFeed::summarize("제목\n안녕하세요\n끝\n", "제목\n안녕히가세요\n끝\n새 줄\n");
    CHECK(contains(sum, "-하") && contains(sum, "+히가") && contains(sum, "+새 줄"));
    CHECK(!contains(sum, "제목"));  // 안 바뀐 줄은 요약에 안 나온다
    CHECK(LiveFeed::summarize(std::string(500, 'x'), std::string(500, 'y'), 40).size() <= 40 + 3);

    CHECK(LiveFeed::readableSize(512) == "512B");
    CHECK(LiveFeed::readableSize(1536) == "1.5KB");
    CHECK(LiveFeed::readableSize(5ull * 1024 * 1024) == "5.0MB");
}

static void testOffice(const fs::path& dir) {
    // pptx: 슬라이드 번호 순서대로, 문단마다 한 줄, 첫 줄은 장 수. slideLayout 같은 건 슬라이드가 아니다
    put(dir / "deck.pptx", makeZip({{"ppt/slides/slide2.xml", slideXml({"둘째 장", "A &amp; B"})},
                                    {"ppt/slides/slide1.xml", slideXml({"제목", "&#44608;치"})},
                                    {"ppt/slideLayouts/slideLayout1.xml", slideXml({"레이아웃"})}}));
    auto t = office::textOfFile((dir / "deck.pptx").string());
    CHECK(t && *t == "슬라이드 2장\n[1장] 제목\n[1장] 김치\n[2장] 둘째 장\n[2장] A & B\n");
    CHECK(t && office::slideCount(*t) == 2);

    // docx: 한 문단 안에서 여러 조각(run)으로 나뉜 글자도 한 줄로
    put(dir / "memo.docx",
        makeZip({{"word/document.xml", "<w:document><w:body><w:p><w:r><w:t>안녕</w:t></w:r><w:r><w:t "
                                       "xml:space=\"preserve\">하세요</w:t></w:r></w:p>" +
                                           docXml({"둘째 문단"}).substr(20)}}));
    t = office::textOfFile((dir / "memo.docx").string());
    CHECK(t && *t == "안녕하세요\n둘째 문단\n");

    put(dir / "broken.docx", "not a zip");  // 저장 도중 · 깨진 파일은 nullopt
    CHECK(!office::textOfFile((dir / "broken.docx").string()));
    CHECK(office::kindOf("A.PPTX") == office::Kind::Pptx);
    CHECK(!office::isOffice("a.txt"));

    // 변경사항 탭: 오피스 문서도 글자로 비교한다
    Tracker r;
    std::string err;
    CHECK(r.open(dir.string(), &err));
    CHECK(r.before("memo.docx").value_or("") == "안녕하세요\n둘째 문단\n");
    put(dir / "memo.docx", makeZip({{"word/document.xml", docXml({"안녕히가세요", "둘째 문단", "셋째"})}}));
    CHECK(has(r.status(), 'M', "memo.docx"));
    auto d = Tracker::diffLines(r.before("memo.docx").value_or(""), r.working("memo.docx").value_or(""));
    CHECK(d.size() == 4);
    CHECK(r.whyNoBefore("broken.docx") == NoBefore::Binary);

    // 실시간 설명: 슬라이드 장 수 변화 + 바뀐 글자
    FileFacts before = LiveFeed::readFacts((dir / "deck.pptx").string());
    put(dir / "deck.pptx", makeZip({{"ppt/slides/slide1.xml", slideXml({"제목 바꿈", "김치"})},
                                    {"ppt/slides/slide2.xml", slideXml({"둘째 장", "A & B"})},
                                    {"ppt/slides/slide3.xml", slideXml({"새 장"})}}));
    std::string desc = LiveFeed::describe(EventKind::Modified, &before,
                                          LiveFeed::readFacts((dir / "deck.pptx").string()), "deck.pptx");
    CHECK(contains(desc, "슬라이드 +1장"));
    CHECK(contains(desc, "텍스트:") && contains(desc, "+ 바꿈") && contains(desc, "+[3장] 새 장"));
    CHECK(!contains(desc, "KB"));  // 압축 크기는 의미가 없어서 안 보인다
    for (const char* f : {"deck.pptx", "memo.docx", "broken.docx"}) fs::remove(dir / f);
}

// 도형 · 그림 · 표도 줄로 나와서, 옮기거나 바꾸면 그 줄이 바뀐다
static std::string shapeSlide(long long x, const std::string& fill, int cols, const std::string& cell) {
    auto sp = "<p:sp><p:nvSpPr><p:cNvPr id=\"3\" name=\"사각형 3\"/><p:cNvSpPr/><p:nvPr/></p:nvSpPr>"
              "<p:spPr><a:xfrm rot=\"5400000\"><a:off x=\"" + std::to_string(x) + "\" y=\"1080000\"/>"
              "<a:ext cx=\"1440000\" cy=\"720000\"/></a:xfrm><a:prstGeom prst=\"rect\"><a:avLst/></a:prstGeom>"
              "<a:solidFill><a:srgbClr val=\"" + fill + "\"/></a:solidFill></p:spPr>"
              "<p:txBody><a:bodyPr/><a:p><a:r><a:t>상자 글</a:t></a:r></a:p></p:txBody></p:sp>";
    std::string title = "<p:sp><p:nvSpPr><p:cNvPr id=\"2\" name=\"제목 1\"/><p:cNvSpPr/><p:nvPr><p:ph type=\"title\"/>"
                        "</p:nvPr></p:nvSpPr><p:spPr/><p:txBody><a:p><a:r><a:t>제목</a:t></a:r></a:p></p:txBody></p:sp>";
    std::string pic = "<p:pic><p:nvPicPr><p:cNvPr id=\"4\" name=\"그림 4\"/><p:cNvPicPr/><p:nvPr/></p:nvPicPr>"
                      "<p:blipFill><a:blip r:embed=\"rId2\"/></p:blipFill><p:spPr><a:xfrm><a:off x=\"0\" y=\"0\"/>"
                      "<a:ext cx=\"360000\" cy=\"360000\"/></a:xfrm></p:spPr></p:pic>";
    std::string grid, row1, row2;
    for (int c = 0; c < cols; ++c) {
        grid += "<a:gridCol w=\"100\"/>";
        row1 += std::string("<a:tc><a:txBody><a:p><a:r><a:t>") + (c == 0 ? "이름" : "") + "</a:t></a:r></a:p></a:txBody></a:tc>";
        row2 += std::string("<a:tc><a:txBody><a:p><a:r><a:t>") + (c == 0 ? cell : "") + "</a:t></a:r></a:p></a:txBody></a:tc>";
    }
    std::string tbl = "<p:graphicFrame><p:nvGraphicFramePr><p:cNvPr id=\"5\" name=\"표 5\"/></p:nvGraphicFramePr>"
                      "<p:xfrm><a:off x=\"360000\" y=\"0\"/><a:ext cx=\"720000\" cy=\"360000\"/></p:xfrm>"
                      "<a:graphic><a:graphicData uri=\"http://schemas.openxmlformats.org/drawingml/2006/table\">"
                      "<a:tbl><a:tblGrid>" + grid + "</a:tblGrid><a:tr h=\"1\">" + row1 + "</a:tr><a:tr h=\"1\">" + row2 +
                      "</a:tr></a:tbl></a:graphicData></a:graphic></p:graphicFrame>";
    // 그룹 안 도형: 그룹 좌표(chOff · chExt)를 슬라이드 좌표로 바꿔야 한다 (2배 확대된 그룹)
    std::string grp = "<p:grpSp><p:nvGrpSpPr><p:cNvPr id=\"6\" name=\"그룹 6\"/></p:nvGrpSpPr><p:grpSpPr><a:xfrm>"
                      "<a:off x=\"3600000\" y=\"0\"/><a:ext cx=\"720000\" cy=\"720000\"/><a:chOff x=\"0\" y=\"0\"/>"
                      "<a:chExt cx=\"360000\" cy=\"360000\"/></a:xfrm></p:grpSpPr>"
                      "<p:sp><p:nvSpPr><p:cNvPr id=\"7\" name=\"타원 7\"/><p:cNvSpPr/><p:nvPr/></p:nvSpPr><p:spPr><a:xfrm>"
                      "<a:off x=\"180000\" y=\"0\"/><a:ext cx=\"180000\" cy=\"180000\"/></a:xfrm>"
                      "<a:prstGeom prst=\"ellipse\"/></p:spPr></p:sp></p:grpSp>";
    return "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n<p:sld xmlns:a=\"x\" xmlns:p=\"y\">"
           "<p:cSld><p:spTree><p:nvGrpSpPr/><p:grpSpPr/>" + title + sp + pic + tbl + grp +
           "</p:spTree></p:cSld></p:sld>";
}

static void testOfficeShapes(const fs::path& dir) {
    const std::string rels = "<?xml version=\"1.0\"?><Relationships><Relationship Id=\"rId2\" "
                             "Target=\"../media/image1.png\"/></Relationships>";
    auto deck = [&](long long x, const std::string& fill, int cols, const std::string& cell, size_t img) {
        return makeZip({{"ppt/slides/slide1.xml", shapeSlide(x, fill, cols, cell)},
                        {"ppt/slides/_rels/slide1.xml.rels", rels},
                        {"ppt/media/image1.png", std::string(img, 'p')}});
    };
    put(dir / "shapes.pptx", deck(720000, "4472c4", 2, "김치", 2048));
    auto t = office::textOfFile((dir / "shapes.pptx").string());
    CHECK(t.has_value());
    const std::string s = t.value_or("");
    CHECK(contains(s, "[1장] 제목\n"));                    // 개체 틀은 글자 줄만
    CHECK(!contains(s, "개체 틀 \"제목 1\""));
    CHECK(contains(s, "[1장] ▸ 도형 \"사각형 3\" · 직사각형 · 채우기 #4472C4 · 위치 2.0, 3.0cm · 크기 4.0×2.0cm · 회전 90°\n"));
    CHECK(contains(s, "[1장] 상자 글\n"));
    CHECK(contains(s, "[1장] ▸ 그림 \"그림 4\" · 위치 0.0, 0.0cm · 크기 1.0×1.0cm · image1.png 2.0KB\n"));
    CHECK(contains(s, "[1장] ▸ 표 \"표 5\" · 2행 × 2열"));
    CHECK(contains(s, "[1장] 표 \"표 5\" 1행 1열: 이름\n") && contains(s, "[1장] 표 \"표 5\" 2행 1열: 김치\n"));
    CHECK(contains(s, "[1장] ▸ 그룹 \"그룹 6\" · 위치 10.0, 0.0cm · 크기 2.0×2.0cm\n"));
    CHECK(contains(s, "[1장] ▸ 도형 \"타원 7\" · 타원 · 위치 11.0, 0.0cm · 크기 1.0×1.0cm\n"));  // 그룹 좌표 → 슬라이드
    CHECK(office::isObjectLine("[1장] ▸ 그림 \"그림 4\" · 위치") && !office::isObjectLine("[1장] 제목"));
    CHECK(!contains(office::textOnly(s), "▸") && contains(office::textOnly(s), "[1장] 제목"));

    // 도형 옮기고 색 바꾸기 · 표에 열 추가 · 그림 바꿔 끼우기 → 그 줄만 바뀐다 (글자는 그대로)
    put(dir / "shapes2.pptx", deck(1800000, "ff0000", 3, "김치", 4096));
    auto t2 = office::textOfFile((dir / "shapes2.pptx").string()).value_or("");
    auto d = Tracker::diffLines(s, t2);
    int changed = 0;
    for (auto& l : d) changed += l.op != ' ';
    CHECK(changed == 6);  // 도형 · 그림 · 표 줄이 각각 -/+
    CHECK(contains(t2, "채우기 #FF0000 · 위치 5.0, 3.0cm"));
    CHECK(office::textOnly(s) == office::textOnly(t2));
    std::string sum = office::objectSummary(s, t2);
    CHECK(contains(sum, "[1장] 도형 \"사각형 3\" 바뀜") && contains(sum, "[1장] 그림 \"그림 4\" 바뀜") &&
          contains(sum, "[1장] 표 \"표 5\" 바뀜"));
    CHECK(!contains(sum, "그룹"));
    FileFacts f1 = LiveFeed::readFacts((dir / "shapes.pptx").string()), f2 = LiveFeed::readFacts((dir / "shapes2.pptx").string());
    std::string desc = LiveFeed::describe(EventKind::Modified, &f1, f2, "shapes2.pptx");
    CHECK(contains(desc, "개체:") && contains(desc, "도형 \"사각형 3\" 바뀜") && !contains(desc, "텍스트:"));
    // 서식만 바뀌어 뽑은 글이 같으면 그렇다고 알려 준다
    desc = LiveFeed::describe(EventKind::Modified, &f1, f1, "shapes.pptx");
    CHECK(contains(desc, "서식만"));

    // docx: 표(칸별 글자) · 글 안 그림 · 떠 있는 도형(안의 글자) · 옛 형식 복사본(Fallback)은 한 번만
    const std::string doc =
        "<w:document><w:body><w:p><w:r><w:t>머리말</w:t></w:r></w:p>"
        "<w:tbl><w:tblGrid><w:gridCol/><w:gridCol/></w:tblGrid>"
        "<w:tr><w:tc><w:p><w:r><w:t>가</w:t></w:r></w:p></w:tc><w:tc><w:p><w:r><w:t>나</w:t></w:r></w:p>"
        "<w:p><w:r><w:t>다</w:t></w:r></w:p></w:tc></w:tr>"
        "<w:tr><w:tc><w:tcPr><w:vMerge w:val=\"restart\"/></w:tcPr><w:p><w:r><w:t>합침</w:t></w:r></w:p></w:tc>"
        "<w:tc><w:p/></w:tc></w:tr>"
        "<w:tr><w:tc><w:tcPr><w:vMerge/></w:tcPr><w:p/></w:tc><w:tc><w:p><w:r><w:t>끝</w:t></w:r></w:p></w:tc></w:tr></w:tbl>"
        "<w:p><w:r><w:t>그림 앞 </w:t></w:r><w:r><w:drawing><wp:inline><wp:extent cx=\"720000\" cy=\"360000\"/>"
        "<wp:docPr id=\"1\" name=\"그림 1\"/><a:graphic><a:graphicData uri=\"http://schemas.openxmlformats.org/drawingml/2006/picture\">"
        "<pic:pic><pic:blipFill><a:blip r:embed=\"rId9\"/></pic:blipFill></pic:pic></a:graphicData></a:graphic>"
        "</wp:inline></w:drawing></w:r></w:p>"
        "<w:p><w:r><mc:AlternateContent><mc:Choice Requires=\"wps\"><w:drawing><wp:anchor>"
        "<wp:positionH relativeFrom=\"column\"><wp:posOffset>360000</wp:posOffset></wp:positionH>"
        "<wp:positionV relativeFrom=\"paragraph\"><wp:posOffset>720000</wp:posOffset></wp:positionV>"
        "<wp:extent cx=\"1080000\" cy=\"360000\"/><wp:docPr id=\"2\" name=\"Text Box 2\"/><a:graphic>"
        "<a:graphicData uri=\"http://schemas.microsoft.com/office/word/2010/wordprocessingShape\"><wps:wsp>"
        "<wps:spPr><a:prstGeom prst=\"roundRect\"/></wps:spPr><wps:txbx><w:txbxContent><w:p><w:r><w:t>상자 안</w:t>"
        "</w:r></w:p></w:txbxContent></wps:txbx></wps:wsp></a:graphicData></a:graphic></wp:anchor></w:drawing>"
        "</mc:Choice><mc:Fallback><w:pict><v:shape><v:textbox><w:txbxContent><w:p><w:r><w:t>상자 안</w:t></w:r></w:p>"
        "</w:txbxContent></v:textbox></v:shape></w:pict></mc:Fallback></mc:AlternateContent></w:r></w:p>"
        "</w:body></w:document>";
    put(dir / "tbl.docx", makeZip({{"word/document.xml", doc},
                                   {"word/_rels/document.xml.rels",
                                    "<Relationships><Relationship Id=\"rId9\" Target=\"media/image9.jpeg\"/></Relationships>"},
                                   {"word/media/image9.jpeg", std::string(100, 'j')}}));
    t = office::textOfFile((dir / "tbl.docx").string());
    CHECK(t && *t ==
                   "머리말\n"
                   "▸ 표 1 · 3행 × 2열\n"
                   "표 1 1행 1열: 가\n"
                   "표 1 1행 2열: 나 / 다\n"
                   "표 1 2행 1열: 합침\n"
                   "표 1 3행 2열: 끝\n"
                   "그림 앞 \n"
                   "▸ 그림 \"그림 1\" · 글 안 · 크기 2.0×1.0cm · image9.jpeg 100B\n"
                   "▸ 도형 \"Text Box 2\" · 둥근 직사각형 · 위치 1.0, 2.0cm · 크기 3.0×1.0cm\n"
                   "도형 \"Text Box 2\" 글자: 상자 안\n");
    if (t && !contains(*t, "머리말\n▸ 표 1")) std::printf("%s", t->c_str());
    for (const char* f : {"shapes.pptx", "shapes2.pptx", "tbl.docx"}) fs::remove(dir / f);
}

static void testLiveFeed(const fs::path& dir) {
    LiveFeed feed;
    feed.reset(dir.string(), [](const std::string& rel) -> std::optional<std::string> {
        if (rel == "base.txt") return std::string("one\n");
        return std::nullopt;
    });
    // 같은 묶음의 생성 + 수정 → "생성" 한 줄 (같은 번호로 합쳐짐)
    put(dir / "f.txt", "hello\nworld\n");
    auto items = feed.add({{EventKind::Created, "f.txt", "", false}, {EventKind::Modified, "f.txt", "", false}}, 1000);
    CHECK(items.size() == 2 && !items[0].merged && items[1].merged && items[0].id == items[1].id);
    CHECK(items[1].ev.kind == EventKind::Created);
    CHECK(contains(items[1].detail, "12B") && contains(items[1].detail, "2줄"));

    // 시간이 지나 다시 고치면 새 줄 + 직전 모습과 비교한 설명
    put(dir / "f.txt", "hello\nthere\nworld\n");
    items = feed.add({{EventKind::Modified, "f.txt", "", false}}, 2000);
    CHECK(items.size() == 1 && !items[0].merged && items[0].ev.kind == EventKind::Modified);
    CHECK(contains(items[0].detail, "12B → 18B") && contains(items[0].detail, "+1줄") &&
          contains(items[0].detail, "+there") && contains(items[0].detail, "저장"));

    // 지웠다가 바로 다시 만들면 "수정" 한 줄
    put(dir / "f.txt", "new\n");
    items = feed.add({{EventKind::Deleted, "f.txt", "", false}, {EventKind::Created, "f.txt", "", false}}, 5000);
    CHECK(items.size() == 2 && items[1].merged && items[1].ev.kind == EventKind::Modified);

    // 처음 보는 파일은 기준 내용과 비교
    put(dir / "base.txt", "one\ntwo\n");
    items = feed.add({{EventKind::Modified, "base.txt", "", false}}, 9000);
    CHECK(contains(items[0].detail, "+two"));

    // 이동: 다른 경로라 합치지 않고, 원래 경로가 붙어 있다
    fs::rename(dir / "f.txt", dir / "g.txt");
    items = feed.add({{EventKind::Moved, "g.txt", "f.txt", false}, {EventKind::Modified, "g.txt", "", false}}, 12000);
    CHECK(items.size() == 2 && items[1].merged && items[1].ev.kind == EventKind::Moved && items[1].ev.fromPath == "f.txt");

    // 삭제는 사라지기 전 크기를 알려 준다
    fs::remove(dir / "g.txt");
    items = feed.add({{EventKind::Deleted, "g.txt", "", false}}, 15000);
    CHECK(contains(items[0].detail, "지우기 전 4B"));

    // 다른 파일끼리는 합치지 않는다
    items = feed.add({{EventKind::Created, "x", "", true}, {EventKind::Created, "y", "", true}}, 20000);
    CHECK(items.size() == 2 && !items[1].merged && items[0].id != items[1].id);
    fs::remove(dir / "base.txt");
}

static void testHardware() {
    auto a = HardwareMonitor::parseCpu("cpu  100 0 100 700 100 0 0 0 0 0\ncpu0 1 2 3 4\n");
    auto b = HardwareMonitor::parseCpu("cpu  200 0 200 800 100 0 0 0 0 0\n");
    CHECK(a && b && a->total == 1000 && a->idle == 800);
    CHECK(std::abs(HardwareMonitor::cpuUsage(*a, *b) - 66.6667) < 0.01);  // 300 중 200이 바빴음
    CHECK(HardwareMonitor::cpuUsage(*b, *a) == 0);
    CHECK(!HardwareMonitor::parseCpu("intr 1 2 3"));

    auto m = HardwareMonitor::parseMem("MemTotal:  8192000 kB\nMemFree: 100 kB\nMemAvailable: 2048000 kB\n");
    CHECK(m && m->totalMb == 8000 && m->availableMb == 2000 && m->usedMb() == 6000 && m->percent() == 75);
    auto old = HardwareMonitor::parseMem("MemTotal: 4096 kB\nMemFree: 1024 kB\nBuffers: 0 kB\nCached: 1024 kB\n");
    CHECK(old && old->availableMb == 2);
    CHECK(!HardwareMonitor::parseMem("nothing"));

    // 진짜 스레드로 재 보기: 시작 → 값이 들어옴 → 멈추면 바로 끝남
    HardwareMonitor hw;
    CHECK(hw.start(100));
    usleep(600 * 1000);
    auto s = hw.snapshot();
    CHECK(s.valid && s.mem.totalMb > 0 && !s.cpuHistory.empty() && s.cpuPercent >= 0 && s.cpuPercent <= 100);
    CHECK(s.cpuHistory.size() <= HardwareMonitor::kHistory);
    auto t0 = std::chrono::steady_clock::now();
    hw.stop();
    CHECK(!hw.running());
    CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::milliseconds(500));
}

static void testLog(const fs::path& dir) {
    auto path = (dir / "test.log").string();
    CHECK(Log::instance().open(path));
    LOG_INFO("안녕 %d", 42);
    LOG_DEBUG("디버그는 꺼져 있으면 안 남음");
    Log::instance().setDebug(true);
    LOG_DEBUG("이제 남음");
    Log::instance().setDebug(false);
    Log::instance().close();
    std::ifstream in(path);
    std::string all((std::istreambuf_iterator<char>(in)), {});
    CHECK(contains(all, "[INFO ]") && contains(all, "안녕 42") && contains(all, "core_test.cpp"));
    CHECK(!contains(all, "꺼져 있으면") && contains(all, "[DEBUG]") && contains(all, "이제 남음"));
    fs::remove(path);
}

// 감시 폴더 자체가 이름이 바뀌거나 지워질 때
static void testRootChange() {
    char tmpl[] = "/tmp/root_change_XXXXXX";
    fs::path base = mkdtemp(tmpl);
    put(base / "proj/a.txt", "a\n");
    put(base / "proj/sub/b.txt", "b\n");

    Watcher w;
    CHECK(w.start((base / "proj").string()));
    // 1) 같은 폴더 안에서 이름만 바꿈 → 새 이름으로 계속 감시 (상대 경로 그대로)
    fs::rename(base / "proj", base / "proj2");
    drain(w);
    auto rc = w.takeRootChange();
    CHECK(rc.kind == Watcher::RootChange::Renamed && rc.newRoot == (base / "proj2").string());
    CHECK(w.root() == (base / "proj2").string());
    CHECK(w.takeRootChange().kind == Watcher::RootChange::None);  // 한 번만
    put(base / "proj2/sub/c.txt", "c\n");
    auto ev = drain(w);
    CHECK(hasEv(ev, EventKind::Created, "sub/c.txt"));
    CHECK(w.takeRootChange().kind == Watcher::RootChange::None);  // 뒤늦은 MOVE_SELF로 "사라짐"이 되면 안 됨
    // 바뀐 이름에서도 안쪽 이동은 그대로 잡힌다
    fs::rename(base / "proj2/a.txt", base / "proj2/sub/a.txt");
    CHECK(hasEv(drain(w), EventKind::Moved, "sub/a.txt", "a.txt"));

    // 2) 다른 폴더로 옮김 → 사라짐
    fs::create_directories(base / "elsewhere");
    fs::rename(base / "proj2", base / "elsewhere/proj2");
    drain(w);
    CHECK(w.takeRootChange().kind == Watcher::RootChange::Gone);

    // 3) 통째로 지움 → 안의 파일 삭제를 알린 뒤 사라짐
    put(base / "p3/x.txt", "x\n");
    CHECK(w.start((base / "p3").string()));
    fs::remove_all(base / "p3");
    ev = drain(w);
    CHECK(hasEv(ev, EventKind::Deleted, "x.txt"));
    CHECK(w.takeRootChange().kind == Watcher::RootChange::Gone);

    // 4) 상위 폴더의 다른 이름 바꾸기는 상관없다
    put(base / "p4/y.txt", "y\n");
    put(base / "other/z.txt", "z\n");
    CHECK(w.start((base / "p4").string()));
    fs::rename(base / "other", base / "other2");
    drain(w);
    CHECK(w.takeRootChange().kind == Watcher::RootChange::None);

    // 5) 상위 폴더째 옮김 → 감시 폴더에는 이벤트가 안 오지만 상위 폴더의 MOVE_SELF로 사라짐
    put(base / "pp/r/k.txt", "k\n");
    CHECK(w.start((base / "pp/r").string()));
    fs::rename(base / "pp", base / "pq");
    drain(w);
    CHECK(w.takeRootChange().kind == Watcher::RootChange::Gone);
    w.stop();

    // Tracker도 새 이름으로 옮기면 기준 · 변경사항이 그대로
    Tracker t;
    CHECK(t.open((base / "p4").string(), nullptr));
    put(base / "p4/y.txt", "y2\n");
    fs::rename(base / "p4", base / "p5");
    CHECK(t.relocate((base / "p5").string()));
    auto st = t.status();
    CHECK(st.size() == 1 && has(st, 'M', "y.txt"));
    fs::remove_all(base);
}

// 내용은 담아 두지 않는 파일(바이너리 · 한도 초과)도 시각만 바뀌면 "고쳐짐"이 아니다
static void testTouchUnchanged() {
    char tmpl[] = "/tmp/touch_test_XXXXXX";
    fs::path dir = mkdtemp(tmpl);
    put(dir / "pic.png", std::string("\x89PNG\0\0data", 10));
    put(dir / "a.txt", std::string(3000, 'a'));
    put(dir / "b.txt", std::string(3000, 'b'));
    const auto old = fs::file_time_type::clock::now() - std::chrono::hours(1);
    for (auto* n : {"pic.png", "a.txt", "b.txt"}) fs::last_write_time(dir / n, old);
    Tracker t;
    t.setKeepBudget(4000);  // a.txt만 담기고 b.txt는 한도 초과
    CHECK(t.open(dir.string(), nullptr));
    CHECK(t.whyNoBefore("pic.png") == NoBefore::Binary);
    CHECK(t.before("a.txt") ? !t.before("b.txt") : t.whyNoBefore("a.txt") == NoBefore::OverBudget);
    for (auto* n : {"pic.png", "a.txt", "b.txt"}) fs::last_write_time(dir / n, fs::file_time_type::clock::now());
    CHECK(t.status().empty());  // 시각만 바뀜
    put(dir / "pic.png", std::string("\x89PNG\0\0DATA", 10));
    put(dir / "b.txt", std::string(3000, 'c'));
    auto st = t.status();
    CHECK(st.size() == 2 && has(st, 'M', "pic.png") && has(st, 'M', "b.txt"));
    fs::remove_all(dir);
}

int main() {
    testDiff();
    testHardware();
    testRootChange();
    testTouchUnchanged();
    char tmpl[] = "/tmp/tracker_test_XXXXXX";
    fs::path dir = mkdtemp(tmpl);
    std::string err;

    // ---- 변경사항 추적 ----
    put(dir / "a.txt", "one\ntwo\n");
    put(dir / "sub/b.txt", "bee\n");
    put(dir / ".trackignore", "*.o\nbuild/\n");
    Tracker r;
    CHECK(r.open(dir.string(), &err));  // 지금 상태가 기준
    CHECK(r.status().empty());

    put(dir / "x.o", "obj");
    put(dir / "build/y.txt", "ignored");
    put(dir / "new.txt", "n\n");
    put(dir / "a.txt", "one\n2\n");
    fs::remove_all(dir / "sub");
    auto st = r.status();
    CHECK(has(st, 'A', "new.txt"));
    CHECK(has(st, 'M', "a.txt"));
    CHECK(has(st, 'D', "sub/b.txt"));
    CHECK(has(st, 'D', "sub/"));
    CHECK(!has(st, 'A', "x.o"));
    CHECK(!has(st, 'A', "build/"));
    CHECK(!has(st, 'A', "build/y.txt"));
    CHECK(st.size() == 4);
    CHECK(!fs::exists(dir / ".tracker"));  // 감시 폴더에 아무것도 만들지 않는다

    auto d = Tracker::diffLines(r.before("a.txt").value_or(""), r.working("a.txt").value_or(""));
    CHECK(d.size() == 3 && d[0].op == ' ' && d[1].op == '-' && d[1].text == "two" && d[2].op == '+' &&
          d[2].text == "2");
    CHECK(r.before("sub/b.txt").value_or("") == "bee\n");  // 지워진 파일도 기준 내용은 남아 있다
    CHECK(!r.before("new.txt"));

    r.resetBaseline();
    CHECK(r.status().empty());

    put(dir / "big.bin", std::string(Tracker::kMaxKeep + 1, 'x'));
    r.resetBaseline();
    CHECK(!r.before("big.bin"));  // 너무 큰 파일은 내용을 안 담아 둔다
    CHECK(r.whyNoBefore("big.bin") == NoBefore::TooBig);
    CHECK(!r.working("big.bin"));  // 지금 내용도 통째로 읽지 않는다 (화면 멈춤 방지)
    CHECK(r.working("a.txt").value_or("") == "one\n2\n");
    r.resetBaseline();  // 두 번째부터는 안 읽고 넘어가는 길로 가도 이유는 같아야 한다
    CHECK(r.whyNoBefore("big.bin") == NoBefore::TooBig);
    fs::remove(dir / "big.bin");
    r.resetBaseline();

    // 바이너리 파일은 줄 비교를 안 하니 기준 내용도 안 담아 둔다
    put(dir / "img.bin", std::string("a\0b", 3));
    r.resetBaseline();
    CHECK(!r.before("img.bin"));
    CHECK(r.whyNoBefore("img.bin") == NoBefore::Binary);
    CHECK(r.before("a.txt"));  // 텍스트 파일은 그대로 담아 둔다

    // 기준 내용은 전체 한도까지만 담아 둔다 (큰 폴더에서 메모리 폭주 방지)
    r.setKeepBudget(5);
    r.resetBaseline();
    CHECK(r.keptBytes() <= 5);
    CHECK(!r.before("a.txt"));  // 6바이트라 한도(5)를 넘음
    CHECK(r.whyNoBefore("a.txt") == NoBefore::OverBudget);
    CHECK(r.status().empty());  // 내용을 안 담아 둬도 바뀜 판단은 그대로
    put(dir / "a.txt", "one\n3\n");
    CHECK(has(r.status(), 'M', "a.txt"));
    put(dir / "a.txt", "one\n2\n");
    r.setKeepBudget(Tracker::kKeepBudget);
    r.resetBaseline();
    CHECK(r.before("a.txt").value_or("") == "one\n2\n");

    // 오래전에 쓰인 파일은 다시 안 읽고 넘어가도, 내용이 바뀌면 고쳐짐으로 잡는다
    put(dir / "old.txt", "1234");
    fs::last_write_time(dir / "old.txt", fs::file_time_type::clock::now() - std::chrono::hours(1));
    r.resetBaseline();
    CHECK(r.status().empty());
    CHECK(r.status().empty());
    put(dir / "old.txt", "5678");
    CHECK(has(r.status(), 'M', "old.txt"));

    // 방금 쓴 파일을 같은 크기로 바로 또 써도(수정 시각이 같을 수 있음) 고쳐짐으로 잡는다
    put(dir / "race.txt", "aaaa");
    r.resetBaseline();
    CHECK(r.status().empty());
    put(dir / "race.txt", "bbbb");
    CHECK(has(r.status(), 'M', "race.txt"));

    // 아주 큰 파일은 통째로 읽지 않고 크기·시각으로 비교한다
    put(dir / "huge.log", std::string(Tracker::kHashLimit + 1, 'h'));
    r.resetBaseline();
    CHECK(r.status().empty());
    std::ofstream(dir / "huge.log", std::ios::app) << "more";
    CHECK(has(r.status(), 'M', "huge.log"));

    for (const char* f : {"img.bin", "old.txt", "race.txt", "huge.log"}) fs::remove(dir / f);
    r.resetBaseline();

    fs::create_symlink("a.txt", dir / "link.txt");  // 바로가기도 변경사항에 나온다
    CHECK(has(r.status(), 'A', "link.txt"));
    fs::remove(dir / "link.txt");

    CHECK(Tracker::isBinary(std::string("a\0b", 3)));
    CHECK(!Tracker::isBinary("text"));

    fs::create_directories(dir / "cnt/a/b");
    put(dir / "cnt/a/b/f.txt", "x");
    CHECK(Watcher::countEntries((dir / "cnt").string(), 100) == 3);  // a, a/b, a/b/f.txt
    CHECK(Watcher::countEntries((dir / "cnt").string(), 1) == 2);    // 한도를 넘으면 거기서 멈춤
    fs::remove_all(dir / "cnt");
    r.resetBaseline();

    // ---- 큰 폴더: 무거운 폴더 빼기 · 따로 도는 기준 잡기 · 감시할 폴더 세기 ----
    {
        fs::path hv = dir / "hv";
        put(hv / "src/main.c", "int main(){}\n");
        put(hv / ".git/objects/ab", "blob");
        put(hv / "node_modules/pkg/index.js", "x");
        put(hv / "app/build/out.o", "obj");
        put(hv / "pic.png", "not really png");
        Tracker t;
        CHECK(t.prepare(hv.string(), &err));
        CHECK(t.isOpen() && !t.hasBaseline());
        CHECK(t.status().empty());  // 기준 없으면 비교 안 함
        CHECK(t.isIgnored(".git/objects/ab") && t.isIgnored("node_modules/pkg") && t.isIgnored("app/build/out.o"));
        CHECK(!t.isIgnored("src/main.c"));

        // 다른 스레드에서 만들고 넘겨받기 (진행률도 끝까지 간다)
        Tracker::Progress p;
        std::thread job([&] {
            auto b = Tracker::makeBaseline(t.root(), t.ignorePatterns(), t.keepBudget(), &p);
            t.adopt(std::move(b));
        });
        job.join();
        CHECK(t.hasBaseline());
        CHECK(p.total > 0 && p.done == p.total);
        CHECK(t.status().empty());
        CHECK(t.before("src/main.c").value_or("") == "int main(){}\n");
        auto heavy = t.heavySkipped();
        auto hasHeavy = [&](const std::string& s) { return std::find(heavy.begin(), heavy.end(), s) != heavy.end(); };
        CHECK(hasHeavy(".git") && hasHeavy("node_modules") && hasHeavy("app/build"));

        // 무거운 폴더 안에서 바뀐 것은 변경사항에 안 나온다
        put(hv / ".git/objects/cd", "blob2");
        put(hv / "node_modules/pkg/index.js", "changed");
        CHECK(t.status().empty());

        // 뻔한 바이너리(.png)는 읽지 않고 크기·시각만: 방금 쓴 파일이어도 그대로면 안 바뀐 것, 고치면 고쳐짐
        CHECK(!t.before("pic.png") && t.whyNoBefore("pic.png") == NoBefore::Binary);
        CHECK(t.status().empty());
        put(hv / "pic.png", "now a longer fake png");
        CHECK(has(t.status(), 'M', "pic.png"));

        // 취소한 기준과 다른 폴더의 기준은 받지 않는다
        Tracker::Progress stop;
        stop.cancel = true;
        auto cancelled = Tracker::makeBaseline(t.root(), t.ignorePatterns(), t.keepBudget(), &stop);
        CHECK(cancelled.cancelled);
        t.adopt(std::move(cancelled));
        CHECK(t.hasBaseline() && has(t.status(), 'M', "pic.png"));  // 예전 기준 그대로
        t.adopt(Tracker::makeBaseline(dir.string(), t.ignorePatterns(), t.keepBudget()));
        CHECK(has(t.status(), 'M', "pic.png"));

        // .trackignore의 "!이름"으로 기본으로 빼던 폴더를 다시 감시
        put(hv / ".trackignore", "!node_modules\n");
        t.loadIgnore();
        CHECK(!t.isIgnored("node_modules/pkg/index.js") && t.isIgnored(".git/objects/ab"));
        t.resetBaseline();
        CHECK(t.before("node_modules/pkg/index.js").value_or("") == "changed");

        // 감시할 폴더 수: 빼는 폴더는 안 센다 (hv, src, app, node_modules, node_modules/pkg)
        auto ign = [&t](const std::string& rel) { return t.isIgnored(rel); };
        CHECK(Watcher::countDirs(hv.string(), ign, 100, 5000) == 5);
        CHECK(Watcher::countDirs(hv.string(), ign, 2, 5000) == 3);  // 한도를 넘으면 거기서 멈춤
        CHECK(Watcher::countDirs(hv.string(), {}, 100, 5000) > 5);  // 안 빼면 더 많다
        CHECK(Watcher::maxWatches() > 0);

        // 화면의 "이 폴더도 감시하기": .git 하나만 다시 넣고, 그 아래만 기준을 잡아 끼워 넣는다
        t.resetBaseline();
        put(hv / "src/main.c", "int main(){return 1;}\n");  // 다시 넣기 전부터 있던 변경은 그대로 남아야 한다
        t.includeAlso(".git");
        CHECK(!t.isIgnored(".git") && !t.isIgnored(".git/objects/ab"));
        CHECK(t.isIgnored("app/build/out.o"));  // 다른 빼던 폴더는 그대로
        CHECK(t.alsoWatched().size() == 1);
        t.mergeSub(".git", Tracker::makeSubBaseline(t.root(), ".git", t.ignorePatterns(), t.keepBudget()));
        auto s2 = t.status();
        CHECK(s2.size() == 1 && has(s2, 'M', "src/main.c"));  // .git 안 파일이 "새로 생김"으로 나오지 않는다
        CHECK(t.before(".git/objects/ab").value_or("") == "blob");
        auto h2 = t.heavySkipped();
        CHECK(std::find(h2.begin(), h2.end(), ".git") == h2.end());
        put(hv / ".git/objects/ab", "blob changed");
        CHECK(has(t.status(), 'M', ".git/objects/ab"));
        t.loadIgnore();  // .trackignore를 다시 읽어도 다시 넣은 건 유지
        CHECK(!t.isIgnored(".git/objects/ab"));

        // 하위 폴더로 좁히기: 그 안의 기준 · 변경사항은 남고, 밖의 것은 빠진다
        put(hv / "src/util.c", "u\n");  // 새로 생김 (src 안)
        put(hv / "top.txt", "t\n");     // 새로 생김 (src 밖 → 좁히면 안 보여야 함)
        CHECK(t.narrowTo("src", &err));
        CHECK(t.root() == fs::canonical(hv / "src").string());
        auto s3 = t.status();
        CHECK(s3.size() == 2 && has(s3, 'M', "main.c") && has(s3, 'A', "util.c"));
        CHECK(t.before("main.c").value_or("") == "int main(){}\n");  // 좁히기 전 기준 그대로
        CHECK(!t.narrowTo("없는폴더", &err));
        fs::remove_all(hv);
    }
    r.resetBaseline();

    testOffice(dir);
    testOfficeShapes(dir);
    testLiveFeed(dir);
    testLog(dir);
    r.loadIgnore();
    CHECK(r.isIgnored("~$보고서.docx") && r.isIgnored("lu123.tmp") && r.isIgnored(".~lock.보고서.docx#"));

    // ---- inotify 감시 ----
    Watcher w([&](const std::string& p) { return r.isIgnored(p); });
    CHECK(w.start(dir.string()));
    put(dir / "c.txt", "c");
    fs::create_directories(dir / "d1/d2");
    auto ev = drain(w);
    CHECK(hasEv(ev, EventKind::Created, "c.txt"));
    CHECK(hasEv(ev, EventKind::Modified, "c.txt"));  // 내용을 써서 만들었으면 생성 + 수정
    CHECK(hasEv(ev, EventKind::Created, "d1"));
    CHECK(hasEv(ev, EventKind::Created, "d1/d2"));

    put(dir / "d1/d2/deep.txt", "x");
    CHECK(hasEv(drain(w), EventKind::Created, "d1/d2/deep.txt"));

    put(dir / "c.txt", "cc");
    CHECK(hasEv(drain(w), EventKind::Modified, "c.txt"));

    fs::rename(dir / "d1", dir / "moved");
    CHECK(hasEv(drain(w), EventKind::Moved, "moved", "d1"));
    put(dir / "moved/d2/after.txt", "y");  // 옮긴 폴더 안의 watch 경로도 바뀌었는지
    CHECK(hasEv(drain(w), EventKind::Created, "moved/d2/after.txt"));

    // 빈 파일 만들기(touch)는 생성만
    { std::ofstream f(dir / "empty.txt"); }
    ev = drain(w);
    CHECK(hasEv(ev, EventKind::Created, "empty.txt"));
    CHECK(!hasEv(ev, EventKind::Modified, "empty.txt"));

    // vim처럼 "만들기"와 "써서 닫기"가 다른 read로 갈려 와도 생성 + 수정
    {
        std::ofstream f(dir / "split.c");
        CHECK(hasEv(drain(w), EventKind::Created, "split.c"));
        f << "x";
    }
    CHECK(hasEv(drain(w), EventKind::Modified, "split.c"));

    // sed -i 처럼 임시 파일에 쓰고 바꿔치기하는 저장은 "수정 원래파일" 한 줄
    put(dir / "sedTMP1", "new");
    fs::rename(dir / "sedTMP1", dir / "split.c");
    ev = drain(w);
    CHECK(hasEv(ev, EventKind::Modified, "split.c"));
    CHECK(!hasEv(ev, EventKind::Created, "sedTMP1"));
    CHECK(!hasEv(ev, EventKind::Moved, "split.c", "sedTMP1"));

    // vim 저장 방식: 원본을 백업(~)으로 옮기고 → 새로 쓰고 → 백업 삭제 = "수정" 한 줄 (삭제 · 생성으로 안 보임)
    for (const char* body : {"", "int x;\n"}) {
        put(dir / "vim.c", "old\n");
        drain(w);
        fs::rename(dir / "vim.c", dir / "vim.c~");
        put(dir / "vim.c", body);
        fs::remove(dir / "vim.c~");
        ev = drain(w);
        CHECK(hasEv(ev, EventKind::Modified, "vim.c"));
        CHECK(!hasEv(ev, EventKind::Deleted, "vim.c"));
        CHECK(!hasEv(ev, EventKind::Created, "vim.c"));
    }

    // 정말로 백업 이름으로 옮겨 버리면 2초 뒤 삭제로 알린다
    put(dir / "gone.c", "x");
    drain(w);
    fs::rename(dir / "gone.c", dir / "gone.c~");
    drain(w);
    CHECK(w.hasPending());
    usleep(2200 * 1000);
    CHECK(hasEv(w.readEvents(), EventKind::Deleted, "gone.c"));
    fs::remove(dir / "gone.c~");

    // 만들자마자 이름을 바꾼 폴더도 새 이름으로 감시되는지
    fs::create_directories(dir / "quick");
    fs::rename(dir / "quick", dir / "quick2");
    drain(w);
    CHECK(w.takeError().empty());
    put(dir / "quick2/in.txt", "q");
    CHECK(hasEv(drain(w), EventKind::Created, "quick2/in.txt"));

    // 방금 만든 파일을 "새 이름"으로 바꾸면 수정이 아니라 이동 (바꿔치기 저장과 헷갈리면 안 됨)
    put(dir / "notes.txt", "hi");
    drain(w);
    fs::rename(dir / "notes.txt", dir / "notes.md");
    ev = drain(w);
    CHECK(hasEv(ev, EventKind::Moved, "notes.md", "notes.txt"));
    CHECK(!hasEv(ev, EventKind::Modified, "notes.md"));

    // 같은 묶음 안에서 만들고 바로 새 이름으로 바꿔도 이동
    put(dir / "fast.txt", "f");
    fs::rename(dir / "fast.txt", dir / "fast2.txt");
    ev = drain(w);
    CHECK(hasEv(ev, EventKind::Moved, "fast2.txt", "fast.txt"));
    CHECK(!hasEv(ev, EventKind::Modified, "fast2.txt"));

    // 오래된 파일을 이미 있는 파일 위로 옮기는 건 저장이 아니라 이동 (덮어쓰기)
    put(dir / "old.txt", "o");
    put(dir / "target.txt", "t");
    drain(w);
    usleep(2100 * 1000);
    fs::rename(dir / "old.txt", dir / "target.txt");
    ev = drain(w);
    CHECK(hasEv(ev, EventKind::Moved, "target.txt", "old.txt"));

    // 다른 폴더로 옮기기 = 이동
    fs::create_directories(dir / "box");
    put(dir / "item.txt", "i");
    drain(w);
    fs::rename(dir / "item.txt", dir / "box/item.txt");
    CHECK(hasEv(drain(w), EventKind::Moved, "box/item.txt", "item.txt"));

    // 이름을 바꾼 폴더 안 파일도 "이미 있던 파일"로 기억해서, 그 파일의 바꿔치기 저장은 수정으로 보인다
    fs::rename(dir / "box", dir / "box2");
    CHECK(hasEv(drain(w), EventKind::Moved, "box2", "box"));
    put(dir / "box2/sedTMP2", "new");
    fs::rename(dir / "box2/sedTMP2", dir / "box2/item.txt");
    ev = drain(w);
    CHECK(hasEv(ev, EventKind::Modified, "box2/item.txt"));
    CHECK(!hasEv(ev, EventKind::Moved, "box2/item.txt", "box2/sedTMP2"));

    // LibreOffice식 저장: 임시 파일(무시 대상)에 다 쓰고 진짜 이름으로 바꿔치기 → "수정" 한 줄
    put(dir / "report.txt", "v1");
    drain(w);
    put(dir / "lu123.tmp", "v2");
    fs::rename(dir / "lu123.tmp", dir / "report.txt");
    ev = drain(w);
    CHECK(hasEv(ev, EventKind::Modified, "report.txt"));
    CHECK(!hasEv(ev, EventKind::Created, "report.txt"));
    CHECK(!hasEv(ev, EventKind::Created, "lu123.tmp"));
    // 처음 저장하는 문서는 생성 + 수정
    put(dir / "lu456.tmp", "x");
    fs::rename(dir / "lu456.tmp", dir / "new.docx");
    ev = drain(w);
    CHECK(hasEv(ev, EventKind::Created, "new.docx") && hasEv(ev, EventKind::Modified, "new.docx"));
    // Node 계열 저장 (a.txt.tmp.<pid>.<hex>에 쓰고 바꿔치기): 읽기가 둘로 나뉘어도 임시 파일 "생성" 줄이 남지 않는다
    put(dir / "node.txt", "1");
    drain(w);
    put(dir / "node.txt.tmp.21220.5e1b827d", "2");
    ev = drain(w);
    CHECK(ev.empty());
    fs::rename(dir / "node.txt.tmp.21220.5e1b827d", dir / "node.txt");
    ev = drain(w);
    CHECK(hasEv(ev, EventKind::Modified, "node.txt") && !hasEv(ev, EventKind::Created, "node.txt"));
    // MS Word식: 원본을 임시 이름으로 옮겨 두고, 새로 쓴 임시 파일을 원래 이름으로 → "수정" (나중에 삭제로 바뀌지 않음)
    put(dir / "word.docx", "1");
    drain(w);
    fs::rename(dir / "word.docx", dir / "~WRL0001.tmp");
    put(dir / "~WRD0002.tmp", "2");
    fs::rename(dir / "~WRD0002.tmp", dir / "word.docx");
    fs::remove(dir / "~WRL0001.tmp");
    ev = drain(w);
    CHECK(hasEv(ev, EventKind::Modified, "word.docx"));
    CHECK(!hasEv(ev, EventKind::Deleted, "word.docx") && !hasEv(ev, EventKind::Created, "word.docx"));
    CHECK(!w.hasPending());
    // 오피스 잠금 파일은 무시
    put(dir / "~$word.docx", "lock");
    put(dir / ".~lock.word.docx#", "lock");
    ev = drain(w);
    CHECK(!hasEv(ev, EventKind::Created, "~$word.docx") && !hasEv(ev, EventKind::Created, ".~lock.word.docx#"));

    fs::remove(dir / "c.txt");
    CHECK(hasEv(drain(w), EventKind::Deleted, "c.txt"));

    put(dir / "skip.o", "o");
    put(dir / ".main.c.swp", "vim");  // 편집기 임시 파일은 기본 무시
    put(dir / "main.c~", "backup");
    put(dir / ".config/QtProject.conf", "x");  // 앱 자신의 설정 파일도 무시
    ev = drain(w);
    CHECK(!hasEv(ev, EventKind::Created, "skip.o"));
    CHECK(!hasEv(ev, EventKind::Created, ".main.c.swp"));
    CHECK(!hasEv(ev, EventKind::Created, "main.c~"));
    CHECK(!hasEv(ev, EventKind::Created, ".config/QtProject.conf"));

    w.stop();
    fs::remove_all(dir);
    if (failures) std::printf("%d FAILED\n", failures);
    else std::printf("all passed\n");
    return failures ? 1 : 0;
}
