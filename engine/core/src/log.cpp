#include "dc/core/log.hpp"

#include <atomic>
#include <cstdio>
#include <mutex>

#include "dc/core/time.hpp"

namespace dc::log {
namespace {

std::atomic<LogLevel> g_level{LogLevel::Info};
std::atomic<LogSink> g_sink{nullptr};
std::mutex g_mutex;

const char* levelName(LogLevel l) {
    switch (l) {
    case LogLevel::Trace: return "trace";
    case LogLevel::Debug: return "debug";
    case LogLevel::Info: return "info";
    case LogLevel::Warn: return "warn";
    case LogLevel::Error: return "error";
    case LogLevel::Off: return "off";
    }
    return "?";
}

void stderrSink(LogLevel l, std::string_view message) {
    std::fprintf(stderr, "[%10.3f] [%-5s] %.*s\n", nowSeconds(), levelName(l), static_cast<int>(message.size()),
                 message.data());
    if (l >= LogLevel::Warn)
        std::fflush(stderr);
}

} // namespace

void setLevel(LogLevel l) { g_level.store(l); }
LogLevel level() { return g_level.load(std::memory_order_relaxed); }
void setSink(LogSink sink) { g_sink.store(sink); }

void write(LogLevel l, std::string_view message) {
    if (l < level() || l == LogLevel::Off)
        return;
    std::lock_guard lock(g_mutex);
    LogSink sink = g_sink.load();
    (sink ? sink : &stderrSink)(l, message);
}

} // namespace dc::log
