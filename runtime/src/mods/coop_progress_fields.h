// The save data fields online co-op shares (coop_progress.cpp), and how another game's changes to them are put into
// this one's: the checks on what a peer sends, without the game (runtime/tools/coop_progress_test.cpp, coop_fuzz_test.cpp).
// A change is {u16 offset, u8 size, the new value (big-endian, as the save data), and for bit fields the bits changed}.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "coop_item_ids.h"

namespace mods::coop::progress {

constexpr uint16_t kTable = 0x380, kMemSize = 0x24, kStages = 16, kSaveSize = 0x778;

enum Mode : uint8_t { kBits, kSet, kMax, kBottle };  // kBottle: a new bottle is the others' as an empty one
struct Field { uint16_t off, size; Mode mode; };

inline std::vector<Field> make_fields() {
    std::vector<Field> f = {
        {0x000, 2, kMax},      // dSv_player_status_a_c: max life (heart containers and pieces)
        {0x00E, 3, kSet},      //   sword, shield, bracelets (mSelectEquip)
        {0x012, 1, kMax},      //   wallet size
        {0x013, 1, kMax},      //   max magic
        {0x051, 21, kBits},    // dSv_player_get_item_c
        {0x06E, 1, kMax}, {0x06F, 1, kMax}, {0x070, 1, kMax},  // dSv_player_item_max_c: arrows, bombs
        {0x0B4, 13, kBits},    // dSv_player_collect_c: collected items, songs, Triforce, pearls
        {0x0C4, 0x84, kBits},  // dSv_player_map_c: charts, sea map
        {0x5C0, 0x64, kBits},  // dSv_ocean_c: salvage
        {0x624, 0x100, kBits}, // dSv_event_c: the story
    };
    for (uint16_t i = 0; i < 21; i++)  // dSv_player_item_c, dInvSlot_* (bottles 14-17)
        f.push_back({(uint16_t)(0x03C + i), 1, i >= 14 && i <= 17 ? kBottle : kSet});
    for (uint16_t s = 0; s < kStages; s++) {  // dSv_memBit_c of each stage
        const uint16_t m = kTable + s * kMemSize;
        f.push_back({m, 4, kBits});                 // chests
        f.push_back({(uint16_t)(m + 0x04), 16, kBits});  // switches 0-127
        f.push_back({(uint16_t)(m + 0x14), 4, kBits});   // pickups
        f.push_back({(uint16_t)(m + 0x18), 8, kBits});   // visited rooms
        f.push_back({(uint16_t)(m + 0x20), 1, kSet});    // small keys
        f.push_back({(uint16_t)(m + 0x21), 1, kBits});   // map, compass, big key, boss beaten, heart taken, boss met
    }
    return f;
}
inline const std::vector<Field>& fields() {
    static const std::vector<Field> f = make_fields();
    return f;
}

inline uint32_t value(const uint8_t* p, int n) {
    uint32_t v = 0;
    for (int i = 0; i < n; i++) v = v << 8 | p[i];
    return v;
}

// the field a change {off, size} is for: bit fields byte by byte (any bytes inside one), the others whole, as the
// sender sends them (an empty or partial change of another field is not one: a size 0 one matched the slot before)
inline const Field* field_of(uint16_t off, uint8_t size) {
    if (!size) return nullptr;
    for (const Field& k : fields())
        if (k.mode == kBits ? off >= k.off && off + size <= k.off + k.size : off == k.off && size == k.size) return &k;
    return nullptr;
}

// a field's value a game can have (fields that are counts or sizes: the game indexes its tables with them and keeps
// them in the host's save): max life (quarter hearts) at most 20 hearts, wallet size 0..2, max magic none, single or
// double, arrows' and bombs' maxima at most 99, a stage's small keys at most 15. Other fields: true
inline bool bound_ok(uint16_t off, uint8_t size, const uint8_t* v) {
    const uint32_t x = value(v, size);
    if (off == 0x000) return x <= 80;
    if (off == 0x012) return x <= 2;
    if (off == 0x013) return x == 0 || x == 16 || x == 32;
    if (off >= 0x06E && off <= 0x070) return x <= 99;
    if (off >= kTable && off < kTable + kStages * kMemSize && (off - kTable) % kMemSize == 0x20) return x <= 15;
    return true;
}

// a bit field byte another game may clear bits of: a stage's switches and the story's event bits (the game clears some
// of both in play). The others only gain: items got, collected, charts, salvage, chests, pickups, visited rooms, a
// stage's dungeon items (a peer clearing them would take them from the host's save)
inline bool clear_ok(uint16_t off) {
    if (off >= 0x624 && off < 0x724) return true;
    if (off >= kTable && off < kTable + kStages * kMemSize) {
        const uint16_t o = (off - kTable) % kMemSize;
        return o >= 0x04 && o < 0x14;
    }
    return false;
}

// the others' changes (m, n bytes) put into this game's save data through get(off) and put(off, byte); out: the fields
// as they are now (" 04A=50 66B=03"), for the trace. A change not of a field ends the message (the same build on both
// sends none); one with a value a field can't hold is refused, the rest taken
template <class Get, class Put> std::string put_fields(const uint8_t* d, size_t n, Get get, Put put) {
    std::string done;
    for (size_t i = 0; i + 3 <= n;) {
        const uint16_t off = (uint16_t)(d[i] | d[i + 1] << 8);
        const uint8_t size = d[i + 2];
        const Field* f = field_of(off, size);
        const size_t len = 3 + size * (f && f->mode == kBits ? 2 : 1);
        if (!f || i + len > n) break;
        const uint8_t* v = d + i + 3;
        char t[24];
        if (f->mode == kBits) {
            for (int b = 0; b < size; b++) {
                const uint8_t cur = get(off + b), mask = v[size + b];
                put(off + b, (uint8_t)((clear_ok((uint16_t)(off + b)) ? cur & ~mask : cur) | (v[b] & mask)));
            }
        } else if (f->mode == kBottle) {
            if (get(off) == 0xFF && v[0] != 0xFF) put(off, 0x50);  // dItemNo_EMPTY_BOTTLE_e
        } else {
            bool ok = bound_ok(off, size, v);
            for (int b = 0; b < size; b++) ok &= item_ok((uint16_t)(off + b), v[b]);
            if (!ok) {  // (an item number that slot can't hold, or a count out of the game's range: refused, the rest taken)
                snprintf(t, sizeof t, " %03X=%02X refused", off, v[0]);
                done += t, i += len;
                continue;
            }
            uint8_t cur[4];
            for (int b = 0; b < size; b++) cur[b] = get(off + b);
            if (f->mode == kSet || value(v, size) > value(cur, size))
                for (int b = 0; b < size; b++) put(off + b, v[b]);
        }
        snprintf(t, sizeof t, " %03X=%02X", off + size - 1, get(off + size - 1));  // (its last byte)
        done += t, i += len;
    }
    return done;
}

}  // namespace mods::coop::progress
