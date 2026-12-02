#pragma once
// 오피스 문서(.pptx · .docx)에서 글자만 뽑아 줄 비교를 할 수 있게 한다. 둘 다 ZIP 안에 XML이 든 형식이라
// miniz로 압축을 풀고 글자 태그만 모은다 (이미지 · 도형 · 서식은 비교하지 않음). Qt와 무관.
//
//   .pptx →  "슬라이드 3장"            (첫 줄: 장 수. 장이 늘거나 줄면 이 줄이 바뀐다)
//            "[1장] 제목"              (문단마다 한 줄, 어느 장인지 앞에 붙인다)
//            "[2장] 본문 첫 문단"
//   .docx →  문단마다 한 줄
#include <optional>
#include <string>
#include <vector>

namespace office {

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

}  // namespace office
