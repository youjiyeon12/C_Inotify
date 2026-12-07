#include "LiveFeed.h"

#include <sys/stat.h>

#include <algorithm>
#include <ctime>
#include <fstream>
#include <sstream>

#include "OfficeText.h"
#include "Tracker.h"

namespace {
// 실시간 설명용으로 글자를 읽는 한도: 이벤트마다 읽으니 변경사항 탭(16MB)보다 작게 잡는다
constexpr uint64_t kLiveTextLimit = 2 * 1024 * 1024;

int countLines(const std::string& s) {
    if (s.empty()) return 0;
    int n = int(std::count(s.begin(), s.end(), '\n'));
    return s.back() == '\n' ? n : n + 1;
}

// 자르더라도 UTF-8 글자 중간에서 자르지 않는다
std::string cut(const std::string& s, size_t maxLen) {
    if (s.size() <= maxLen) return s;
    size_t n = maxLen;
    while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;
    return s.substr(0, n) + "…";
}

std::string signedNum(long long v, const char* unit) {
    return (v > 0 ? "+" : "") + std::to_string(v) + unit;
}

// pptx 글자의 첫 줄("슬라이드 N장")은 장 수 비교로 따로 보여 주니 요약에서는 뺀다
std::string withoutSlideHead(const std::string& t) {
    if (office::slideCount(t) < 0) return t;
    auto nl = t.find('\n');
    return nl == std::string::npos ? std::string() : t.substr(nl + 1);
}
}  // namespace

std::string LiveFeed::readableSize(uint64_t bytes) {
    if (bytes < 1024) return std::to_string(bytes) + "B";
    static const char* const kUnit[] = {"KB", "MB", "GB", "TB"};
    double v = double(bytes);
    int u = -1;
    do {
        v /= 1024.0;
        ++u;
    } while (v >= 1024.0 && u < 3);
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.1f%s", v, kUnit[u]);
    return buf;
}

