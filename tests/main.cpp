#include <gtest/gtest.h>

#include <stdexcept>
#include <string>

#include "dc/core/assert.hpp"
#include "dc/core/log.hpp"

namespace {
[[noreturn]] void throwingAssert(const char* expr, const char* msg, const char* file, int line) {
    throw std::runtime_error(std::string("assert: ") + expr + (msg ? std::string(" ") + msg : "") + " at " + file +
                             ":" + std::to_string(line));
}
} // namespace

int main(int argc, char** argv) {
    ::testing::InitGoogleTest(&argc, argv);
    dc::setAssertHandler(&throwingAssert);
    dc::log::setLevel(dc::LogLevel::Warn);
    return RUN_ALL_TESTS();
}
