#pragma once
// 하드웨어 모니터: 따로 돌아가는 스레드가 1초마다 CPU · 메모리 사용률을 재서 기록해 둔다.
// 화면은 snapshot()으로 가져가기만 한다 (뮤텍스로 보호). /proc 파일을 읽으므로 리눅스 전용. Qt와 무관.
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

struct CpuTimes {  // /proc/stat 첫 줄 (부팅 뒤 누적, 단위 jiffies)
    uint64_t idle = 0;   // idle + iowait
    uint64_t total = 0;  // 전부 더한 것
};

struct MemInfo {  // /proc/meminfo (MB)
    uint64_t totalMb = 0;
    uint64_t availableMb = 0;
    uint64_t usedMb() const { return totalMb > availableMb ? totalMb - availableMb : 0; }
    int percent() const { return totalMb ? int((usedMb() * 100 + totalMb / 2) / totalMb) : 0; }
};

struct HardwareSnapshot {
    bool valid = false;    // 아직 한 번도 못 쟀으면 false
    double cpuPercent = 0;
    MemInfo mem;
    int cores = 0;
    std::deque<int> cpuHistory;  // 오래된 것 → 최근 (0~100), 최대 kHistory개
    std::deque<int> memHistory;
};

class HardwareMonitor {
public:
    static constexpr size_t kHistory = 60;  // 1분

    HardwareMonitor() = default;
    ~HardwareMonitor() { stop(); }
    HardwareMonitor(const HardwareMonitor&) = delete;
    HardwareMonitor& operator=(const HardwareMonitor&) = delete;

    bool start(int intervalMs = 1000);  // 측정 스레드 시작
    void stop();                        // 스레드에 그만하라고 알리고 끝날 때까지 기다린다
    bool running() const { return thread_.joinable(); }
    HardwareSnapshot snapshot() const;

    // 파싱만 하는 함수 (테스트용으로 밖에 둔다)
    static std::optional<CpuTimes> parseCpu(const std::string& procStat);
    static double cpuUsage(const CpuTimes& prev, const CpuTimes& cur);  // 두 측정 사이 사용률 (%)
    static std::optional<MemInfo> parseMem(const std::string& procMeminfo);

private:
    void loop(int intervalMs);
    void sample(std::optional<CpuTimes>& prev);

    mutable std::mutex mu_;
    std::condition_variable cv_;
    bool stopRequested_ = false;
    HardwareSnapshot snap_;
    std::thread thread_;
};
