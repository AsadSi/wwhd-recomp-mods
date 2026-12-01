// Online co-op's limits on what another player's messages may make this game keep or do (runtime/src/mods/coop_guard.h),
// security review 2026-11-30.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>
#include <utility>

#include "mods/coop_guard.h"
#include "mods/coop_join_check.h"

#define CHECK(x)                                                                    \
    do {                                                                            \
        if (!(x)) {                                                                 \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #x); \
            std::exit(1);                                                           \
        }                                                                           \
    } while (0)

using namespace mods::coop;

namespace {

using Snaps = std::deque<std::pair<uint32_t, std::string>>;
void snap(Snaps& q, uint32_t ms) {
    if (!guard::snapshot_in_order(q, ms)) return;
    q.emplace_back(ms, std::string(8000, 's'));
    guard::snapshot_trim(q, ms);
}

// SYNC-1: crafted times (0, 1, then 0x80000000 on, which the prune never saw as older) or one a millisecond do not grow
// a player's snapshots; a real stream keeps its last second
void snapshots() {
    Snaps q;
    snap(q, 0), snap(q, 1);
    for (uint32_t k = 0; k < 100000; k++) {
        snap(q, 0x80000000u + k);
        CHECK(q.size() <= guard::kKeep);
    }
    Snaps m;
    for (uint32_t t = 1000; t < 101000; t++) snap(m, t);  // one a millisecond
    CHECK(m.size() == guard::kKeep && m.back().first == 100999);
    Snaps p;
    for (uint32_t t = 0xFFFFF000u, k = 0; k < 300; k++, t += 33) snap(p, t);  // 30 a second, across the clock's wrap
    CHECK(p.size() >= 2 && p.size() <= 32 && p.back().first == 0xFFFFF000u + 299 * 33);
    const size_t had = p.size();
    snap(p, p.back().first - 10);  // late: dropped
    CHECK(p.size() == had);
    snap(p, p.back().first - 100000);  // its game started again: a fresh queue
    CHECK(p.size() == 1);
}

// FX-1: a particle or sound message keeps at most 32 records (the sender's own cap; 8000 bytes held 571 particles); a
// sound's floats must be finite and its place near the player's
void effects() {
    CHECK(guard::records_kept(8000, 14) == 32 * 14);
    CHECK(guard::records_kept(5 * 44 + 3, 44) == 5 * 44);
    CHECK(guard::records_kept(10, 0) == 0);
    const float f[4] = {1, 1, 0.5f, 0}, off[3] = {0, 100, 0};
    CHECK(guard::sound_ok(f, off));
    const float nan = std::nanf(""), inf = INFINITY;
    for (int k = 0; k < 4; k++)
        for (float bad : {nan, inf, -inf}) {
            float g[4] = {1, 1, 0.5f, 0};
            g[k] = bad;
            CHECK(!guard::sound_ok(g, off));
        }
    for (int k = 0; k < 3; k++)
        for (float bad : {nan, inf, 20000.f, -1e30f}) {
            float o[3] = {0, 100, 0};
            o[k] = bad;
            CHECK(!guard::sound_ok(f, o));
        }
}

// F8, JOIN-1, F11: a stage, room and position another game names for this one to go to
void places() {
    CHECK(guard::stage_known("sea\0\0\0\0\0") && guard::stage_known("M_NewD2\0") && guard::stage_known("LinkRM"));
    CHECK(!guard::stage_known("ZZZZZZ\0\0") && !guard::stage_known("\0\0\0\0\0\0\0\0") && !guard::stage_known("seaXXXXX"));
    CHECK(!guard::stage_known("se") && !guard::stage_known("M_NewD2", 3));
    CHECK(guard::room_ok(0) && guard::room_ok(63) && !guard::room_ok(64) && !guard::room_ok(-1) && !guard::room_ok(127));
    const float ok[3] = {-350000, 1000, 350000}, far[3] = {0, 3e38f, 0}, nan[3] = {0, 0, std::nanf("")};
    CHECK(guard::place_ok(ok) && !guard::place_ok(far) && !guard::place_ok(nan));
}

// JOIN-1: the host's world at a join, as the guest reads it: refused for a place or counts the game can't have
pstate::State world() {
    pstate::State s;
    s.title_id = "0005000010143500", s.game_hash = "00000000", s.runtime = "test", s.created = "2026-11-30 12:00:00";
    s.stage = "sea", s.room = 44, s.layer = -1, s.pos[0] = -199830.25f, s.pos[2] = 315420;
    s.has_ship = true, s.ship_pos[0] = -199800;
    s.savedata.assign(pstate::kSaveDataSize, 0);
    s.savedata[0x001] = 12, s.savedata[0x012] = 1, s.savedata[0x013] = 16, s.savedata[0x06E] = 30;
    for (int i = 0; i < 21; i++) s.savedata[0x03C + i] = 0xFF;
    s.savedata[0x03C] = 0x20, s.savedata[0x00E] = 0x38, s.savedata[0x00F] = 0x3B, s.savedata[0x010] = 0xFF;
    pstate::seal_savedata(s.savedata);
    s.hd_player.assign(pstate::kHdPlayerSize, 0), s.hd_status.assign(pstate::kHdStatusSize, 0);
    s.hd_event.assign(pstate::kHdEventSize, 0), s.hd_map.assign(pstate::kHdMapSize, 0);
    return s;
}
bool joins(pstate::State s, std::string* why_out = nullptr) {  // through the file text, as the host sends it
    std::string why;
    const std::string text = pstate::write(s, why);
    CHECK(!text.empty());
    pstate::State r;
    CHECK(pstate::read(text, r, why));
    const bool ok = guard::join_ok(r, why);
    if (why_out) *why_out = why;
    return ok;
}
void join_state() {
    CHECK(joins(world()));
    pstate::State s = world();
    s.stage = "ZZZZZZ";
    CHECK(!joins(s));
    for (int room : {-1, 64, 127, -128}) {
        s = world(), s.room = room;
        CHECK(!joins(s));
    }
    for (int layer : {-2, 16, 127}) {
        s = world(), s.layer = layer;
        CHECK(!joins(s));
    }
    s = world(), s.pos[1] = 3e38f;
    CHECK(!joins(s));
    s = world(), s.ship_pos[2] = -3e38f;
    CHECK(!joins(s));
    const std::pair<size_t, uint8_t> bad[] = {{0x012, 0xFF}, {0x000, 0xFF}, {0x013, 20}, {0x06F, 200}, {0x380 + 5 * 0x24 + 0x20, 99}};
    for (const auto& [o, v] : bad) {
        s = world(), s.savedata[o] = v;
        pstate::seal_savedata(s.savedata);
        CHECK(!joins(s));
    }
    // an item number a slot can't hold: emptied, the join taken, the save data still sealed
    s = world(), s.savedata[0x03C + 3] = 0x77;
    pstate::seal_savedata(s.savedata);
    std::string why, text = pstate::write(s, why);
    pstate::State r;
    CHECK(pstate::read(text, r, why) && guard::join_ok(r, why));
    CHECK(r.savedata[0x03C + 3] == 0xFF && r.savedata[0x03C] == 0x20 && pstate::savedata_checksum_ok(r.savedata));
    // SAIL-1: the host's HD swift sail (0x77) in the sail slot is kept, not emptied
    s = world(), s.savedata[0x03C + 1] = 0x77;
    pstate::seal_savedata(s.savedata);
    text = pstate::write(s, why);
    r = pstate::State();
    CHECK(pstate::read(text, r, why) && guard::join_ok(r, why));
    CHECK(r.savedata[0x03C + 1] == 0x77);
}

// F4: a token bucket: a burst, then the rate
void bucket() {
    guard::Bucket b;
    int took = 0;
    for (int k = 0; k < 100; k++) took += b.take(1000, 4, 6);
    CHECK(took == 6);
    took = 0;
    for (uint32_t t = 1000; t < 11000; t += 10) took += b.take(t, 4, 6);  // 10 s more: 4 a second
    CHECK(took >= 39 && took <= 41);
    CHECK(b.take(0xFFFFFFF0u, 4, 6));  // (a clock far on: full again, not more)
    for (int k = 0; k < 10; k++) b.take(0xFFFFFFF0u, 4, 6);
    CHECK(!b.take(0xFFFFFFF0u, 4, 6));
}

}  // namespace

int main() {
    bucket();
    join_state();
    places();
    effects();
    snapshots();
    std::puts("coop_guard_test: ok");
    return 0;
}
