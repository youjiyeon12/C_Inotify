#include "Tracker.h"

#include <fnmatch.h>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <unordered_map>

#include "OfficeText.h"

namespace fs = std::filesystem;

namespace {
std::optional<std::string> readFile(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return std::nullopt;
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}
}  // namespace

bool Tracker::open(const std::string& root, std::string* err) {
    std::error_code ec;
    fs::path r = fs::canonical(root, ec);
    if (ec || !fs::is_directory(r)) {
        if (err) *err = "폴더를 열 수 없어요: " + root;
        return false;
    }
    root_ = r;
    loadIgnore();
    resetBaseline();
    return true;
}

void Tracker::loadIgnore() {
    // 편집기가 만들었다 지우는 임시 파일 (vim 스왑 · 저장 시험 파일 · 사용 기록, 백업~, emacs 잠금)은 기본으로 뺀다
    // + 오피스 프로그램의 잠금 · 임시 파일 (MS Office ~$문서.docx, LibreOffice .~lock.문서#, 저장용 *.tmp, gedit 저장 임시 파일)
    // + 이 앱(Qt)이 폴더 고르기 창을 닫을 때 쓰는 설정 파일
    ignore_ = {".*.sw?", "*~",   "4913",           ".viminfo*",         ".#*",
               "~$*",    "*.tmp", ".~lock.*#", ".goutputstream-*", "QtProject.conf*"};
    std::istringstream in(readFile(root_ / ".trackignore").value_or(""));
    for (std::string line; std::getline(in, line);) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '/'))
            line.pop_back();
        if (!line.empty() && line[0] != '#') ignore_.push_back(line);
    }
}

bool Tracker::isIgnored(const std::string& rel) const {
    // 경로의 앞부분(상위 폴더)마다 검사해서, 무시한 폴더 안의 것도 무시된다
    for (size_t end = rel.find('/');; end = rel.find('/', end + 1)) {
        std::string prefix = rel.substr(0, end);
        if (prefix.empty()) break;
        std::string base = prefix.substr(prefix.find_last_of('/') + 1);
        for (auto& pat : ignore_)
            if (fnmatch(pat.c_str(), prefix.c_str(), 0) == 0 || fnmatch(pat.c_str(), base.c_str(), 0) == 0)
                return true;
        if (end == std::string::npos) break;
    }
    return false;
}

std::string Tracker::hashOf(const std::string& data) {
    unsigned long long h = 1469598103934665603ULL;  // FNV-1a 64비트
    for (unsigned char c : data) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    char buf[17];
    std::snprintf(buf, sizeof buf, "%016llx", h);
    return buf;
}

bool Tracker::isBinary(const std::string& data) { return data.find('\0') != std::string::npos; }

