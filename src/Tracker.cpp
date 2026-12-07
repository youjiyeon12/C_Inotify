#include "Tracker.h"

#include <fnmatch.h>

#include <algorithm>
#include <cctype>
#include <chrono>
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
// 내용(줄) 비교를 못 하는 게 뻔한 파일 (기준 내용으로 담아 두지 않는다. 해시는 잰다)
bool obviousBinary(const std::string& rel) {
    static const char* kExt[] = {".o",   ".a",    ".so",  ".obj", ".exe", ".dll", ".class", ".jar", ".pyc",
                                 ".png", ".jpg",  ".jpeg", ".gif", ".webp", ".ico", ".bmp",  ".mp3", ".mp4",
                                 ".mkv", ".wav",  ".zip", ".gz",  ".xz",  ".bz2", ".7z",   ".tar", ".pdf",
                                 ".iso", ".woff", ".woff2", ".ttf", ".otf", ".db",  ".sqlite"};
    auto dot = rel.find_last_of('.');
    if (dot == std::string::npos || rel.find('/', dot) != std::string::npos) return false;
    std::string ext = rel.substr(dot);
    for (char& c : ext) c = char(std::tolower(static_cast<unsigned char>(c)));
    for (const char* e : kExt)
        if (ext == e) return true;
    return false;
}

std::string metaHash(uintmax_t size, fs::file_time_type mtime) {
    return "meta:" + std::to_string(size) + ":" + std::to_string(mtime.time_since_epoch().count());
}

