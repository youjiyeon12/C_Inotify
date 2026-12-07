#pragma once
// 변경사항 추적: 폴더를 연 순간(또는 "기준 다시 잡기")의 상태를 메모리에 기억해 두고,
// 지금 상태와 비교해 생김 · 고쳐짐 · 사라짐과 바뀐 줄을 알려 준다. 디스크에는 아무것도 쓰지 않는다. Qt와 무관.
//
// 큰 폴더(홈 등)를 위해 기준 잡기를 두 단계로 나눌 수 있다:
//   prepare()로 폴더 · 무시 목록만 정하고(바로 끝남) → 다른 스레드에서 makeBaseline() → 화면 스레드에서 adopt()
// open()은 이 둘을 한 번에 하는 예전 방식이다 (테스트 · 작은 폴더용).
#include <atomic>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

// 경로 -> 내용 해시. 폴더는 "폴더/" 키에 "dir" 값으로 넣어 빈 폴더도 추적한다
using Snapshot = std::map<std::string, std::string>;

struct FileChange {
    char status;  // 'A' 생김, 'M' 고쳐짐, 'D' 사라짐
    std::string path;
};

struct DiffLine {
    char op;  // ' ' 그대로, '+' 추가, '-' 삭제
    std::string text;
};

// 기준 때 내용을 담아 두지 않은 이유 (before()가 nullopt일 때 화면 안내용)
enum class NoBefore { NotInBase, TooBig, Binary, OverBudget };

class Tracker {
public:
    // 파일을 다시 읽지 않으려고 기억해 두는 정보. 크기·수정 시각이 그대로면 해시를 재사용한다
    struct CacheEntry {
        uintmax_t size;
        std::filesystem::file_time_type mtime;
        std::string hash;
        bool settled;  // 해시를 잴 때 이미 수정된 지 오래였는지 (방금 쓰인 파일은 같은 시각에 또 바뀔 수 있어 다시 읽는다)
        bool meta;     // 내용을 안 읽고 크기·시각으로만 잡은 해시 (크기·시각이 그대로면 settled와 상관없이 그대로 쓴다)
    };
    // 다른 스레드에서 만든 기준 (adopt()로 넘겨받는다)
    struct Baseline {
        std::string root;
        Snapshot base;
        std::map<std::string, std::string> data;
        std::map<std::string, NoBefore> skipped;
        size_t kept = 0;
        std::unordered_map<std::string, CacheEntry> cache;
        std::vector<std::string> heavySkipped;  // 무거워서 뺀 폴더 (상대 경로)
        bool cancelled = false;
    };
    // 기준 잡는 진행 상황 (다른 스레드와 같이 본다)
    struct Progress {
        std::atomic<size_t> done{0}, total{0};
        std::atomic<bool> cancel{false};
    };

    bool open(const std::string& root, std::string* err);     // prepare + 지금 상태를 기준으로 (한 번에)
    bool prepare(const std::string& root, std::string* err);  // 폴더 · 무시 목록만 정한다. 기준은 아직 없음
    bool isOpen() const { return !root_.empty(); }
    bool hasBaseline() const { return hasBase_; }
    std::string root() const { return root_.string(); }
    void loadIgnore();  // .trackignore 다시 읽기
    bool isIgnored(const std::string& rel) const { return matchIgnore(ignore_, rel); }
    const std::vector<std::string>& ignorePatterns() const { return ignore_; }
    const std::vector<std::string>& heavySkipped() const { return heavySkipped_; }

    void resetBaseline();  // 지금 상태를 새 기준으로 (이 스레드에서 바로)
    // 기준 만들기: Tracker를 건드리지 않아서 다른 스레드에서 불러도 된다 (progress는 없어도 됨)
    static Baseline makeBaseline(const std::string& root, const std::vector<std::string>& ignore, size_t budget,
                                 Progress* progress = nullptr);
    void adopt(Baseline&& b);  // 다 만든 기준으로 바꾼다 (다른 폴더 것이거나 취소된 것이면 무시)

