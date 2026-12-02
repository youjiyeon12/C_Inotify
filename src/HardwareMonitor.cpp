#include "HardwareMonitor.h"

#include <unistd.h>

#include <chrono>
#include <cmath>
#include <fstream>
#include <sstream>

#include "Log.h"

namespace {
std::string readAll(const char* path) {
    std::ifstream in(path);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}
}  // namespace

std::optional<CpuTimes> HardwareMonitor::parseCpu(const std::string& procStat) {
    // "cpu  user nice system idle iowait irq softirq steal guest guest_nice"
    std::istringstream in(procStat);
    std::string label;
    if (!(in >> label) || label != "cpu") return std::nullopt;
    uint64_t v[10] = {};
    int n = 0;
    while (n < 10 && in >> v[n]) ++n;
    if (n < 4) return std::nullopt;
    CpuTimes t;
    t.idle = v[3] + (n > 4 ? v[4] : 0);
    // guest · guest_nice는 user · nice에 이미 들어 있으니 앞의 8개만 더한다
    for (int i = 0; i < std::min(n, 8); ++i) t.total += v[i];
    return t;
}

double HardwareMonitor::cpuUsage(const CpuTimes& prev, const CpuTimes& cur) {
    if (cur.total <= prev.total) return 0;
    double total = double(cur.total - prev.total);
    double idle = cur.idle >= prev.idle ? double(cur.idle - prev.idle) : 0;
    double busy = (total - idle) * 100.0 / total;
    return busy < 0 ? 0 : busy > 100 ? 100 : busy;
}

std::optional<MemInfo> HardwareMonitor::parseMem(const std::string& procMeminfo) {
    std::istringstream in(procMeminfo);
    MemInfo m;
    uint64_t freeKb = 0, buffersKb = 0, cachedKb = 0;
    bool haveTotal = false, haveAvail = false;
    std::string key;
    uint64_t kb;
    std::string unit;
    for (std::string line; std::getline(in, line);) {
        std::istringstream ls(line);
        if (!(ls >> key >> kb)) continue;
        if (key == "MemTotal:") m.totalMb = kb / 1024, haveTotal = true;
        else if (key == "MemAvailable:") m.availableMb = kb / 1024, haveAvail = true;
        else if (key == "MemFree:") freeKb = kb;
        else if (key == "Buffers:") buffersKb = kb;
        else if (key == "Cached:") cachedKb = kb;
    }
    if (!haveTotal) return std::nullopt;
    if (!haveAvail) m.availableMb = (freeKb + buffersKb + cachedKb) / 1024;  // 오래된 커널
    return m;
}

bool HardwareMonitor::start(int intervalMs) {
    if (running()) return true;
    {
        std::lock_guard<std::mutex> lock(mu_);
        stopRequested_ = false;
        snap_ = {};
        snap_.cores = int(sysconf(_SC_NPROCESSORS_ONLN));
    }
    try {
        thread_ = std::thread(&HardwareMonitor::loop, this, intervalMs);
    } catch (const std::exception& e) {
        LOG_ERROR("하드웨어 측정 스레드를 만들 수 없어요: %s", e.what());
        return false;
    }
    LOG_INFO("하드웨어 측정 시작 (%dms 간격)", intervalMs);
    return true;
}

void HardwareMonitor::stop() {
    if (!thread_.joinable()) return;
    {
        std::lock_guard<std::mutex> lock(mu_);
        stopRequested_ = true;
    }
    cv_.notify_all();  // 기다리던 스레드를 바로 깨운다
    thread_.join();
    LOG_INFO("하드웨어 측정 중지");
}

HardwareSnapshot HardwareMonitor::snapshot() const {
    std::lock_guard<std::mutex> lock(mu_);
    return snap_;
}

void HardwareMonitor::sample(std::optional<CpuTimes>& prev) {
    // 파일은 락 밖에서 읽는다 (화면 스레드가 snapshot()에서 기다리지 않게)
    auto cpu = parseCpu(readAll("/proc/stat"));
    auto mem = parseMem(readAll("/proc/meminfo"));
    if (!cpu || !mem) {
        LOG_WARN("/proc 에서 CPU · 메모리 정보를 읽지 못했어요");
        return;
    }
    std::optional<double> usage;
    if (prev) usage = cpuUsage(*prev, *cpu);
    prev = cpu;

    std::lock_guard<std::mutex> lock(mu_);
    snap_.mem = *mem;
    snap_.memHistory.push_back(mem->percent());
    if (usage) {  // CPU는 두 번 재야 사용률이 나온다
        snap_.cpuPercent = *usage;
        snap_.cpuHistory.push_back(int(std::lround(*usage)));
        snap_.valid = true;
    }
    while (snap_.cpuHistory.size() > kHistory) snap_.cpuHistory.pop_front();
    while (snap_.memHistory.size() > kHistory) snap_.memHistory.pop_front();
}

void HardwareMonitor::loop(int intervalMs) {
    std::optional<CpuTimes> prev;
    sample(prev);
    // 첫 사용률은 짧게(200ms) 재서 화면이 1초 동안 비어 있지 않게
    int wait = std::min(intervalMs, 200);
    for (;;) {
        std::unique_lock<std::mutex> lock(mu_);
        if (cv_.wait_for(lock, std::chrono::milliseconds(wait), [this] { return stopRequested_; })) break;
        lock.unlock();
        sample(prev);
        wait = intervalMs;
    }
}
