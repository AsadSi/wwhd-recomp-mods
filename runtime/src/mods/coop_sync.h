// Online co-op, the session (docs/online-coop.md): the menu's settings, hosting and joining, the other players as
// puppets, the join (the host's portable state loaded on the guest, saving off there) and back to the title when the
// host is gone. The world the players share (Tetra's ship, cannon shots, sea events, the host's monsters) is
// extras.cpp's, through world_messages() / host_state().
#pragma once
#include <algorithm>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

#include "coop_net.h"

struct Cpu;

namespace mods::coop::sync {

enum Kind : uint8_t { kPose = 1, kShip, kMonsters, kVoice, kArea, kKinds };  // the unreliable states (kVoice: coop_voice.h's
// frames; kArea: the monsters of the place a player runs, coop_monsters.h)

struct Settings {
    int role = 0;  // 0 host, 1 join (the catalogue's choice)
    std::string addr = "127.0.0.1", name = "Link";
    int port = net::kPort, tunic = 0;  // tunic: 0 green, 1 red, 2 blue, 3 purple (the Four Swords set)
    int character = 0;                 // who this game plays as (coop_pose.h's own_character)
    bool voice = false;                // proximity voice chat (coop_voice.h); off until chosen, as it asks for the microphone
};
Settings settings();
void set_settings(const Settings& s);  // the menu (any thread); a running session restarts with them
std::string status();  // (a copy: any thread)
constexpr const char* kTunics[] = {"Green", "Red", "Blue", "Purple"};

// every step, also at the title: the session started or stopped as the toggle says, the socket read and written
void poll(Cpu* c, bool on);
// every step in play, after the mods' monsters: this game's pose out, the other players drawn (`hull` Tetra's ship or
// the craft in tow, 0 none: whose deck carries poses in its frame; `aboard` this game's Link on it, extras' own check)
void step(Cpu* c, uint32_t link, uint32_t hull, bool aboard);

bool host();   // hosting
bool guest();  // joined someone's game (welcomed)
// another player's place in the world as drawn now (for pushing), i 0..kPuppets-1
bool place(int i, float out[3]);
// the player a monster at `at` goes for: this game's Link (`link`'s place) or another player shown here, the nearest,
// kept while no other is clearly nearer (by 30%) and it is still here; `target` is the monster's choice (player id, -1
// none yet), kept between calls. Out: where that player is
void nearest(const float at[3], uint32_t link, int& target, float out[3]);
// the guest's join, once its Link has arrived in the host's world: where the host stood on the ship's deck (its frame),
// for extras to set it down there once the ship is made (taken once)
bool take_deck_drop(float local[3]);
// the world's messages apply here: the host; a guest once its Link has arrived in the host's world (until then they
// would land in its own stage, wiped by the load)
bool arrived();
// every sound effect start the game makes (JAIZelBasic::seStart, interp.cpp's hook): one of Link's (its place inside his
// actor) goes to the other players, who play it at his puppet
// and false when this game's own Link's voice is not to sound (playing a character who has nothing for it; one she has
// is put in its place)
bool sound_started(Cpu* c);
// the game's HUD left over the title screen after a guest went back to it: hidden until it plays again (any thread)
bool hud_hidden();

// the world's reliable messages to this game (kFired, kSeaEvent, kHit, monster spawns and deaths), in order
struct WorldMsg { int from; net::Msg type; std::string body; };
std::vector<WorldMsg> take_world();
// how many of the held messages a step takes: all, or those before the (spawns+1)th kSpawn. The rest wait, in order,
// for the next step: a kKill or kHit is never taken before the kSpawn it follows (the kill found nothing
// and the monster made a step later was never removed)
inline size_t world_step_end(const std::vector<WorldMsg>& held, int spawns) {
    for (size_t i = 0; i < held.size(); i++)
        if (held[i].type == net::kSpawn && --spawns < 0) return i;
    return held.size();
}
// the host's newest state of a kind, shown 100 ms behind: two snapshots around then and how far between (t 0..1)
bool host_state(Kind k, std::string& a, std::string& b, float& t);
// how long ago (ms, on the clock states are shown by) the host's newest state of that kind was; INT32_MAX: none yet.
// A state the host stopped sending (its ship gone) stays the newest for ever: this tells it from a live one
int32_t host_state_age(Kind k);
// the host's newest pose is in that stage ("sea": out on the sea, not in Tetra's cabin or ashore in another stage)
bool host_in(const char* stage);
// the same for any player's states
bool state_of(int from, Kind k, std::string& a, std::string& b, float& t);
// who runs the monsters of a place (stage, room): the host where the host is; elsewhere the player who came first,
// while they stay (Asad's hybrid; the host decides and tells the guests). -1: nobody is there
int owner(const char stage[8], int room);
// a player is in that stage (the owners' table)
bool anyone_in(const char stage[8]);
// (the menu, any thread) this game's Link taken beside player id, where their newest pose is (a warp, as the mods'
// warps go: their stage, room and place)
void go_to(int id);
// the other players at sea (the stage "sea"), for the sea chart's markers (aspect.cpp; any thread): world x, z, heading
struct MapMark { float x, z; int16_t yaw; int tunic; };  // tunic: 0 green, 1 red, 2 blue, 3 purple (coop_net)
std::vector<MapMark> map_marks();

// the host's queue of guests' door asks (one each, its newest; the panel asks about the first). A guest asks once per
// door and waits for the answer, so a new ask is always taken; only a change to one still waiting is limited, to one
// in 5 s (a crafted guest can't keep changing the panel's question). false: not taken, for the host to refuse at once
// rather than leave the guest waiting 30 s for an answer that can't come
struct DoorAsk { int from; std::string stage; uint32_t at, no; };
inline bool door_ask_take(std::deque<DoorAsk>& asks, int from, const std::string& stage, uint32_t now, uint32_t& made) {
    const auto it = std::find_if(asks.begin(), asks.end(), [&](const DoorAsk& a) { return a.from == from; });
    if (it == asks.end()) asks.push_back({from, stage, now, ++made});
    else if (it->stage == stage) return true;  // (asked again: still waiting)
    else if (now - it->at < 5000) return false;
    else *it = DoorAsk{from, stage, now, ++made};  // (the panel shows the newest)
    return true;
}

}  // namespace mods::coop::sync