// 폴더를 훑어 스냅샷을 만든다. Tracker 상태를 건드리지 않아서 다른 스레드에서 돌려도 된다.
// 크기 · 수정 시각이 그대로인 파일은 다시 읽지 않고 지난번 해시를 쓴다 (git의 index와 같은 방식).
// 기준을 잡을 때(keepBase)는 한도 안의 텍스트 파일 내용을 담아 두고,
// 한도를 다 썼거나 뻔한 바이너리면 내용은 안 담고 해시만 잰다. kHashLimit보다 큰 파일만 크기·시각으로 비교한다
// prefix가 있으면 root/prefix 아래만 훑고, 경로는 root 기준(prefix/…)으로 적는다 (빼던 폴더를 나중에 넣을 때)
Tracker::Baseline scanTree(const fs::path& root, const std::string& prefix, const std::vector<std::string>& ignore,
                           const std::unordered_map<std::string, Tracker::CacheEntry>& oldCache, bool keepBase,
                           size_t budget, Tracker::Progress* progress) {
    Tracker::Baseline out;
    out.root = root.string();
    out.cache.reserve(oldCache.size());
    const auto now = fs::file_time_type::clock::now();
    const fs::path walk = prefix.empty() ? root : root / prefix;
    const size_t cut = walk.generic_string().size() + 1;
    const std::string pre = prefix.empty() ? "" : prefix + "/";
    auto cancelled = [&] { return progress && progress->cancel.load(std::memory_order_relaxed); };
    auto skipDir = [&](const std::string& rel) {
        return rel.find('\n') != std::string::npos || Tracker::matchIgnore(ignore, rel);
    };

    if (progress) {  // 1) 몇 개인지 먼저 센다 (읽지 않고 이름만 훑어서 빠르다) → 진행률 표시용
        size_t total = 0;
        std::error_code ec;
        for (fs::recursive_directory_iterator it(walk, fs::directory_options::skip_permission_denied, ec), end;
             !ec && it != end; it.increment(ec)) {
            if (cancelled()) return out.cancelled = true, out;
            std::string rel = pre + it->path().generic_string().substr(cut);
            std::error_code sec;
            if (skipDir(rel)) {
                if (it->is_directory(sec) && !it->is_symlink(sec)) it.disable_recursion_pending();
                continue;
            }
            progress->total.store(++total, std::memory_order_relaxed);
        }
    }

    std::error_code ec;
    size_t done = 0;
    for (fs::recursive_directory_iterator it(walk, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (cancelled()) return out.cancelled = true, out;
        std::string rel = pre + it->path().generic_string().substr(cut);
        std::error_code sec;
        fs::file_status st = it->symlink_status(sec);
        if (skipDir(rel)) {
            if (fs::is_directory(st)) {
                it.disable_recursion_pending();
                std::string base = rel.substr(rel.find_last_of('/') + 1);
                if (keepBase && out.heavySkipped.size() < 200 && Tracker::matchIgnore(Tracker::heavyDirs(), base))
                    out.heavySkipped.push_back(rel);
            }
            continue;
        }
        if (progress) progress->done.store(++done, std::memory_order_relaxed);
        if (fs::is_symlink(st)) {  // 바로가기는 가리키는 곳이 바뀌면 "고쳐짐"
            out.base[rel] = "link:" + fs::read_symlink(it->path(), sec).string();
        } else if (fs::is_directory(st)) {
            out.base[rel + "/"] = "dir";
        } else if (fs::is_regular_file(st)) {  // shortcut: 장치 · 소켓 파일은 추적 안 함
            std::error_code e1, e2;
            uintmax_t size = fs::file_size(it->path(), e1);
            auto mtime = fs::last_write_time(it->path(), e2);
            if (e1 || e2) continue;  // 그 사이 지워짐
            // 오피스 문서는 그림 때문에 커도 글자는 작다: 100MB까지 읽어 글자를 뽑는다
            const bool isDoc = office::isOffice(rel);
            const uintmax_t keepLimit = isDoc ? office::kMaxBytes : Tracker::kMaxKeep;
            const uintmax_t hashLimit = isDoc ? office::kMaxBytes : Tracker::kHashLimit;
            auto c = oldCache.find(rel);
            const bool same = c != oldCache.end() && c->second.size == size && c->second.mtime == mtime;

            // 기준을 잡는데 내용을 담아 둘 수 없는 파일: 읽지 않는다 (이유만 적어 둠)
            std::optional<NoBefore> noKeep;
            if (keepBase) {
                if (size > keepLimit) noKeep = NoBefore::TooBig;
                else if (!isDoc && obviousBinary(rel)) noKeep = NoBefore::Binary;
                else if (out.kept >= budget) noKeep = NoBefore::OverBudget;
            }
            const bool wantData = keepBase && !noKeep;
            if (!wantData && same && (c->second.settled || c->second.meta)) {
                if (noKeep) out.skipped[rel] = *noKeep;
                out.base[rel] = c->second.hash;
                out.cache[rel] = c->second;
                continue;
            }
            std::string hash;
            bool meta = false;
            if (size > hashLimit) {
                // 아주 큰 파일(커지는 로그 등)은 통째로 읽지 않는다. 크기나 수정 시각이 바뀌면 "고쳐짐".
                // 그 밖의 파일은 내용을 담아 두지 않더라도(바이너리 · 한도 초과) 읽어서 해시는 잰다:
                // 시각만 바뀐 파일(touch, 같은 내용으로 덮어쓰기)을 "고쳐짐"으로 잘못 보이지 않게.
                // 기준 잡기는 따로 도는 스레드라 조금 느려져도 화면은 멈추지 않는다
                hash = metaHash(size, mtime);
                meta = true;
            } else {
                auto data = readFile(it->path());
                if (!data) continue;
                hash = Tracker::hashOf(*data);
                if (wantData) {
                    if (data->size() > keepLimit) {
                        out.skipped[rel] = NoBefore::TooBig;
                    } else if (auto text = Tracker::comparableText(rel, std::move(*data)); !text) {
                        out.skipped[rel] = NoBefore::Binary;
                    } else if (out.kept + text->size() > budget) {
                        out.skipped[rel] = NoBefore::OverBudget;
                    } else {
                        out.kept += text->size();
                        out.data[rel] = std::move(*text);
                    }
                }
            }
            if (noKeep) out.skipped[rel] = *noKeep;
            // 방금(2초 안) 쓰인 파일은 같은 시각 안에 또 바뀌어도 시각이 안 달라질 수 있어 다음에도 다시 읽는다
            bool settled = now - mtime > std::chrono::seconds(2);
            out.base[rel] = hash;
            out.cache[rel] = {size, mtime, std::move(hash), settled, meta};
        }
    }
    return out;
}
}  // namespace

const std::vector<std::string>& Tracker::heavyDirs() {
    static const std::vector<std::string> v = {".git",  "node_modules", ".cache",      ".npm",  ".vscode-server",
                                               "build", "__pycache__",  ".venv",       ".gradle", "cmake-build-*",
                                               ".local"};
    return v;
}

