#pragma once
// 실시간 목록에 올릴 줄을 만든다. Qt와 무관.
//  1) 같은 파일에 짧은 시간(350ms) 안에 몰린 이벤트는 한 줄로 합친다 (echo hi > a.txt 의 생성 + 수정 → "생성" 한 줄)
//  2) 줄마다 무엇이 바뀌었는지 설명을 붙인다: 크기 1.2KB → 1.5KB · +3줄 · 바뀐 글자 · 저장 시각
//     직전 상태는 파일마다 기억해 두고(없으면 기준 내용), 다음 이벤트 때 비교한다
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "Watcher.h"

// 파일 하나의 모습 (설명을 만들 때 쓰는 만큼만)
struct FileFacts {
    bool exists = false;
    bool sizeKnown = false;
    uint64_t size = 0;
    int64_t mtime = 0;         // 초 (0이면 모름)
    std::optional<std::string> text;  // 비교할 글자 (텍스트 파일 내용 / 오피스 문서에서 뽑은 글자)
};

struct FeedItem {
    uint64_t id;        // 같은 줄이면 같은 번호 (합쳐지면 merged=true로 같은 번호가 다시 온다)
    bool merged;
    FsEvent ev;         // 합친 결과 (예: 생성 + 수정 → 생성)
    std::string detail; // 줄 아래에 보일 설명. 없으면 빈 문자열
};

class LiveFeed {
public:
    explicit LiveFeed(int64_t windowMs = 350) : window_(windowMs) {}
    // 감시 폴더와 "기준 내용"을 알려 준다 (이전 상태를 기억 못 한 파일은 기준 내용과 비교). 기억은 비운다
    void reset(const std::string& root, std::function<std::optional<std::string>(const std::string&)> baseline);
    void clearMemory();  // 기준을 다시 잡을 때
    void setRoot(const std::string& root) { root_ = root; }  // 감시 폴더 이름이 바뀌었을 때 (기억은 그대로)
    // 이벤트 묶음을 넣으면 화면에 올릴(또는 고칠) 줄을 돌려준다. nowMs: 지금 시각(밀리초)
    std::vector<FeedItem> add(const std::vector<FsEvent>& events, int64_t nowMs);

    static FileFacts readFacts(const std::string& absPath);
    static std::string describe(EventKind kind, const FileFacts* before, const FileFacts& after, const std::string& rel);
    static std::string readableSize(uint64_t bytes);
    // 줄 비교 결과를 한 줄 요약으로: "-하 +히가 / +새 줄" (maxLen 바이트쯤에서 … 로 자름)
    static std::string summarize(const std::string& before, const std::string& after, size_t maxLen = 160);
    static constexpr size_t kMemoryBudget = 64 * 1024 * 1024;  // 파일별 직전 글자를 기억해 두는 전체 한도

private:
    struct Last {
        uint64_t id;
        EventKind kind;
        int64_t ms;
        bool isDir;
        std::string from;  // 이동이면 원래 경로
    };
    struct RowBefore {  // 합쳐지는 동안 "줄이 처음 생길 때의 모습"을 붙잡아 둔다
        uint64_t id;
        int64_t ms;
        std::optional<FileFacts> facts;
    };
    std::optional<FileFacts> remembered(const std::string& rel) const;
    void remember(const std::string& rel, FileFacts f);
    void forget(const std::string& rel);

    int64_t window_;
    uint64_t nextId_ = 1;
    std::string root_;
    std::function<std::optional<std::string>(const std::string&)> baseline_;
    std::unordered_map<std::string, Last> last_;
    std::unordered_map<std::string, RowBefore> rowBefore_;
    std::unordered_map<std::string, FileFacts> memory_;
    size_t memoryBytes_ = 0;
};
