#pragma once
// Profiler zones. No-ops unless built with DC_WITH_TRACY (WS6 wires up Tracy).
// Use liberally on hot paths; zones cost nothing when the profiler is off.
//
//     void meshChunk(...) { DC_PROFILE_ZONE(); ... }
//     DC_PROFILE_ZONE_NAMED("upload");
//     DC_PROFILE_FRAME();   // once per frame, in the main loop

#if defined(DC_WITH_TRACY)
#include <tracy/Tracy.hpp>
#define DC_PROFILE_ZONE() ZoneScoped
#define DC_PROFILE_ZONE_NAMED(name) ZoneScopedN(name)
#define DC_PROFILE_FRAME() FrameMark
#define DC_PROFILE_THREAD_NAME(name) tracy::SetThreadName(name)
#define DC_PROFILE_PLOT(name, value) TracyPlot(name, value)
#else
#define DC_PROFILE_ZONE() ((void)0)
#define DC_PROFILE_ZONE_NAMED(name) ((void)0)
#define DC_PROFILE_FRAME() ((void)0)
#define DC_PROFILE_THREAD_NAME(name) ((void)0)
#define DC_PROFILE_PLOT(name, value) ((void)0)
#endif