bool Tracker::open(const std::string& root, std::string* err) {
    if (!prepare(root, err)) return false;
    resetBaseline();
    return true;
}

bool Tracker::prepare(const std::string& root, std::string* err) {
    std::error_code ec;
    fs::path r = fs::canonical(root, ec);
    if (ec || !fs::is_directory(r)) {
        if (err) *err = "폴더를 열 수 없어요: " + root;
        return false;
    }
    root_ = r;
    hasBase_ = false;
    base_.clear();
    baseData_.clear();
    baseSkipped_.clear();
    heavySkipped_.clear();
    keptBytes_ = 0;
    cache_.clear();
    also_.clear();
    loadIgnore();
    return true;
}

void Tracker::includeAlso(const std::string& rel) {
    if (rel.empty() || std::find(also_.begin(), also_.end(), rel) != also_.end()) return;
    also_.push_back(rel);
    ignore_.push_back("!" + rel);
}

Tracker::Baseline Tracker::makeSubBaseline(const std::string& root, const std::string& sub,
                                           const std::vector<std::string>& ignore, size_t budget,
                                           Progress* progress) {
    return scanTree(root, sub, ignore, {}, true, budget, progress);
}

void Tracker::mergeSub(const std::string& sub, Baseline&& b) {
    if (b.cancelled || b.root != root_.string() || !hasBase_) return;
    base_[sub + "/"] = "dir";  // 그 폴더 자체도 기준에 (안 그러면 "새로 생김"으로 보임)
    for (auto& [k, v] : b.base) base_[k] = std::move(v);
    for (auto& [k, v] : b.data) baseData_[k] = std::move(v);
    for (auto& [k, v] : b.skipped) baseSkipped_[k] = v;
    for (auto& [k, v] : b.cache) cache_[k] = std::move(v);
    keptBytes_ += b.kept;
    heavySkipped_.erase(std::remove(heavySkipped_.begin(), heavySkipped_.end(), sub), heavySkipped_.end());
    heavySkipped_.insert(heavySkipped_.end(), b.heavySkipped.begin(), b.heavySkipped.end());
}

namespace {
// "pre"로 시작하는 키만 남기고 그 앞부분을 떼어 낸다 (하위 폴더로 좁힐 때 경로를 새 감시 폴더 기준으로)
template <class M>
M stripKeys(M& m, const std::string& pre) {
    M out;
    for (auto& [k, v] : m)
        if (k.size() > pre.size() && k.compare(0, pre.size(), pre) == 0) out.emplace(k.substr(pre.size()), std::move(v));
    return out;
}
std::vector<std::string> stripList(const std::vector<std::string>& v, const std::string& pre) {
    std::vector<std::string> out;
    for (auto& s : v)
        if (s.size() > pre.size() && s.compare(0, pre.size(), pre) == 0) out.push_back(s.substr(pre.size()));
    return out;
}
}  // namespace

bool Tracker::narrowTo(const std::string& sub, std::string* err) {
    std::error_code ec;
    fs::path r = fs::canonical(root_ / sub, ec);
    if (ec || !fs::is_directory(r) || sub.empty()) {
        if (err) *err = "폴더를 열 수 없어요: " + sub;
        return false;
    }
    const std::string pre = sub + "/";
    base_ = stripKeys(base_, pre);
    baseData_ = stripKeys(baseData_, pre);
    baseSkipped_ = stripKeys(baseSkipped_, pre);
    cache_ = stripKeys(cache_, pre);
    heavySkipped_ = stripList(heavySkipped_, pre);
    also_ = stripList(also_, pre);
    keptBytes_ = 0;
    for (auto& [k, v] : baseData_) keptBytes_ += v.size();
    root_ = r;
    loadIgnore();  // 새 감시 폴더의 .trackignore
    // 새 무시 목록에 걸리는 것은 기준에서도 뺀다 (안 그러면 "사라짐"으로 보임)
    for (auto it = base_.begin(); it != base_.end();) {
        std::string k = it->first;
        if (!k.empty() && k.back() == '/') k.pop_back();
        it = isIgnored(k) ? base_.erase(it) : std::next(it);
    }
    return true;
}