Snapshot Tracker::scan(bool keepBase) {
    // 크기 · 수정 시각이 그대로인 파일은 다시 읽지 않고 지난번 해시를 쓴다 (git의 index와 같은 방식).
    // 기준을 잡을 때(keepBase)는 내용을 담아 둬야 하니 kMaxKeep 이하 파일은 읽는다
    Snapshot snap;
    std::unordered_map<std::string, CacheEntry> nextCache;
    nextCache.reserve(cache_.size());
    const auto now = fs::file_time_type::clock::now();
    std::error_code ec;
    const size_t cut = root_.generic_string().size() + 1;
    for (fs::recursive_directory_iterator it(root_, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        std::string rel = it->path().generic_string().substr(cut);
        std::error_code sec;
        fs::file_status st = it->symlink_status(sec);
        if (rel.find('\n') != std::string::npos || isIgnored(rel)) {
            if (fs::is_directory(st)) it.disable_recursion_pending();
            continue;
        }
        if (fs::is_symlink(st)) {  // 바로가기는 가리키는 곳이 바뀌면 "고쳐짐"
            snap[rel] = "link:" + fs::read_symlink(it->path(), sec).string();
        } else if (fs::is_directory(st)) {
            snap[rel + "/"] = "dir";
        } else if (fs::is_regular_file(st)) {  // shortcut: 장치 · 소켓 파일은 추적 안 함
            std::error_code e1, e2;
            uintmax_t size = fs::file_size(it->path(), e1);
            auto mtime = fs::last_write_time(it->path(), e2);
            if (e1 || e2) continue;  // 그 사이 지워짐
            // 오피스 문서는 그림 때문에 커도 글자는 작다: 100MB까지 읽어 글자를 뽑는다
            const bool isDoc = office::isOffice(rel);
            const uintmax_t keepLimit = isDoc ? office::kMaxBytes : kMaxKeep;
            const uintmax_t hashLimit = isDoc ? office::kMaxBytes : kHashLimit;
            bool wantData = keepBase && size <= keepLimit;
            auto c = cache_.find(rel);
            if (!wantData && c != cache_.end() && c->second.settled && c->second.size == size &&
                c->second.mtime == mtime) {
                if (keepBase) baseSkipped_[rel] = NoBefore::TooBig;  // 기준을 잡는데 안 읽었다 = keepLimit보다 큼
                snap[rel] = c->second.hash;
                nextCache[rel] = std::move(c->second);
                continue;
            }
            std::string hash;
            if (size > hashLimit) {
                // 아주 큰 파일(커지는 로그 등)은 매번 통째로 읽지 않는다. 크기나 수정 시각이 바뀌면 "고쳐짐"
                hash = "meta:" + std::to_string(size) + ":" + std::to_string(mtime.time_since_epoch().count());
            } else {
                auto data = readFile(it->path());
                if (!data) continue;
                hash = hashOf(*data);
                if (keepBase) {
                    if (data->size() > keepLimit) {
                        baseSkipped_[rel] = NoBefore::TooBig;
                    } else if (auto text = comparableText(rel, std::move(*data)); !text) {
                        baseSkipped_[rel] = NoBefore::Binary;
                    } else if (keptBytes_ + text->size() > keepBudget_) {
                        baseSkipped_[rel] = NoBefore::OverBudget;
                    } else {
                        keptBytes_ += text->size();
                        baseData_[rel] = std::move(*text);
                    }
                }
            }
            if (keepBase && size > hashLimit) baseSkipped_[rel] = NoBefore::TooBig;
            // 방금(2초 안) 쓰인 파일은 같은 시각 안에 또 바뀌어도 시각이 안 달라질 수 있어 다음에도 다시 읽는다
            bool settled = now - mtime > std::chrono::seconds(2);
            snap[rel] = hash;
            nextCache[rel] = {size, mtime, std::move(hash), settled};
        }
    }
    cache_ = std::move(nextCache);  // 사라진 파일 정보는 버린다
    return snap;
}

void Tracker::resetBaseline() {
    baseData_.clear();
    baseSkipped_.clear();
    keptBytes_ = 0;
    base_ = scan(true);
}

NoBefore Tracker::whyNoBefore(const std::string& rel) const {
    auto it = baseSkipped_.find(rel);
    return it == baseSkipped_.end() ? NoBefore::NotInBase : it->second;
}

std::vector<FileChange> Tracker::changes(const Snapshot& from, const Snapshot& to) {
    std::vector<FileChange> out;
    for (auto& [path, hash] : to) {
        auto it = from.find(path);
        if (it == from.end()) out.push_back({'A', path});
        else if (it->second != hash) out.push_back({'M', path});
    }
    for (auto& [path, hash] : from)
        if (!to.count(path)) out.push_back({'D', path});
    std::sort(out.begin(), out.end(), [](auto& a, auto& b) { return a.path < b.path; });
    return out;
}

std::vector<FileChange> Tracker::status() { return changes(base_, scan(false)); }

std::optional<std::string> Tracker::before(const std::string& rel) const {
    auto it = baseData_.find(rel);
    if (it == baseData_.end()) return std::nullopt;
    return it->second;
}

std::optional<std::string> Tracker::working(const std::string& rel) const {
    if (!rel.empty() && rel.back() == '/') return std::nullopt;
    // 큰 파일(로그 등)은 통째로 읽지 않는다: 읽고 줄 비교를 그리느라 화면이 멈춘다
    std::error_code ec;
    auto size = fs::file_size(root_ / rel, ec);
    if (office::isOffice(rel)) {
        if (ec || size > office::kMaxBytes) return std::nullopt;
        auto data = readFile(root_ / rel);
        return data ? comparableText(rel, std::move(*data)) : std::nullopt;
    }
    if (ec || size > kMaxKeep) return std::nullopt;
    return readFile(root_ / rel);
}

std::optional<std::string> Tracker::comparableText(const std::string& name, std::string data) {
    office::Kind kind = office::kindOf(name);
    if (kind != office::Kind::None) return office::textFromBytes(kind, data);
    if (isBinary(data)) return std::nullopt;
    return data;
}

namespace {
// Myers 차이 찾기: 두 수열 a, b를 같은(' ') · 지움('-') · 넣음('+') 순서로 돌려준다.
// 걸리는 시간이 (길이 × 바뀐 수)라서, 큰 파일이라도 조금만 바뀌었으면 빠르다.
// 바뀐 수가 maxD를 넘으면 (메모리가 바뀐 수의 제곱만큼 필요해서) 가운데를 "전부 지움 + 전부 넣음"으로 돌려준다
struct Step {
    char op;
    size_t i;  // ' ' · '-'면 a의 위치, '+'면 b의 위치
};

std::vector<Step> myers(const std::vector<int>& a, const std::vector<int>& b, int maxD) {
    const int n = int(a.size()), m = int(b.size());
    std::vector<Step> out;
    // 앞뒤로 같은 부분은 먼저 떼어 낸다 (보통 대부분이 여기서 끝난다)
    int pre = 0;
    while (pre < n && pre < m && a[pre] == b[pre]) ++pre;
    int suf = 0;
    while (suf < n - pre && suf < m - pre && a[n - 1 - suf] == b[m - 1 - suf]) ++suf;
    for (int i = 0; i < pre; ++i) out.push_back({' ', size_t(i)});

    const int N = n - pre - suf, M = m - pre - suf;
    auto A = [&](int x) { return a[pre + x]; };
    auto B = [&](int y) { return b[pre + y]; };
    const int D = std::min(N + M, maxD);
    // trace[d] = d번째 라운드를 시작할 때의 V (k가 -(d+1)..d+1인 부분만 담아 둔다)
    std::vector<std::vector<int>> trace;
    std::vector<int> V(2 * D + 3, 0);
    const int off = D + 1;
    int found = -1;
    for (int d = 0; d <= D && found < 0; ++d) {
        trace.emplace_back(V.begin() + (off - d - 1), V.begin() + (off + d + 2));
        for (int k = -d; k <= d; k += 2) {
            int x = (k == -d || (k != d && V[off + k - 1] < V[off + k + 1])) ? V[off + k + 1] : V[off + k - 1] + 1;
            int y = x - k;
            while (x < N && y < M && A(x) == B(y)) ++x, ++y;
            V[off + k] = x;
            if (x >= N && y >= M) {
                found = d;
                break;
            }
        }
    }

    if (found < 0) {  // 너무 많이 바뀜: 가운데는 통째로 바뀐 것으로
        for (int x = 0; x < N; ++x) out.push_back({'-', size_t(pre + x)});
        for (int y = 0; y < M; ++y) out.push_back({'+', size_t(pre + y)});
    } else {
        std::vector<Step> mid;
        int x = N, y = M;
        for (int d = found; d >= 0; --d) {
            const auto& v = trace[d];
            auto at = [&](int k) { return v[k + d + 1]; };
            int k = x - y;
            int prevK = (k == -d || (k != d && at(k - 1) < at(k + 1))) ? k + 1 : k - 1;
            int prevX = d == 0 ? 0 : at(prevK);
            int prevY = d == 0 ? 0 : prevX - prevK;
            while (x > prevX && y > prevY) mid.push_back({' ', size_t(pre + --x)}), --y;
            if (d > 0) {
                if (x == prevX) mid.push_back({'+', size_t(pre + prevY)});
                else mid.push_back({'-', size_t(pre + prevX)});
            }
            x = prevX, y = prevY;
        }
        out.insert(out.end(), mid.rbegin(), mid.rend());
    }
    for (int i = 0; i < suf; ++i) out.push_back({' ', size_t(n - suf + i)});
    return out;
}

// UTF-8 글자 하나씩 자르기 (한글이 깨지지 않게)
std::vector<std::string> utf8Chars(const std::string& s) {
    std::vector<std::string> v;
    for (size_t i = 0; i < s.size();) {
        unsigned char c = s[i];
        size_t len = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
        len = std::min(len, s.size() - i);
        v.push_back(s.substr(i, len));
        i += len;
    }
    return v;
}

// 문자열마다 번호를 붙여 비교를 빠르게 (같은 문자열 = 같은 번호)
template <class Vec>
std::pair<std::vector<int>, std::vector<int>> intern(const Vec& a, const Vec& b) {
    std::unordered_map<std::string, int> id;
    auto conv = [&](const Vec& v) {
        std::vector<int> out;
        out.reserve(v.size());
        for (auto& s : v) out.push_back(id.emplace(s, int(id.size())).first->second);
        return out;
    };
    auto ia = conv(a);
    return {ia, conv(b)};
}
}  // namespace

std::vector<DiffLine> Tracker::diffLines(const std::string& a, const std::string& b) {
    auto split = [](const std::string& s) {
        std::vector<std::string> v;
        std::istringstream in(s);
        for (std::string l; std::getline(in, l);) v.push_back(l);
        return v;
    };
    auto A = split(a), B = split(b);
    auto [ia, ib] = intern(A, B);
    std::vector<DiffLine> out;
    for (auto& s : myers(ia, ib, 3000)) out.push_back({s.op, s.op == '+' ? B[s.i] : A[s.i]});
    return out;
}

std::vector<DiffLine> Tracker::diffChars(const std::string& a, const std::string& b) {
    auto A = utf8Chars(a), B = utf8Chars(b);
    auto [ia, ib] = intern(A, B);
    std::vector<DiffLine> out;
    for (auto& s : myers(ia, ib, 1000)) {
        const std::string& ch = s.op == '+' ? B[s.i] : A[s.i];
        if (!out.empty() && out.back().op == s.op) out.back().text += ch;
        else out.push_back({s.op, ch});
    }
    return out;
}
