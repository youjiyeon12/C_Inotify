#include "Watcher.h"

#include <sys/inotify.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <fstream>

#include "Log.h"

namespace fs = std::filesystem;

namespace {
// IN_CLOSE_WRITE를 "수정"으로 쓴다: IN_MODIFY는 write()마다 와서 너무 시끄럽다
constexpr uint32_t kMask = IN_CREATE | IN_DELETE | IN_CLOSE_WRITE | IN_MOVED_FROM | IN_MOVED_TO |
                           IN_ONLYDIR | IN_DONT_FOLLOW | IN_EXCL_UNLINK;

bool underDir(const std::string& path, const std::string& dir) {
    return path == dir || (path.size() > dir.size() && path.compare(0, dir.size(), dir) == 0 &&
                           path[dir.size()] == '/');
}
}  // namespace

Watcher::Watcher(std::function<bool(const std::string&)> ignore) : ignore_(std::move(ignore)) {}

Watcher::~Watcher() { stop(); }

bool Watcher::start(const std::string& root) {
    stop();
    root_ = fs::path(root).lexically_normal().string();
    while (root_.size() > 1 && root_.back() == '/') root_.pop_back();
    fd_ = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (fd_ < 0) {
        err_ = std::string("inotify를 열 수 없어요: ") + std::strerror(errno);
        return false;
    }
    if (!addRecursive(root_, nullptr)) {
        std::string e = err_;
        stop();
        err_ = e;
        LOG_ERROR("감시 시작 실패 %s: %s", root.c_str(), e.c_str());
        return false;
    }
    // 감시 폴더 자신은 지워짐 · 옮겨짐도 받는다 (같은 wd에 받을 이벤트만 늘림. 하위 폴더는 상위의 삭제 · 이동으로 충분)
    rootWd_ = inotify_add_watch(fd_, root_.c_str(), kMask | IN_DELETE_SELF | IN_MOVE_SELF);
    // 상위 폴더에서는 이름 바꾸기만 받는다: 감시 폴더 이름이 바뀌면 새 이름을 알아내서 따라간다.
    // 상위 폴더 자신이 옮겨지면(MOVE_SELF) 감시 폴더 경로도 없어진 것 (감시 폴더에는 아무 이벤트도 안 온다)
    const std::string parent = fs::path(root_).parent_path().string();
    if (root_ != "/" && !parent.empty())
        parentWd_ = inotify_add_watch(fd_, parent.c_str(),
                                      IN_MOVED_FROM | IN_MOVED_TO | IN_MOVE_SELF | IN_ONLYDIR | IN_DONT_FOLLOW);
    LOG_INFO("감시 시작 %s (폴더 %zu개)", root_.c_str(), wdPath_.size());
    if (!err_.empty()) LOG_WARN("%s", err_.c_str());
    return true;
}

void Watcher::stop() {
    if (fd_ >= 0) {
        LOG_INFO("감시 중지 %s", root_.c_str());
        close(fd_);  // 닫으면 커널이 watch를 전부 정리한다
    }
    fd_ = -1;
    rootWd_ = parentWd_ = -1;
    rootMoveCookie_ = 0;
    expectSelfMove_ = false;
    rootChange_ = {};
    wdPath_.clear();
    files_.clear();
    replacing_.clear();
}

std::string Watcher::takeError() {
    std::string e;
    e.swap(err_);
    return e;
}

Watcher::RootChange Watcher::takeRootChange() {
    RootChange c = rootChange_;
    rootChange_ = {};
    return c;
}

long long Watcher::countEntries(const std::string& root, long long limit) {
    long long n = 0;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        if (++n > limit) return limit + 1;
    }
    return n;
}

long long Watcher::countDirs(const std::string& root, const std::function<bool(const std::string&)>& ignore,
                             long long limit, int timeoutMs) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    const size_t cut = root.size() + (root.size() > 1 && root.back() == '/' ? 0 : 1);
    long long dirs = 1, seen = 0;  // 맨 위 폴더도 하나
    std::error_code ec;
    for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        if ((++seen & 255) == 0 && std::chrono::steady_clock::now() > deadline) return -1;
        std::error_code sec;
        if (!it->is_directory(sec) || it->is_symlink(sec)) continue;
        std::string r = it->path().string().substr(std::min(cut, it->path().string().size()));
        if (ignore && ignore(r)) {
            it.disable_recursion_pending();
            continue;
        }
        if (++dirs > limit) return limit + 1;
    }
    return dirs;
}

long long Watcher::maxWatches() {
    std::ifstream in("/proc/sys/fs/inotify/max_user_watches");
    long long n = 0;
    return (in >> n) && n > 0 ? n : 8192;
}

