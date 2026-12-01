// Another player's progress put into this game's save data (runtime/src/mods/coop_progress_fields.h), on a save data
// buffer of our own: what a peer may change and what it may not (security review 2026-11-30: F13, PROG-1, F5).
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "mods/coop_progress_fields.h"

#define CHECK(x)                                                                    \
    do {                                                                            \
        if (!(x)) {                                                                 \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #x); \
            std::exit(1);                                                           \
        }                                                                           \
    } while (0)

using namespace mods::coop::progress;

namespace {

std::vector<uint8_t> g_save;

// a change as the sender makes it: {u16 off, u8 size, value bytes, (bit fields) mask bytes}
std::string change(uint16_t off, std::vector<uint8_t> v, std::vector<uint8_t> mask = {}) {
    std::string b{(char)(off & 0xFF), (char)(off >> 8), (char)v.size()};
    b.append(v.begin(), v.end());
    b.append(mask.begin(), mask.end());
    return b;
}
std::string put(const std::string& m) {
    return put_fields((const uint8_t*)m.data(), m.size(), [](uint16_t o) { return o < g_save.size() ? g_save[o] : (uint8_t)0; },
                      [](uint16_t o, uint8_t v) { CHECK(o < g_save.size()); g_save[o] = v; });
}
// a fresh save: a few items, a sword, two of everything
void fresh() {
    g_save.assign(kSaveSize, 0);
    for (int i = 0; i < kInventorySlots; i++) g_save[kInventory + i] = kNone;
    g_save[kInventory + 0] = 0x20, g_save[kInventory + 14] = kNone, g_save[kSelectEquip] = 0x38;
    g_save[0x001] = 12, g_save[0x012] = 1, g_save[0x013] = 16, g_save[0x06E] = 30, g_save[0x06F] = 30;
}

// F13: an empty change, or one not the whole of a field that is not bits, is not taken
void whole_fields() {
    fresh();
    const std::vector<uint8_t> was = g_save;
    put(change(0x04E, {}) + change(0x04D, {0x51}));  // (size 0: matched the bottle slot before and wrote 0x50 into 0x4E)
    CHECK(g_save == was);
    put(change(0x00F, {0x3C}));  // the shield alone: not how the sender sends mSelectEquip (3 bytes)
    CHECK(g_save == was);
    put(change(0x03C, {0x20, 0x22}));  // two slots as one
    CHECK(g_save == was);
    put(change(0x000, {0x00}));  // half of max life
    CHECK(g_save == was);
    // as the sender sends them: taken
    put(change(0x04D, {0x51}));
    CHECK(g_save[0x04D] == 0x50 && g_save[0x04E] == kNone);
    put(change(kInventory + 1, {0x77}));  // SAIL-1: the HD swift sail, bought by another player
    CHECK(g_save[kInventory + 1] == 0x77);
    put(change(0x00E, {0x39, 0x3B, 0x28}));
    CHECK(g_save[0x00E] == 0x39 && g_save[0x00F] == 0x3B && g_save[0x010] == 0x28);
    put(change(0x625, {0x04}, {0x04}));  // a story bit
    CHECK(g_save[0x625] == 0x04);
}

// PROG-1: counts and sizes only in the game's ranges (they index its tables and stay in the host's save)
void ranges() {
    fresh();
    const std::vector<uint8_t> was = g_save;
    const uint16_t keys = kTable + 3 * kMemSize + 0x20;
    put(change(0x012, {0xFF}) + change(0x000, {0xFF, 0xFF}) + change(0x000, {0x00, 81}) + change(0x013, {0xFF}) +
        change(0x013, {20}) + change(0x06E, {0xFF}) + change(0x06F, {100}) + change(0x070, {0xFF}) + change(keys, {0xFF}) +
        change(keys, {16}));
    CHECK(g_save == was);
    // the game's own values: taken (a maximum only upwards)
    put(change(0x012, {2}) + change(0x000, {0x00, 80}) + change(0x013, {32}) + change(0x06E, {99}) + change(0x06F, {60}) +
        change(keys, {3}));
    CHECK(g_save[0x012] == 2 && g_save[0x001] == 80 && g_save[0x013] == 32 && g_save[0x06E] == 99 && g_save[0x06F] == 60 &&
          g_save[keys] == 3);
    put(change(keys, {0}) + change(0x012, {1}));  // (keys set as they are; a smaller wallet not)
    CHECK(g_save[keys] == 0 && g_save[0x012] == 2);
}

// F5: another player can't take what the host has: bits other than switches and story bits only set, no item slot
// emptied (bottles and the equipment may be)
void only_gains() {
    fresh();
    const uint16_t chests = kTable + 2 * kMemSize, switches = chests + 0x04, visited = chests + 0x18, dungeon = chests + 0x21;
    for (uint16_t o : {(uint16_t)0x051, (uint16_t)0x0B4, (uint16_t)0x0C4, (uint16_t)0x5C0, chests, (uint16_t)(chests + 0x14), visited, dungeon, switches, (uint16_t)0x624})
        g_save[o] = 0xFF;
    std::string m;
    for (uint16_t o : {(uint16_t)0x051, (uint16_t)0x0B4, (uint16_t)0x0C4, (uint16_t)0x5C0, chests, (uint16_t)(chests + 0x14), visited, dungeon, switches, (uint16_t)0x624})
        m += change(o, {0x00}, {0xFF});
    m += change(kInventory + 0, {kNone}) + change(kInventory + 20, {kNone});
    put(m);
    for (uint16_t o : {(uint16_t)0x051, (uint16_t)0x0B4, (uint16_t)0x0C4, (uint16_t)0x5C0, chests, (uint16_t)(chests + 0x14), visited, dungeon})
        CHECK(g_save[o] == 0xFF);
    CHECK(g_save[switches] == 0 && g_save[0x624] == 0);  // (these the game clears in play)
    CHECK(g_save[kInventory] == 0x20);
    // set: taken
    g_save[0x051] = 0, g_save[visited] = 0x01;
    put(change(0x051, {0x80}, {0x80}) + change(visited, {0x02}, {0x03}));
    CHECK(g_save[0x051] == 0x80 && g_save[visited] == 0x03);
    // the equipment may go empty (no sword in the Forsaken Fortress)
    put(change(kSelectEquip, {kNone, kNone, kNone}));
    CHECK(g_save[kSelectEquip] == kNone);
}

}  // namespace

int main() {
    only_gains();
    whole_fields();
    ranges();
    std::puts("coop_progress_test: ok");
    return 0;
}