bool Tracker::relocate(const std::string& newRoot) {
    std::error_code ec;
    fs::path r = fs::canonical(newRoot, ec);
    if (ec || !fs::is_directory(r)) return false;
    root_ = r;
    return true;
}

void Tracker::loadIgnore() {
    // 편집기가 만들었다 지우는 임시 파일 (vim 스왑 · 저장 시험 파일 · 사용 기록, 백업~, emacs 잠금)은 기본으로 뺀다
    // + 오피스 프로그램의 잠금 · 임시 파일 (MS Office ~$문서.docx, LibreOffice .~lock.문서#, 저장용 *.tmp, gedit 저장 임시 파일)
    // + 이 앱(Qt)이 폴더 고르기 창을 닫을 때 쓰는 설정 파일
    // + Node 계열 편집기 · 도구의 저장 임시 파일 (a.txt.tmp.21220.5e1b… 에 쓰고 a.txt로 바꿔치기)
    // + 무거운 폴더 (heavyDirs): 바뀌는 게 많아도 사람이 볼 일이 거의 없고, 홈을 감시할 때 잡음 · 시간의 대부분
    ignore_ = {".*.sw?", "*~",   "4913",           ".viminfo*",         ".#*",
               "~$*",    "*.tmp", ".~lock.*#", ".goutputstream-*", "QtProject.conf*",
               "*.tmp.[0-9]*"};
    ignore_.insert(ignore_.end(), heavyDirs().begin(), heavyDirs().end());
    std::istringstream in(readFile(root_ / ".trackignore").value_or(""));
    for (std::string line; std::getline(in, line);) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '/'))
            line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        if (line[0] == '!') {  // "!build" → 기본으로 빼던 것을 다시 감시
            std::string pat = line.substr(1);
            while (!pat.empty() && pat.back() == '/') pat.pop_back();
            ignore_.erase(std::remove(ignore_.begin(), ignore_.end(), pat), ignore_.end());
            continue;
        }
        ignore_.push_back(line);
    }
    for (auto& rel : also_) ignore_.push_back("!" + rel);  // 화면에서 "이 폴더도 감시하기"로 넣은 것
}

bool Tracker::matchIgnore(const std::vector<std::string>& patterns, const std::string& rel) {
    // 경로의 앞부분(상위 폴더)마다 검사해서, 무시한 폴더 안의 것도 무시된다.
    // "!경로"는 그 폴더만 콕 집어 다시 감시한다는 뜻 (그 폴더 이름은 검사 안 함, 안쪽 것은 따로 검사)
    for (size_t end = rel.find('/');; end = rel.find('/', end + 1)) {
        std::string prefix = rel.substr(0, end);
        if (prefix.empty()) break;
        std::string base = prefix.substr(prefix.find_last_of('/') + 1);
        bool included = false;
        for (auto& pat : patterns)
            if (pat[0] == '!' && pat.compare(1, std::string::npos, prefix) == 0) included = true;
        for (auto& pat : patterns) {
            if (included) break;
            if (pat[0] == '!') continue;
            if (fnmatch(pat.c_str(), prefix.c_str(), 0) == 0 || fnmatch(pat.c_str(), base.c_str(), 0) == 0)
                return true;
        }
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

Tracker::Baseline Tracker::makeBaseline(const std::string& root, const std::vector<std::string>& ignore,
                                        size_t budget, Progress* progress) {
    return scanTree(root, "", ignore, {}, true, budget, progress);
}

void Tracker::adopt(Baseline&& b) {
    if (b.cancelled || b.root != root_.string()) return;
    base_ = std::move(b.base);
    baseData_ = std::move(b.data);
    baseSkipped_ = std::move(b.skipped);
    keptBytes_ = b.kept;
    cache_ = std::move(b.cache);
    heavySkipped_ = std::move(b.heavySkipped);
    hasBase_ = true;
}

void Tracker::resetBaseline() {
    if (!isOpen()) return;
    adopt(scanTree(root_, "", ignore_, cache_, true, keepBudget_, nullptr));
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

std::vector<FileChange> Tracker::status() {
    if (!hasBase_) return {};
    auto now = scanTree(root_, "", ignore_, cache_, false, 0, nullptr);
    cache_ = std::move(now.cache);  // 사라진 파일 정보는 버린다
    return changes(base_, now.base);
}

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
