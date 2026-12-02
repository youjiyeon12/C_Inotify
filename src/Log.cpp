#include "Log.h"

#include <cstdarg>
#include <cstring>
#include <ctime>
#include <sys/time.h>

Log& Log::instance() {
    static Log log;
    return log;
}

Log::~Log() { close(); }

bool Log::open(const std::string& path) {
    std::lock_guard<std::mutex> lock(mu_);
    if (fp_) std::fclose(fp_);
    fp_ = std::fopen(path.c_str(), "a");
    path_ = fp_ ? path : std::string();
    return fp_ != nullptr;
}

void Log::close() {
    std::lock_guard<std::mutex> lock(mu_);
    if (fp_) std::fclose(fp_);
    fp_ = nullptr;
}

void Log::write(LogLevel level, const char* file, int line, const char* fmt, ...) {
    static const char* const kName[] = {"DEBUG", "INFO", "WARN", "ERROR"};
    char msg[2048];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);

    timeval tv;
    gettimeofday(&tv, nullptr);
    tm t;
    localtime_r(&tv.tv_sec, &t);
    char when[32];
    std::strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", &t);
    const char* base = std::strrchr(file, '/');

    std::lock_guard<std::mutex> lock(mu_);
    if (!fp_) return;
    std::fprintf(fp_, "%s.%03ld [%-5s] %s:%d  %s\n", when, long(tv.tv_usec / 1000), kName[int(level)],
                 base ? base + 1 : file, line, msg);
    std::fflush(fp_);  // 갑자기 꺼져도 남도록
}
