// The item numbers another player's progress may put into this game's save data (coop_progress.cpp): what each
// inventory slot and equipment byte of dSv_save_c can hold (the tww decomp's dItemNo_ values, d_item_data.h; the same
// in the HD game, as cheats.cpp's all_items gives them). Anything else is refused, as it would index the game's tables.
#pragma once
#include <cstdint>

namespace mods::coop::progress {

constexpr uint16_t kInventory = 0x03C, kInventorySlots = 21, kSelectEquip = 0x00E;
constexpr uint8_t kNone = 0xFF;

// true: v may go into save data byte `off` (bytes that are not an item number: always true). An inventory slot is not
// emptied (kNone) by another player: in play only bottles are (coop_progress's own mode for them); the equipment may be
// (the sword is taken in the Forsaken Fortress)
inline bool item_ok(uint16_t off, uint8_t v) {
    if (v == kNone) return !(off >= kInventory && off < kInventory + kInventorySlots) || (off - kInventory >= 14 && off - kInventory <= 17);
    if (off >= kInventory && off < kInventory + kInventorySlots) {
        switch (off - kInventory) {
        case 0: return v == 0x20;                                   // telescope
        case 1: return v == 0x78;                                   // sail (the HD swift sail: the sender logs an id missing here)
        case 2: return v == 0x22;                                   // Wind Waker
        case 3: return v == 0x25;                                   // grappling hook
        case 4: return v == 0x24;                                   // spoils bag
        case 5: return v == 0x2D;                                   // boomerang
        case 6: return v == 0x34;                                   // Deku leaf
        case 7: return v == 0x21;                                   // Tingle tuner (HD: the Tingle bottle)
        case 8: return v == 0x23 || v == 0x26;                      // picto box, deluxe
        case 9: return v == 0x29;                                   // iron boots
        case 10: return v == 0x2A;                                  // magic armor
        case 11: return v == 0x2C;                                  // bait bag
        case 12: return v == 0x27 || v == 0x35 || v == 0x36;        // bow; with fire and ice arrows; with light arrows
        case 13: return v == 0x31;                                  // bomb bag
        case 14: case 15: case 16: case 17: return v >= 0x50 && v <= 0x59;  // bottles: empty, potions, soup, water, fairy...
        case 18: return v == 0x30;                                  // delivery bag
        case 19: return v == 0x2F;                                  // hookshot
        case 20: return v == 0x33;                                  // skull hammer
        }
    }
    if (off == kSelectEquip) return v == 0x38 || v == 0x39 || v == 0x3A || v == 0x3E;  // sword, master swords 1-3
    if (off == kSelectEquip + 1) return v == 0x3B || v == 0x3C;                        // shield, mirror shield
    if (off == kSelectEquip + 2) return v == 0x28;                                     // power bracelets
    return true;
}

}  // namespace mods::coop::progress