    // 기본으로 빼던 폴더 하나(감시 폴더 기준 상대 경로)를 다시 감시한다. 지금 켜 둔 동안만 (감시 폴더에 아무것도 안 씀)
    void includeAlso(const std::string& rel);
    const std::vector<std::string>& alsoWatched() const { return also_; }
    // 그 폴더 아래만 기준을 만들어(다른 스레드 가능) 지금 기준에 끼워 넣는다. 지금까지 쌓인 변경사항은 그대로
    static Baseline makeSubBaseline(const std::string& root, const std::string& sub,
                                    const std::vector<std::string>& ignore, size_t budget,
                                    Progress* progress = nullptr);
    void mergeSub(const std::string& sub, Baseline&& b);
    // 감시를 하위 폴더 하나(상대 경로)로 좁힌다. 그 폴더 안의 기준은 그대로 옮겨서, 지금까지 쌓인 변경사항이 남는다
    bool narrowTo(const std::string& sub, std::string* err);
    // 감시 폴더 이름이 바뀌었을 때: 경로만 새 이름으로 (기준 · 변경사항은 상대 경로라 그대로)
    bool relocate(const std::string& newRoot);
    size_t keepBudget() const { return keepBudget_; }

    std::vector<FileChange> status();  // 기준 대비 지금 바뀐 것 (안 바뀐 파일은 다시 읽지 않는다). 기준 없으면 빈 목록
    // 기준 때 내용. 폴더이거나 기준에 없거나 안 담아 둔 파일이면 nullopt (이유는 whyNoBefore)
    std::optional<std::string> before(const std::string& rel) const;
    NoBefore whyNoBefore(const std::string& rel) const;
    // 지금 내용 (오피스 문서는 뽑은 글자). 폴더이거나 없거나 kMaxKeep보다 큰 파일이면 nullopt
    std::optional<std::string> working(const std::string& rel) const;
    size_t keptBytes() const { return keptBytes_; }
    void setKeepBudget(size_t bytes) { keepBudget_ = bytes; }  // 다음 resetBaseline부터 적용 (테스트용)

    // 기본으로 빼는 무거운 폴더 (git 내부, 패키지 · 빌드 결과, 캐시, VS Code 서버). .trackignore에 "!이름"으로 다시 넣을 수 있다
    static const std::vector<std::string>& heavyDirs();
    static bool matchIgnore(const std::vector<std::string>& patterns, const std::string& rel);
    static std::vector<FileChange> changes(const Snapshot& from, const Snapshot& to);
    // 줄 비교 (Myers 알고리즘: 바뀐 곳이 적으면 큰 파일도 빠르다)
    static std::vector<DiffLine> diffLines(const std::string& a, const std::string& b);
    // 한 줄 안에서 글자 비교 (UTF-8 글자 단위). 같은 op가 이어지면 한 조각으로 묶는다
    static std::vector<DiffLine> diffChars(const std::string& a, const std::string& b);
    static bool isBinary(const std::string& data);
    static std::string hashOf(const std::string& data);
    // 비교에 쓸 글자: 오피스 문서는 안의 글자를 뽑고, 그 밖의 파일은 그대로. 바이너리 · 읽기 실패면 nullopt
    static std::optional<std::string> comparableText(const std::string& name, std::string data);
    static constexpr size_t kMaxKeep = 16 * 1024 * 1024;         // 이보다 큰 파일은 내용 비교 생략
    static constexpr size_t kKeepBudget = 64 * 1024 * 1024;      // 기준 내용을 담아 두는 전체 한도
    static constexpr uintmax_t kHashLimit = 16 * 1024 * 1024;    // 이보다 큰 파일은 읽지 않고 크기·시각으로 비교

private:
    std::filesystem::path root_;
    std::vector<std::string> ignore_;
    bool hasBase_ = false;
    Snapshot base_;
    std::map<std::string, std::string> baseData_;  // 기준 때 파일 내용 (텍스트 · kMaxKeep 이하 · 한도 안에서만. 오피스는 뽑은 글자)
    std::map<std::string, NoBefore> baseSkipped_;  // 기준에 있지만 내용을 안 담아 둔 파일과 그 이유
    std::vector<std::string> heavySkipped_;
    std::vector<std::string> also_;  // includeAlso로 다시 넣은 폴더
    size_t keptBytes_ = 0;
    size_t keepBudget_ = kKeepBudget;
    std::unordered_map<std::string, CacheEntry> cache_;
};
