// Online co-op: the limits on what another player's messages may make this game keep or do, without the game, so they
// are tested (runtime/tools/coop_guard_test.cpp) and fuzzed (coop_fuzz_test.cpp). Security review 2026-11-30.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <utility>

#include "../stage_names.h"

namespace mods::coop::guard {

// A player's snapshots (poses, the host's ship and monsters) by the time they were taken on its game. One more than
// kRestart away from the newest (either way: its clock started again, or a crafted one) starts the queue again; one not
// after the newest is dropped; kept are the last second's, at least two, at most kKeep (a pose comes every 33 ms)
constexpr uint32_t kRestart = 5000;
constexpr size_t kKeep = 32;
// true: a snapshot at ms is to be kept (q cleared first if it is a restart)
template <class Q> bool snapshot_in_order(Q& q, uint32_t ms) {
    if (const int32_t d = q.empty() ? 0 : (int32_t)(ms - q.back().first); d > (int32_t)kRestart || d < -(int32_t)kRestart) q.clear();
    return q.empty() || (int32_t)(ms - q.back().first) > 0;
}
// after one at ms was added: the older ones dropped
template <class Q> void snapshot_trim(Q& q, uint32_t ms) {
    while (q.size() > 2 && (int32_t)(ms - q.front().first) > 1000) q.pop_front();
    while (q.size() > kKeep) q.pop_front();
}

// Messages another player's game sends this one to keep until a step takes them (coop_sync's world, particles and
// sounds; extras' held until settled), at most so many from each player: the rest dropped. (The world is kept while the
// game is at the title or loading, where nothing takes it.)
constexpr size_t kWorldPerPlayer = 128, kHeldMost = 512, kFxPerPlayer = 8, kFxRecords = 32;
// a particle or sound message's records (rec bytes each) taken: at most kFxRecords, as the sender sends at most
inline size_t records_kept(size_t n, size_t rec) { return rec ? (n / rec < kFxRecords ? n / rec : kFxRecords) * rec : 0; }
// a sound's floats (pitch, volume...: f, its place from the player's: off) fit to pass to the game's sound call
inline bool sound_ok(const float f[4], const float off[3]) {
    for (int k = 0; k < 4; k++) if (!(f[k] == f[k]) || f[k] > 1e30f || f[k] < -1e30f) return false;  // (finite)
    for (int k = 0; k < 3; k++) if (!(off[k] > -10000.f && off[k] < 10000.f)) return false;
    return true;
}

// A token bucket: at most `rate` a second on average, `burst` at once (the actor-making messages: a player's cannon
// shots, boat shots and bombs gone off, each a real actor in every game)
struct Bucket {
    float tokens = -1;  // (-1: full at the first take)
    uint32_t at = 0;
    bool take(uint32_t now, float rate, float burst) {
        if (tokens < 0) tokens = burst;
        else tokens = std::min(burst, tokens + (float)(uint32_t)(now - at) * rate / 1000.f);
        at = now;
        if (tokens < 1) return false;
        tokens -= 1;
        return true;
    }
};

// A place another game names for this one to go to (a pose's for "Go to", the host's world at a join, a door ask):
// a stage the game has (savestate's stage name table), a room its 64-entry room arrays hold, and a position in the world
inline bool stage_known(const char* st, size_t n = 8) {
    const size_t len = strnlen(st, n);
    if (!len || len > 7) return false;
    for (const auto& e : kStageNames)
        if (strlen(e.first) == len && !memcmp(e.first, st, len)) return true;
    return false;
}
inline bool room_ok(int room) { return room >= 0 && room < 64; }
inline bool place_ok(const float p[3]) {
    for (int i = 0; i < 3; i++) if (!(std::fabs(p[i]) <= 1e6f)) return false;  // (NaN too)
    return true;
}

}  // namespace mods::coop::guard
