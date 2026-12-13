#include "dc/core/assert.hpp"

#include <atomic>
#include <cstdlib>
#include <format>

#include "dc/core/log.hpp"

namespace dc {
namespace {

void defaultHandler(const char* expr, const char* msg, const char* file, int line) {
    log::write(LogLevel::Error, std::format("assertion failed: {}{}{} ({}:{})", expr, msg ? " - " : "",
                                            msg ? msg : "", file, line));
}

std::atomic<AssertHandler> g_handler{&defaultHandler};

} // namespace

void setAssertHandler(AssertHandler handler) { g_handler.store(handler ? handler : &defaultHandler); }

void assertFailed(const char* expr, const char* msg, const char* file, int line) {
    g_handler.load()(expr, msg, file, line);
    std::abort();
}

} // namespace dc
