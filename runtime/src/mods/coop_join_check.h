// Online co-op: the host's world as a guest takes it at a join (coop_sync's kJoinState), checked before it is loaded
// (security review 2026-11-30 JOIN-1). No game here: tested in runtime/tools/coop_guard_test.cpp, fuzzed in coop_fuzz_test.
#pragma once
#include <string>

#include "../portable_state.h"
#include "coop_guard.h"
#include "coop_item_ids.h"
#include "coop_progress_fields.h"

namespace mods::coop::guard {

// true: the host's portable state (as pstate::read took it) may be loaded here: a stage the game has, a room 0..63, a
// layer -1..15, Link's place (and the boat's) in the world, its save data's counts in the game's ranges (as another
// player's progress must be). An item number a slot can't hold is emptied (the save data sealed again) rather than the
// join refused: the HD game may have one coop_item_ids.h lacks
inline bool join_ok(pstate::State& s, std::string& why) {
    if (!stage_known(s.stage.c_str(), s.stage.size() + 1)) return why = "a stage this game doesn't have", false;
    if (!room_ok(s.room)) return why = "a room out of range", false;
    if (s.layer < -1 || s.layer > 15) return why = "a layer out of range", false;
    if (!place_ok(s.pos) || (s.has_ship && !place_ok(s.ship_pos))) return why = "a place out of the world", false;
    if (s.savedata.size() < pstate::kSaveDataUsed) return why = "no save data", false;
    const uint8_t* sv = s.savedata.data();
    bool ok = progress::bound_ok(0x000, 2, sv) && progress::bound_ok(0x012, 1, sv + 0x012) && progress::bound_ok(0x013, 1, sv + 0x013);
    for (uint16_t o = 0x06E; o <= 0x070; o++) ok &= progress::bound_ok(o, 1, sv + o);
    for (uint16_t st = 0; st < progress::kStages; st++) {
        const uint16_t o = progress::kTable + st * progress::kMemSize + 0x20;
        ok &= progress::bound_ok(o, 1, sv + o);
    }
    if (!ok) return why = "save data out of the game's ranges", false;
    bool emptied = false;
    for (uint16_t o = progress::kSelectEquip; o < progress::kSelectEquip + 3; o++)
        if (sv[o] != progress::kNone && !progress::item_ok(o, sv[o])) s.savedata[o] = progress::kNone, emptied = true;
    for (uint16_t o = progress::kInventory; o < progress::kInventory + progress::kInventorySlots; o++)
        if (sv[o] != progress::kNone && !progress::item_ok(o, sv[o])) s.savedata[o] = progress::kNone, emptied = true;
    if (emptied) pstate::seal_savedata(s.savedata);
    return true;
}

}  // namespace mods::coop::guard
