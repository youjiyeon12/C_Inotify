#pragma once
// 오피스 문서(.pptx · .docx)를 줄 비교할 수 있는 글로 바꾼다. 둘 다 ZIP 안에 XML이 든 형식이라
// miniz로 압축을 풀고 글자와 함께 도형 · 그림 · 표를 한 줄씩 적는다 (글자 서식은 비교하지 않음). Qt와 무관.
//
//   .pptx →  "슬라이드 3장"                                   (첫 줄: 장 수)
//            "[1장] 제목"                                     (문단마다 한 줄, 어느 장인지 앞에 붙인다)
//            "[2장] ▸ 도형 "사각형 3" · 직사각형 · 채우기 #4472C4 · 위치 2.0, 3.0cm · 크기 4.0×2.0cm"
//            "[2장] ▸ 그림 "그림 1" · 위치 … · 크기 … · image1.png 12.3KB"
//            "[2장] ▸ 표 "표 1" · 3행 × 4열 · 위치 … · 크기 …"
//            "[2장] 표 "표 1" 1행 2열: 칸 글자"
//   .docx →  문단마다 한 줄, "▸ 표 1 · 3행 × 4열", "표 1 2행 1열: 칸 글자", "▸ 그림 "그림 1" · 글 안 · 크기 …"
//
// "▸"로 시작하는 줄이 개체(도형 · 그림 · 표 · 차트 · 그룹) 줄이다. 위치 · 크기 · 색이 바뀌면 그 줄이 바뀐다.
#include <optional>
#include <string>
#include <vector>

namespace office {

inline constexpr const char* kObjectMark = "▸ ";  // 개체 줄 표시

enum class Kind { None, Pptx, Docx };

Kind kindOf(const std::string& name);  // 확장자로 판단 (대소문자 무시)
inline bool isOffice(const std::string& name) { return kindOf(name) != Kind::None; }

constexpr size_t kMaxBytes = 100ull * 1024 * 1024;  // 이보다 큰 문서는 풀지 않는다

// 파일 내용(ZIP 바이트)에서 글자를 뽑는다. ZIP이 아니거나 깨졌거나 저장 도중이라 읽을 수 없으면 nullopt
std::optional<std::string> textFromBytes(Kind kind, const std::string& bytes);
// 파일 경로로 바로 (kMaxBytes 넘으면 nullopt)
std::optional<std::string> textOfFile(const std::string& path);
// .pptx 글자에서 장 수 꺼내기 (첫 줄 "슬라이드 N장"). 없으면 -1
int slideCount(const std::string& text);

bool isObjectLine(const std::string& line);  // "▸" 개체 줄인지 ("[2장] " 앞붙임은 건너뛰고 본다)
std::string textOnly(const std::string& text);  // 개체 줄을 뺀 글자 줄만
// 두 글의 개체 줄을 이름별로 비교한 한 줄 요약: "+[2장] 도형 "사각형 4", [1장] 그림 "그림 1" 바뀜, -표 1"
std::string objectSummary(const std::string& before, const std::string& after, size_t maxLen = 160);

}  // namespace office
