#pragma once
// Logging facade. Call sites use std::format syntax:
//     DC_LOG_INFO("loaded {} chunks in {:.2f} ms", count, ms);
// The backend is private to core (stderr today; WS6 may move it to spdlog
// without touching any call site).

#include <format>
#include <string>
#include <string_view>

namespace dc {

enum class LogLevel : int { Trace = 0, Debug, Info, Warn, Error, Off };

using LogSink = void (*)(LogLevel level, std::string_view message);

namespace log {

void setLevel(LogLevel level);
LogLevel level();

// Replaces the output sink (nullptr restores the default stderr sink).
// Thread-safe; the sink is called under a lock.
void setSink(LogSink sink);

void write(LogLevel level, std::string_view message);

template <class... Args> void print(LogLevel lvl, std::format_string<Args...> fmt, Args&&... args) {
    if (lvl < level())
        return;
    write(lvl, std::format(fmt, std::forward<Args>(args)...));
}

} // namespace log
} // namespace dc

#define DC_LOG_TRACE(...) ::dc::log::print(::dc::LogLevel::Trace, __VA_ARGS__)
#define DC_LOG_DEBUG(...) ::dc::log::print(::dc::LogLevel::Debug, __VA_ARGS__)
#define DC_LOG_INFO(...) ::dc::log::print(::dc::LogLevel::Info, __VA_ARGS__)
#define DC_LOG_WARN(...) ::dc::log::print(::dc::LogLevel::Warn, __VA_ARGS__)
#define DC_LOG_ERROR(...) ::dc::log::print(::dc::LogLevel::Error, __VA_ARGS__)