FileFacts LiveFeed::readFacts(const std::string& absPath) {
    FileFacts f;
    struct stat st;
    if (::stat(absPath.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) return f;
    f.exists = true;
    f.sizeKnown = true;
    f.size = uint64_t(st.st_size);
    f.mtime = int64_t(st.st_mtime);
    if (office::isOffice(absPath)) {
        f.text = office::textOfFile(absPath);
    } else if (f.size <= kLiveTextLimit) {
        std::ifstream in(absPath, std::ios::binary);
        std::ostringstream ss;
        ss << in.rdbuf();
        std::string data = ss.str();
        if (in && !Tracker::isBinary(data)) f.text = std::move(data);
    }
    return f;
}

std::string LiveFeed::summarize(const std::string& before, const std::string& after, size_t maxLen) {
    auto lines = Tracker::diffLines(before, after);
    std::vector<std::string> pieces;
    size_t total = 0;
    auto push = [&](std::string p) {
        if (p.empty()) return;
        total += p.size() + 3;
        pieces.push_back(std::move(p));
    };
    for (size_t i = 0; i < lines.size() && total < maxLen;) {
        if (lines[i].op == ' ') {
            ++i;
            continue;
        }
        // 이어진 "지운 줄들" 뒤의 "넣은 줄들"은 하나씩 짝지어 글자 단위로 보여 준다 (안녕하세요 → 안녕히가세요 = -하 +히가)
        size_t delStart = i;
        while (i < lines.size() && lines[i].op == '-') ++i;
        size_t addStart = i;
        while (i < lines.size() && lines[i].op == '+') ++i;
        size_t dels = addStart - delStart, adds = i - addStart, pairs = std::min(dels, adds);
        for (size_t k = 0; k < pairs; ++k) {
            const std::string& a = lines[delStart + k].text;
            const std::string& b = lines[addStart + k].text;
            if (a.size() > 2000 || b.size() > 2000) {
                push("-" + a + " +" + b);
                continue;
            }
            std::string p;
            for (auto& seg : Tracker::diffChars(a, b)) {
                if (seg.op == ' ') continue;
                if (!p.empty()) p += ' ';
                p += seg.op + seg.text;
            }
            push(p);
        }
        for (size_t k = pairs; k < dels; ++k)
            if (!lines[delStart + k].text.empty()) push("-" + lines[delStart + k].text);
        for (size_t k = pairs; k < adds; ++k)
            if (!lines[addStart + k].text.empty()) push("+" + lines[addStart + k].text);
    }
    std::string out;
    for (auto& p : pieces) out += (out.empty() ? "" : " / ") + p;
    return cut(out, maxLen);
}

std::string LiveFeed::describe(EventKind kind, const FileFacts* before, const FileFacts& after, const std::string& rel) {
    const office::Kind doc = office::kindOf(rel);
    std::vector<std::string> parts;
    auto shape = [&](const FileFacts& f) {  // 크기 · 줄 수 (오피스 문서는 압축 크기 대신 장 · 문단 수)
        if (doc == office::Kind::None) {
            if (f.sizeKnown) parts.push_back(readableSize(f.size));
            if (f.text) parts.push_back(std::to_string(countLines(*f.text)) + "줄");
        } else if (f.text) {
            if (doc == office::Kind::Pptx) parts.push_back("슬라이드 " + std::to_string(office::slideCount(*f.text)) + "장");
            else parts.push_back("문단 " + std::to_string(countLines(office::textOnly(*f.text))) + "개");
        }
    };

    switch (kind) {
        case EventKind::Created:
        case EventKind::Moved:
            if (after.exists) shape(after);
            break;
        case EventKind::Deleted:
            if (before) {
                shape(*before);
                if (!parts.empty()) parts.front() = "지우기 전 " + parts.front();
            }
            break;
        case EventKind::Modified: {
            if (!after.exists) break;
            if (!before) {  // 직전 모습을 모르는 파일: 지금 모습만
                shape(after);
                if (!parts.empty()) parts.front() = "지금 " + parts.front();
            } else {
                if (doc == office::Kind::None && before->sizeKnown && before->size != after.size)
                    parts.push_back(readableSize(before->size) + " → " + readableSize(after.size));
                if (before->text && after.text) {
                    if (doc == office::Kind::None) {
                        int d = countLines(*after.text) - countLines(*before->text);
                        if (d) parts.push_back(signedNum(d, "줄"));
                    } else if (doc == office::Kind::Pptx) {
                        int d = office::slideCount(*after.text) - office::slideCount(*before->text);
                        if (d) parts.push_back("슬라이드 " + signedNum(d, "장"));
                    }
                    if (doc == office::Kind::None) {
                        std::string sum = summarize(*before->text, *after.text);
                        if (!sum.empty()) parts.push_back(sum);
                        else if (*before->text == *after.text) parts.push_back("내용 같음");
                    } else {  // 오피스: 글자와 개체(도형 · 그림 · 표)를 따로
                        std::string sum = summarize(withoutSlideHead(office::textOnly(*before->text)),
                                                    withoutSlideHead(office::textOnly(*after.text)));
                        std::string obj = office::objectSummary(*before->text, *after.text);
                        if (!sum.empty()) parts.push_back("텍스트: " + sum);
                        if (!obj.empty()) parts.push_back("개체: " + obj);
                        if (sum.empty() && obj.empty() && *before->text == *after.text)
                            parts.push_back("글자 · 도형 · 표는 그대로 (서식만 바뀐 듯)");
                    }
                } else if (doc == office::Kind::None && before->sizeKnown && before->size == after.size) {
                    parts.push_back(readableSize(after.size));
                }
            }
            if (after.mtime) {
                time_t t = time_t(after.mtime);
                tm lt;
                localtime_r(&t, &lt);
                char buf[24];
                std::strftime(buf, sizeof buf, "%H:%M:%S 저장", &lt);
                parts.push_back(buf);
            }
            break;
        }
        default: break;
    }
    std::string out;
    for (auto& p : parts) out += (out.empty() ? "" : " · ") + p;
    return out;
}

void LiveFeed::reset(const std::string& root,
                     std::function<std::optional<std::string>(const std::string&)> baseline) {
    root_ = root;
    baseline_ = std::move(baseline);
    last_.clear();
    clearMemory();
}

void LiveFeed::clearMemory() {
    memory_.clear();
    rowBefore_.clear();
    memoryBytes_ = 0;
}

std::optional<FileFacts> LiveFeed::remembered(const std::string& rel) const {
    auto it = memory_.find(rel);
    if (it != memory_.end()) return it->second;
    if (!baseline_) return std::nullopt;
    auto text = baseline_(rel);
    if (!text) return std::nullopt;
    FileFacts f;
    f.exists = true;
    f.sizeKnown = !office::isOffice(rel);  // 오피스는 뽑은 글자라 크기를 모른다
    f.size = text->size();
    f.text = std::move(text);
    return f;
}

void LiveFeed::remember(const std::string& rel, FileFacts f) {
    forget(rel);
    size_t bytes = f.text ? f.text->size() : 0;
    if (memoryBytes_ + bytes > kMemoryBudget) {  // 한도를 넘으면 기억을 비우고 다시 (기준 내용으로 돌아간다)
        memory_.clear();
        memoryBytes_ = 0;
    }
    memoryBytes_ += bytes;
    memory_[rel] = std::move(f);
}

void LiveFeed::forget(const std::string& rel) {
    auto it = memory_.find(rel);
    if (it == memory_.end()) return;
    memoryBytes_ -= it->second.text ? it->second.text->size() : 0;
    memory_.erase(it);
}

std::vector<FeedItem> LiveFeed::add(const std::vector<FsEvent>& events, int64_t nowMs) {
    // 합치기 창이 지난 것은 정리
    for (auto it = rowBefore_.begin(); it != rowBefore_.end();)
        it = nowMs - it->second.ms > 2 * window_ ? rowBefore_.erase(it) : std::next(it);
    if (last_.size() > 4096)
        for (auto it = last_.begin(); it != last_.end();)
            it = nowMs - it->second.ms > window_ ? last_.erase(it) : std::next(it);

    std::vector<FeedItem> out;
    for (const FsEvent& e : events) {
        if (e.kind == EventKind::Overflow) {
            out.push_back({nextId_++, false, e, ""});
            continue;
        }
        const std::string& rel = e.path;
        FeedItem item{0, false, e, ""};

        auto last = last_.find(rel);
        bool canMerge = last != last_.end() && e.kind != EventKind::Moved && nowMs - last->second.ms < window_ &&
                        last->second.isDir == e.isDir;
        if (canMerge) {
            // 생성/이동 뒤 수정 → 그대로 생성/이동, 지운 뒤 다시 생성 · 수정 → 수정, 무엇이든 뒤에 삭제 → 삭제
            EventKind prev = last->second.kind, kind;
            if (e.kind == EventKind::Deleted) kind = EventKind::Deleted;
            else if (prev == EventKind::Deleted) kind = EventKind::Modified;
            else kind = prev;
            item.id = last->second.id;
            item.merged = true;
            item.ev.kind = kind;
            item.ev.fromPath = kind == EventKind::Moved ? last->second.from : std::string();
            last->second.kind = kind;
            last->second.ms = nowMs;
        } else {
            item.id = nextId_++;
            std::optional<FileFacts> before;
            if (!e.isDir) before = remembered(e.kind == EventKind::Moved ? e.fromPath : rel);
            rowBefore_[rel] = {item.id, nowMs, before};
            last_[rel] = {item.id, e.kind, nowMs, e.isDir, e.fromPath};
            if (e.kind == EventKind::Moved) {
                last_.erase(e.fromPath);
                if (before) remember(rel, *before);
                forget(e.fromPath);
            }
        }

        if (!e.isDir) {
            FileFacts after;
            if (item.ev.kind != EventKind::Deleted) after = readFacts(root_ + "/" + rel);
            const FileFacts* before = nullptr;
            auto rb = rowBefore_.find(rel);
            if (rb != rowBefore_.end() && rb->second.id == item.id && rb->second.facts) before = &*rb->second.facts;
            item.detail = describe(item.ev.kind, before, after, rel);
            if (item.ev.kind == EventKind::Deleted) forget(rel);
            else if (after.exists) remember(rel, std::move(after));
        }
        out.push_back(std::move(item));
    }
    return out;
}
