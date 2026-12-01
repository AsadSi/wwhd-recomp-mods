// Online co-op (docs/online-coop.md): Link's pose as he is drawn, and puppets that show another player's pose.
// A pose is every joint matrix of every model Link drew in one logic step, relative to his place and heading.
// A puppet is our own copy of each of Link's models (made beside his, on his heap, as he is created), its joint
// matrices written from a pose and entered for drawing after him: no player logic, no process of its own.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

struct Cpu;

namespace mods::coop {

constexpr int kPuppets = 3;  // up to three other players
// what a peer's pose may hold (unpack refuses more): models (Link's own, at most 64, and what he holds), each puppet's
// copies of held models at once (more given back, see held_to_free), the sword trail's points (60 base and 60 tip, x, y, z) and its fields' ranges as the game's
// daPy_swBlur_c has them: its count at most 58 (copySwBlur caps it there; draw reads point count + 1 of the 60), its
// index into the swing's position buffer below 0x300 (initSwBlur/copySwBlur set 10 x the animation frame, 0x95 for a
// jump cut's landing), colour 0 normal, 1 elixir soup, 2 parry
constexpr int kMaxPoseModels = 96, kMaxHeldPerPuppet = 16;
constexpr uint32_t kTrailPts = 2 * 60 * 3;
constexpr int32_t kTrailCountMax = 58, kTrailIdxMax = 0x300, kTrailColors = 3;
constexpr float kMaxPlace = 1e6f;  // a pose's place, at most this far from the middle on each axis

struct Joint { int16_t q[4], t[3]; uint8_t s; };  // rotation (x32767), translation (x8), uniform scale (x64)
constexpr uint8_t kHeld = 0xFF;  // a model's k: one Link makes as he takes it out (his sword, an item), by its file
struct Model {
    uint8_t k = 0;            // Link's model by creation order, or kHeld
    uint16_t file = 0;        // kHeld: its file in Link's archive, made with these differed-list flags
    uint32_t diff = 0;
    uint32_t shown = ~0u;     // its materials shown (the sheath's blade...)
    float brk = -1;           // kHeld: a bomb's fuse warning, the frame of Link's bomb brk it drew with (-1: none)
    std::vector<Joint> j;
};
struct Pose {
    char stage[8] = {};
    int8_t room = 0;
    uint8_t flags = 0;           // kOnDeck: pos is ship-local (step 3); kOnSea: sea_dy follows
    float pos[3] = {};
    int16_t yaw = 0;
    uint16_t proc = 0, equip = 0;
    std::vector<Model> models;
    // the sword's trail (daPy_swBlur_c, Link +0x73EC) while it shows: its count, index, colour, top rate, then 60 base
    // and 60 tip points relative to his place and heading (x4)
    int32_t trail = 0, trail_idx = 0, trail_color = 0;
    float trail_top = 0;
    std::vector<int16_t> trail_pts;
    // the hookshot's chain while it flies (daHookshot_c): its links, their root (Link +0x72F0) relative to his place and
    // heading (x4), their angle (x; y relative to his heading)
    uint16_t chain = 0;
    int16_t chain_root[3] = {}, chain_angle[2] = {};
    // the grappling hook's rope (daHimo2's line, +0x204C): its width and points relative to his place and heading (x4)
    float rope_width = 0;
    std::vector<int16_t> rope_pts;
    // kOnSea: his height above his own game's waves (daSea_calcWave at his x, z): a boat's draft, Link's swim depth
    float sea_dy = 0;
};
// a pose's flags bit 3: he is on the sea's surface (sailing the boat, swimming), sea_dy sent with it. Each game runs its
// own sea, so the others show him at their own waves there plus sea_dy (coop_sync.cpp), not at his height
constexpr uint8_t kOnSea = 8;
constexpr float kSeaDyMax = 1000;  // unpack refuses a sea_dy past this (the sender sends one within 300)

// the bytes of a pose (the recorder's frame and the network's), and back (coop_pose_wire.cpp). unpack refuses a pose
// with a non-finite float, a place past kMaxPlace, a model twice, more models or rope or chain points than the caps,
// a sea_dy past kSeaDyMax; a sword trail out of the game's ranges is dropped (the pose kept, without it)
void pack(const Pose& p, std::string& out);
bool unpack(const uint8_t* d, size_t n, Pose& p, size_t* used = nullptr);
bool trail_ok(const Pose& p);  // its sword trail's fields in the game's ranges (the sender checks its own too)

// a puppet's copy of a model its player held (coop_pose.cpp): its file, the model and its heap (0: not made), and the
// step it was last wanted
struct Held { uint16_t file = 0; uint32_t model = 0, heap = 0, used = 0; };
// which of a puppet's held copies to give back when it has kMaxHeldPerPuppet and wants another (the cap
// is not for a whole stage): never one its pose holds now; one not made first, then the one wanted least lately; -1 if
// none may go
int held_to_free(const std::vector<Held>& held, const Pose& now);

// a pose between two, t 0..1: the place, the heading the short way, each joint of the models both have, and sea_dy
// when both are on the sea
void blend(const Pose& a, const Pose& b, float t, Pose& out);

// the real Link's pose from his last draw (step() asks for a new one each logic step); false until one is taken
bool own_pose(Pose& out);
// what puppet i shows: a pose drawn at a place and heading (nullptr: hidden), in a tunic (0 green, 1 red, 2 blue, 3 purple)
void show(int i, const Pose* p, const float pos[3], int16_t yaw, int tunic = 0);
// this game's own Link's tunic while a session is on (-1: none, his own clothes)
void own_tunic(int tunic);
// who this game plays as (0 Link, 1 Tetra, 2 Medli, 3 Princess Zelda): drawn in Link's place here, and the others see
// it (a pose's flags, bits 4-5)
constexpr int kCharacters = 4;
constexpr const char* kCharacterNames[kCharacters] = {"Link", "Tetra", "Medli", "Zelda"};
void own_character(int ch);
int own_char();
// a sound effect Link's voice starts (JA_SE_LK_V_*: 0x1800 + the variant daPy_lk_c::voiceStart picks) as character `ch`
// says it: hers (Medli's MD_*; Tetra and Zelda Zelda's ZL_*), 0 none (she has nothing for it); any other sound as it is
uint32_t char_voice(uint32_t id, int ch);
// a character's model whose view this draw already calculated (for her face, before her entry): its entry's view
// calc is skipped (interp.cpp's J3DModel::viewCalc hook)
bool view_done(uint32_t model);

// a particle effect Link started (dPa_control_c::set while he executes), relative to his place and heading
struct Effect { uint16_t id; int16_t at[3], angle[3]; };
void link_executes(uint32_t link);       // camera.cpp's daPy_Execute hook: Link (0 when he is done)
uint32_t executing();                    // Link while his execute runs, else 0
void particle(Cpu* c);                   // extras.cpp's dPa_control_c::set hook, before it runs
std::vector<Effect> take_effects();      // this step's, for the other players
void effect_at(Cpu* c, const Effect& e, const float pos[3], int16_t yaw);  // one of theirs, at a puppet

// each logic step (extras.cpp): the test aids WWHD_COOP_RECORD=<file> and WWHD_COOP_GHOST=<file>[@dx,dz]
void step(Cpu* c, uint32_t link, bool on);

}  // namespace mods::coop
