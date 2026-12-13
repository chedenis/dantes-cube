#pragma once
// DC_ASSERT: debug-only check, compiled out in release.
// DC_VERIFY: always evaluated, always checked (use for things that must never fail).
// DC_UNREACHABLE: marks code paths that cannot happen.

namespace dc {

using AssertHandler = void (*)(const char* expr, const char* msg, const char* file, int line);

// Replace the default handler (logs and aborts). Tests install one that throws.
void setAssertHandler(AssertHandler handler);

[[noreturn]] void assertFailed(const char* expr, const char* msg, const char* file, int line);

} // namespace dc

#define DC_VERIFY_MSG(expr, msg)                                                                           \
    do {                                                                                                   \
        if (!(expr)) [[unlikely]]                                                                          \
            ::dc::assertFailed(#expr, msg, __FILE__, __LINE__);                                            \
    } while (false)
#define DC_VERIFY(expr) DC_VERIFY_MSG(expr, nullptr)

#if defined(DC_DEBUG)
#define DC_ASSERT_MSG(expr, msg) DC_VERIFY_MSG(expr, msg)
#else
#define DC_ASSERT_MSG(expr, msg)                                                                           \
    do {                                                                                                   \
        (void)sizeof(expr);                                                                                \
    } while (false)
#endif
#define DC_ASSERT(expr) DC_ASSERT_MSG(expr, nullptr)

#define DC_UNREACHABLE() ::dc::assertFailed("unreachable", nullptr, __FILE__, __LINE__)
