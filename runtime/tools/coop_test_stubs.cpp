// What coop_net.cpp and coop_pose_wire.cpp need from the rest of the runtime, for the co-op tests: the log (silent unless
// WWHD_TEST_TRACE is set) and the build's commit (a clean one, so build_hash() is the commit's).
#include <cstdarg>
#include <cstdio>
#include <cstdlib>

#include "build_info.h"
#include "mods/mods.h"

namespace mods {
void trace(const char* fmt, ...) {
    static const bool on = getenv("WWHD_TEST_TRACE") != nullptr;
    if (!on) return;
    va_list a;
    va_start(a, fmt);
    vfprintf(stderr, fmt, a);
    va_end(a);
    fputc('\n', stderr);
}
}  // namespace mods

namespace build {
const char* version() { return "test"; }
const char* commit() { return "0123abc"; }
}  // namespace build