bool Watcher::addDir(const std::string& relDir) {
    if (fd_ < 0 || relDir.empty()) return false;
    size_t before = wdPath_.size();
    bool ok = addRecursive(absOf(relDir), nullptr);
    LOG_INFO("감시 추가 %s (폴더 %zu개 더)", relDir.c_str(), wdPath_.size() - before);
    return ok;
}

std::string Watcher::rel(const std::string& abs) const {
    return abs.size() > root_.size() ? abs.substr(root_.size() + 1) : std::string();
}

std::string Watcher::absOf(const std::string& r) const { return r.empty() ? root_ : root_ + "/" + r; }

bool Watcher::addRecursive(const std::string& absDir, std::vector<FsEvent>* found) {
    int wd = inotify_add_watch(fd_, absDir.c_str(), kMask);
    if (wd < 0) {
        // 만들자마자 지워지거나 옮겨진 폴더(ENOENT)는 흔한 일이라 조용히 넘긴다
        if (errno == ENOENT && absDir != root_) return false;
        err_ = errno == ENOSPC
                   ? "감시 개수 한도를 넘었어요 (sysctl fs.inotify.max_user_watches 를 늘려 주세요)"
                   : "감시 실패 " + absDir + ": " + std::strerror(errno);
        return false;
    }
    wdPath_[wd] = absDir;
    // watch를 먼저 걸고 훑는다: 그 사이에 생긴 파일도 둘 중 하나로는 잡힌다
    std::error_code ec;
    for (fs::directory_iterator it(absDir, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        std::string abs = it->path().string();
        std::string r = rel(abs);
        if (ignore_ && ignore_(r)) continue;
        std::error_code sec;
        bool dir = it->symlink_status(sec).type() == fs::file_type::directory;
        if (found) found->push_back({EventKind::Created, r, "", dir});
        if (dir) addRecursive(abs, found);  // 하위 폴더 실패는 건너뛰고 계속
        else files_.insert(r);
    }
    return true;
}

void Watcher::renameDir(const std::string& fromAbs, const std::string& toAbs) {
    // 폴더가 트리 안에서 옮겨지면 watch는 그대로 살아 있으니 경로 이름만 바꿔 준다
    for (auto& [wd, path] : wdPath_)
        if (underDir(path, fromAbs)) path = toAbs + path.substr(fromAbs.size());
}

void Watcher::forgetDir(const std::string& abs) {
    for (auto it = wdPath_.begin(); it != wdPath_.end();) {
        if (underDir(it->second, abs)) {
            inotify_rm_watch(fd_, it->first);
            it = wdPath_.erase(it);
        } else {
            ++it;
        }
    }
}

void Watcher::renameKnown(const std::string& fromRel, const std::string& toRel) {
    std::vector<std::string> moved;
    for (auto it = files_.begin(); it != files_.end();) {
        if (underDir(*it, fromRel)) {
            moved.push_back(toRel + it->substr(fromRel.size()));
            it = files_.erase(it);
        } else {
            ++it;
        }
    }
    files_.insert(moved.begin(), moved.end());
}

void Watcher::forgetKnown(const std::string& r) {
    for (auto it = files_.begin(); it != files_.end();) {
        if (underDir(*it, r)) it = files_.erase(it);
        else ++it;
    }
}

bool Watcher::isFreshTemp(const std::string& rel, const std::vector<FsEvent>& batch) const {
    for (auto& e : batch)
        if (e.path == rel && e.kind == EventKind::Created) return true;
    return rel == lastCreatedEver_ && std::chrono::steady_clock::now() - lastCreatedAt_ < std::chrono::seconds(2);
}

std::vector<FsEvent> Watcher::readEvents() {
    std::vector<FsEvent> out;
    if (fd_ < 0) return out;
    // 백업 이름으로 옮겨진 뒤 2초 안에 다시 안 만들어졌으면 정말 사라진 것
    // shortcut: 다음 이벤트가 올 때 알린다. 그 사이 아무 일이 없으면 삭제 표시가 늦어질 수 있음
    auto now = std::chrono::steady_clock::now();
    for (auto it = replacing_.begin(); it != replacing_.end();) {
        if (now - it->second > std::chrono::seconds(2)) {
            out.push_back({EventKind::Deleted, it->first, "", false});
            files_.erase(it->first);
            it = replacing_.erase(it);
        } else {
            ++it;
        }
    }
    // MOVED_FROM은 짝(MOVED_TO)이 올 때까지 cookie로 붙잡아 둔다
    std::unordered_map<uint32_t, FsEvent> pendingFrom;
    // 무시 대상 이름(임시 파일 lu123.tmp 등)에서 옮겨 나간 cookie: 진짜 이름으로 들어오면 "저장"이다
    std::unordered_set<uint32_t> ignoredFrom;
    alignas(inotify_event) char buf[64 * 1024];
    // 감시 폴더 자신에게 생긴 일
    bool rootDeleted = false, rootMoved = false, parentMoved = false;
    std::string renamedTo;  // 같은 상위 폴더 안에서 바뀐 새 이름 (절대 경로)
    const std::string parentPath = fs::path(root_).parent_path().string();
    const std::string rootName = fs::path(root_).filename().string();

    for (;;) {
        ssize_t n = read(fd_, buf, sizeof buf);
        if (n <= 0) break;  // EAGAIN: 다 읽음
        for (char* p = buf; p < buf + n;) {
            auto* ev = reinterpret_cast<inotify_event*>(p);
            p += sizeof(inotify_event) + ev->len;

            if (ev->mask & IN_Q_OVERFLOW) {
                out.push_back({EventKind::Overflow, "", "", false});
                continue;
            }
            if (parentWd_ >= 0 && ev->wd == parentWd_) {  // 상위 폴더: 감시 폴더의 이름 바뀜만 본다
                if (ev->mask & IN_IGNORED) parentWd_ = -1;
                else if (ev->mask & IN_MOVE_SELF) parentMoved = true;
                else if (ev->len > 0 && (ev->mask & IN_MOVED_FROM) && rootName == ev->name)
                    rootMoveCookie_ = ev->cookie;
                else if (ev->len > 0 && (ev->mask & IN_MOVED_TO) && rootMoveCookie_ && ev->cookie == rootMoveCookie_) {
                    renamedTo = (parentPath == "/" ? "" : parentPath) + "/" + ev->name;
                    rootMoveCookie_ = 0;
                }
                continue;
            }
            if (ev->wd == rootWd_ && (ev->mask & (IN_DELETE_SELF | IN_MOVE_SELF))) {
                if (ev->mask & IN_DELETE_SELF) rootDeleted = true;
                else if (expectSelfMove_) expectSelfMove_ = false;  // 이미 따라간 이름 바뀜
                else rootMoved = true;
                continue;
            }
            if (ev->mask & IN_IGNORED) {  // 폴더가 지워져 커널이 watch를 뗐다
                if (ev->wd == rootWd_) rootDeleted = true;
                wdPath_.erase(ev->wd);
                continue;
            }
            auto dirIt = wdPath_.find(ev->wd);
            if (dirIt == wdPath_.end() || ev->len == 0) continue;
            std::string abs = dirIt->second + "/" + ev->name;
            std::string r = rel(abs);
            bool isDir = ev->mask & IN_ISDIR;
            if (ignore_ && ignore_(r)) {
                // vim 등의 저장: 원본을 무시 대상 이름(test.c~)으로 옮겨 두고 새로 쓴다 → 삭제가 아니라 곧 다시 만들어질 파일
                if (ev->mask & IN_MOVED_TO) {
                    auto from = pendingFrom.find(ev->cookie);
                    if (from != pendingFrom.end() && !from->second.isDir) {
                        replacing_[from->second.fromPath] = std::chrono::steady_clock::now();
                        pendingFrom.erase(from);
                    }
                } else if ((ev->mask & IN_MOVED_FROM) && !isDir) {
                    ignoredFrom.insert(ev->cookie);
                }
                continue;
            }

            if (ev->mask & IN_MOVED_FROM) {
                pendingFrom[ev->cookie] = {EventKind::Moved, "", r, isDir};
            } else if (ev->mask & IN_MOVED_TO) {
                auto from = pendingFrom.find(ev->cookie);
                if (from != pendingFrom.end()) {
                    FsEvent e = from->second;
                    pendingFrom.erase(from);
                    e.path = r;
                    // 임시 파일에 쓰고 "이미 있던" 진짜 이름으로 바꿔치기(sed -i, 여러 편집기의 저장)는 "수정" 한 번으로 보인다.
                    // 새 이름으로 바꾼 것(방금 만든 파일이라도)은 그냥 이동이다
                    if (!isDir && files_.count(r) && isFreshTemp(e.fromPath, out)) {
                        out.erase(std::remove_if(out.begin(), out.end(),
                                                 [&](const FsEvent& x) { return x.path == e.fromPath; }),
                                  out.end());
                        files_.erase(e.fromPath);
                        out.push_back({EventKind::Modified, r, "", false});
                        continue;
                    }
                    if (isDir) {
                        renameDir(absOf(e.fromPath), abs);
                        renameKnown(e.fromPath, r);
                        // 원래 폴더에 watch를 걸기 전에 옮겨졌으면 새 이름으로 건다
                        bool watched = std::any_of(wdPath_.begin(), wdPath_.end(),
                                                   [&](auto& kv) { return kv.second == abs; });
                        if (!watched) addRecursive(abs, nullptr);
                    } else {
                        files_.erase(e.fromPath);
                        files_.insert(r);
                    }
                    out.push_back(e);
                } else if (!isDir && ignoredFrom.erase(ev->cookie)) {
                    // 오피스 · 편집기 저장: 임시 파일(무시 대상)에 다 쓴 뒤 진짜 이름으로 바꿔치기
                    // 이미 있던 파일이면 "수정", 처음 저장한 파일이면 "생성 + 수정"
                    // (원본을 먼저 백업 이름으로 옮겨 뒀다면 그 "곧 다시 만들어질 파일"이 바로 이것)
                    if (!files_.count(r) && !replacing_.count(r)) out.push_back({EventKind::Created, r, "", false});
                    replacing_.erase(r);
                    files_.insert(r);
                    out.push_back({EventKind::Modified, r, "", false});
                } else {  // 바깥에서 들어온 것 = 새로 생김
                    out.push_back({EventKind::Created, r, "", isDir});
                    if (isDir) addRecursive(abs, &out);
                    else files_.insert(r);
                }
            } else if (ev->mask & IN_CREATE) {
                if (!isDir && replacing_.count(r)) continue;  // 저장 중 다시 만들어진 원본: 닫힐 때 "수정"으로 알린다
                out.push_back({EventKind::Created, r, "", isDir});
                lastCreated_ = lastCreatedEver_ = r;
                lastCreatedAt_ = std::chrono::steady_clock::now();
                if (isDir) addRecursive(abs, &out);
                else files_.insert(r);
            } else if (ev->mask & IN_DELETE) {
                forgetKnown(r);
                out.push_back({EventKind::Deleted, r, "", isDir});
            } else if (ev->mask & IN_CLOSE_WRITE) {
                if (replacing_.erase(r)) {  // 백업 후 새로 쓴 원본 = 수정
                    if (out.empty() || out.back().path != r || out.back().kind != EventKind::Modified)
                        out.push_back({EventKind::Modified, r, "", false});
                    continue;
                }
                // 방금 만든 빈 파일을 닫은 것(touch 등)은 "생성"만. 내용을 써서 닫았으면 "수정"도 알린다
                bool justCreated = r == lastCreated_ &&
                                   std::chrono::steady_clock::now() - lastCreatedAt_ < std::chrono::seconds(1);
                if (r == lastCreated_) lastCreated_.clear();
                std::error_code ec;
                if (justCreated && fs::file_size(abs, ec) == 0 && !ec) continue;
                // 같은 묶음에서 방금 수정으로 알린 파일이면 또 알리지 않는다
                if (!out.empty() && out.back().path == r && out.back().kind == EventKind::Modified) continue;
                out.push_back({EventKind::Modified, r, "", isDir});
            }
        }
    }

    // shortcut: 짝이 같은 read 묶음에 안 오면 (트리 밖으로 나간 것으로 보고) 삭제 처리. 드물게 이동이 삭제+생성으로 보일 수 있음
    for (auto& [cookie, e] : pendingFrom) {
        if (e.isDir) forgetDir(absOf(e.fromPath));
        forgetKnown(e.fromPath);
        out.push_back({EventKind::Deleted, e.fromPath, "", e.isDir});
    }

    if (!renamedTo.empty() && !rootDeleted && !parentMoved) {
        // 같은 상위 폴더 안에서 이름만 바뀜: watch는 그대로 살아 있으니 경로만 새 이름으로 (상대 경로는 그대로)
        LOG_INFO("감시 폴더 이름 바뀜 %s -> %s", root_.c_str(), renamedTo.c_str());
        renameDir(root_, renamedTo);
        root_ = renamedTo;
        rootChange_ = {RootChange::Renamed, renamedTo};
        expectSelfMove_ = !rootMoved;  // MOVE_SELF가 다음 묶음에 오면 무시
    } else if (rootDeleted || rootMoved || parentMoved) {
        // shortcut: 상위의 상위(조부모 이상)가 옮겨지는 것까지는 보지 않는다
        LOG_WARN("감시 폴더가 %s %s",
                 rootDeleted ? "지워짐" : parentMoved ? "상위 폴더째 옮겨짐" : "다른 곳으로 옮겨짐", root_.c_str());
        rootChange_ = {RootChange::Gone, ""};
    }
    static const char* const kName[] = {"생성", "수정", "삭제", "이동", "넘침"};
    for (auto& e : out) {
        if (e.kind == EventKind::Overflow) LOG_WARN("inotify 큐가 넘쳐 이벤트를 놓쳤어요");
        else LOG_DEBUG("%s %s%s%s%s", kName[int(e.kind)], e.fromPath.c_str(), e.fromPath.empty() ? "" : " -> ",
                       e.path.c_str(), e.isDir ? "/" : "");
    }
    return out;
}
