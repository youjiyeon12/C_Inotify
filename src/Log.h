#pragma once
// 로그 파일: 실행 중 일어난 일(감시 시작 · 오류 · 이벤트)을 파일에 남긴다. 여러 스레드에서 불러도 안전하다. Qt와 무관.
//   LOG_INFO("감시 시작: %s", path.c_str());
// DEBUG는 setDebug(true)일 때만 남긴다 (실행할 때 TRACKER_DEBUG=1 이면 켜짐)
#include <cstdio>
#include <mutex>
#include <string>

enum class LogLevel { Debug = 0, Info, Warn, Error };

class Log {
public:
    static Log& instance();
    bool open(const std::string& path);  // 이어 쓰기. 실패하면 false (그래도 프로그램은 계속 돈다)
    void close();
    void setDebug(bool on) { debug_ = on; }
    bool debug() const { return debug_; }
    std::string path() const { return path_; }
    void write(LogLevel level, const char* file, int line, const char* fmt, ...)
        __attribute__((format(printf, 5, 6)));

private:
    Log() = default;
    ~Log();
    std::mutex mu_;
    FILE* fp_ = nullptr;
    std::string path_;
    bool debug_ = false;
};

#define LOG_DEBUG(...)                                                                  \
    do {                                                                                \
        if (Log::instance().debug()) Log::instance().write(LogLevel::Debug, __FILE__, __LINE__, __VA_ARGS__); \
    } while (0)
#define LOG_INFO(...) Log::instance().write(LogLevel::Info, __FILE__, __LINE__, __VA_ARGS__)
#define LOG_WARN(...) Log::instance().write(LogLevel::Warn, __FILE__, __LINE__, __VA_ARGS__)
#define LOG_ERROR(...) Log::instance().write(LogLevel::Error, __FILE__, __LINE__, __VA_ARGS__)
