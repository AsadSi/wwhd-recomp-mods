// Randomized test of what another player can send: datagrams into coop_net's receive (as the host and as a guest),
// bytes into coop_pose's unpack, progress changes into a save data buffer (coop_progress_fields.h), the host's world at a
// join (pstate::read and coop_join_check.h), voice frames (coop_voice_codec.h) and snapshot times and actor-making
// messages against coop_guard.h's limits. Seeded, so a run in ctest is the same every time; WWHD_FUZZ_ITERS and
// WWHD_FUZZ_SEED change it. Built with -DWWHD_FUZZ=ON (clang), the same entry is a libFuzzer target (coop_fuzz): the
// input's first byte picks what it goes to (0xFF pose, 0xFE progress, 0xFD a world from fields, 0xFC a world's text,
// 0xFB voice, 0xFA snapshot times; else a datagram).
// Run it under -fsanitize=address,undefined to catch a read or write out of bounds; without, the handler's own checks
// (player ids in range) and unpack's (used <= n) still hold.
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

#include <deque>

#include "coop_wire.h"
#include "mods/coop_guard.h"
#include "mods/coop_join_check.h"
#include "mods/coop_pose.h"
#include "mods/coop_progress_fields.h"
#include "mods/coop_voice_codec.h"

using namespace coop_test;
namespace testing = net::testing;

namespace {

struct Rng {
    uint64_t s;
    uint32_t next() {
        s ^= s << 13, s ^= s >> 7, s ^= s << 17;
        return (uint32_t)(s >> 11);
    }
    uint32_t below(uint32_t n) { return n ? next() % n : 0; }
};

constexpr uint16_t kHostPort = 40250;
constexpr uint16_t kPeers[] = {40201, 40202, 40203, 40204, 40205, kHostPort};

Recorder g_h;
size_t g_worlds = 0, g_worlds_taken = 0;  // worlds made, and taken by join_ok (the generator reaches both ways)
mods::coop::Pose g_valid_pose;
std::string g_valid_pose_bytes;

void setup_pose() {
    using namespace mods::coop;
    g_valid_pose.models.resize(3);
    for (Model& m : g_valid_pose.models) m.j.resize(10);
    g_valid_pose.models[2].k = kHeld;
    g_valid_pose.trail = 10, g_valid_pose.trail_pts.assign(kTrailPts, 1);
    g_valid_pose.chain = 3, g_valid_pose.rope_pts.assign(30, 2);
    g_valid_pose.flags = kOnSea, g_valid_pose.sea_dy = -20;  // (on the sea: its height above the waves at the end)
    pack(g_valid_pose, g_valid_pose_bytes);
}

void one_pose(const uint8_t* d, size_t n) {
    mods::coop::Pose p;
    size_t used = 0;
    if (mods::coop::unpack(d, n, p, &used)) {
        CHECK(used <= n);
        CHECK(p.rope_pts.size() <= 3 * 200 && p.chain <= 300 && (int)p.models.size() <= mods::coop::kMaxPoseModels);
        CHECK(p.trail <= 0 || mods::coop::trail_ok(p));
        CHECK(std::isfinite(p.pos[0]) && std::isfinite(p.pos[1]) && std::isfinite(p.pos[2]));
        CHECK(std::isfinite(p.sea_dy) && std::fabs(p.sea_dy) <= mods::coop::kSeaDyMax);
    }
}

// WWHD_FUZZ_SEEDS=<dir>: each input as the libFuzzer target takes it (its first byte the target) also written there, a
// starting corpus for coop_fuzz (synthetic: no game data)
void seed(uint8_t target, const std::string& b) {
    static const char* dir = getenv("WWHD_FUZZ_SEEDS");
    static int n = 0;
    if (!dir || n >= 3000) return;
    const std::string path = std::string(dir) + "/seed" + std::to_string(n++);
    if (FILE* f = fopen(path.c_str(), "wb")) {
        if (target) fputc(target, f);
        fwrite(b.data(), 1, b.size(), f), fclose(f);
    }
}

// progress changes into a save data buffer: never outside it; what only gains keeps its bits; no item slot emptied
// (bottles aside); counts and sizes stay in the game's ranges
void one_progress(const uint8_t* d, size_t n) {
    namespace pr = mods::coop::progress;
    static std::vector<uint8_t> save;
    if (save.empty() || (n && d[0] == 0)) {  // (now and then a fresh one; else the changes pile up as in a session)
        save.assign(pr::kSaveSize, 0);
        for (int i = 0; i < pr::kInventorySlots; i++) save[pr::kInventory + i] = i % 3 ? pr::kNone : 0x20;
        save[pr::kInventory + 0] = 0x20, save[pr::kSelectEquip] = 0x38, save[0x001] = 12, save[0x012] = 1, save[0x013] = 16;
    }
    const std::vector<uint8_t> was = save;
    pr::put_fields(d, n, [](uint16_t o) { CHECK(o < save.size()); return save[o]; },
                   [](uint16_t o, uint8_t v) { CHECK(o < save.size()); save[o] = v; });
    for (const pr::Field& f : pr::fields())
        for (uint16_t o = f.off; o < f.off + f.size; o++) {
            if (f.mode == pr::kBits && !pr::clear_ok(o)) CHECK((save[o] & was[o]) == was[o]);
            if (f.mode != pr::kBits && f.mode != pr::kBottle && save[o] != was[o]) CHECK(pr::item_ok(o, save[o]));
        }
    CHECK(pr::bound_ok(0x000, 2, &save[0]) && pr::bound_ok(0x012, 1, &save[0x012]) && pr::bound_ok(0x013, 1, &save[0x013]));
    for (uint16_t st = 0; st < pr::kStages; st++) {
        const uint16_t o = pr::kTable + st * pr::kMemSize + 0x20;
        CHECK(pr::bound_ok(o, 1, &save[o]));
    }
}

// the host's world as a guest takes it: what join_ok lets through is a place and save data the game can have
void check_world(pstate::State& s) {
    std::string why;
    g_worlds++;
    if (!mods::coop::guard::join_ok(s, why)) {
        CHECK(!why.empty());
        return;
    }
    CHECK(mods::coop::guard::stage_known(s.stage.c_str(), s.stage.size() + 1) && mods::coop::guard::room_ok(s.room));
    CHECK(s.layer >= -1 && s.layer <= 15 && mods::coop::guard::place_ok(s.pos));
    CHECK(pstate::savedata_checksum_ok(s.savedata));
    g_worlds_taken++;
    namespace pr = mods::coop::progress;
    for (uint16_t o = pr::kInventory; o < pr::kInventory + pr::kInventorySlots; o++) CHECK(s.savedata[o] == pr::kNone || pr::item_ok(o, s.savedata[o]));
}
void one_world_text(const uint8_t* d, size_t n) {
    pstate::State s;
    std::string why;
    if (pstate::read(std::string((const char*)d, n), s, why)) check_world(s);
}
// a world made from the input's bytes (a stage from the table or not, room, layer, places, save data), through the
// file text as the host sends it
void one_world(const uint8_t* d, size_t n) {
    size_t o = 0;
    auto byte = [&]() -> uint8_t { return o < n ? d[o++] : 0; };
    auto f32 = [&] { float v; uint8_t b[4] = {byte(), byte(), byte(), byte()}; memcpy(&v, b, 4); return std::isfinite(v) ? v : 0.f; };
    pstate::State s;
    s.title_id = "0005000010143500", s.game_hash = "0", s.runtime = "fuzz", s.created = "2026-11-30 12:00:00";
    const uint8_t pick = byte();
    constexpr size_t kNames = sizeof kStageNames / sizeof kStageNames[0];
    s.stage = pick < 200 ? kStageNames[pick % kNames].first : std::string(1 + byte() % 7, (char)('A' + byte() % 26));
    s.room = (int8_t)byte(), s.start_room = (int8_t)byte(), s.layer = (int8_t)byte();
    for (float& v : s.pos) v = f32();
    s.has_ship = byte() & 1;
    for (float& v : s.ship_pos) v = f32();
    s.savedata.assign(pstate::kSaveDataSize, 0);
    const uint8_t sane = byte();
    for (size_t i = 0; i < pstate::kSaveDataUsed && o < n; i++) s.savedata[i] = byte();
    if (sane & 1) {  // (counts in range, so the rest is looked at too)
        s.savedata[0] = 0, s.savedata[1] = 12, s.savedata[0x12] = 1, s.savedata[0x13] = 16;
        for (int k = 0x6E; k <= 0x70; k++) s.savedata[k] = 30;
        for (int st = 0; st < 16; st++) s.savedata[0x380 + st * 0x24 + 0x20] = 0;
    }
    pstate::seal_savedata(s.savedata);
    s.hd_player.assign(pstate::kHdPlayerSize, 0), s.hd_status.assign(pstate::kHdStatusSize, 0);
    s.hd_event.assign(pstate::kHdEventSize, 0), s.hd_map.assign(pstate::kHdMapSize, 0);
    std::string why;
    const std::string text = pstate::write(s, why);
    pstate::State r;
    if (!text.empty() && pstate::read(text, r, why)) check_world(r);
    if (!text.empty() && g_worlds % 40 == 1) seed(0xFC, text);
}

// another player's voice frames, decoded as voice::received does
void one_voice(const uint8_t* d, size_t n) {
    namespace v = mods::coop::voice;
    int16_t pcm[v::kFrame];
    for (size_t o = 0; o + v::kFrameBytes <= n; o += v::kFrameBytes) v::codec::decode(d + o, pcm);
}

// snapshot times as a player's game stamps them (any): the queue stays bounded and in order; and actor-making messages
// at those times against a bucket: no more than its burst and rate
void one_snapshots(const uint8_t* d, size_t n) {
    std::deque<std::pair<uint32_t, int>> q;
    mods::coop::guard::Bucket b;
    uint32_t first = 0;
    int took = 0;
    for (size_t o = 0; o + 4 <= n; o += 4) {
        uint32_t ms;
        memcpy(&ms, d + o, 4);
        if (mods::coop::guard::snapshot_in_order(q, ms)) q.emplace_back(ms, 0), mods::coop::guard::snapshot_trim(q, ms);
        CHECK(q.size() <= mods::coop::guard::kKeep);
        for (size_t i = 1; i < q.size(); i++) CHECK((int32_t)(q[i].first - q[i - 1].first) > 0);
        if (!o) first = ms;
        took += b.take(ms, 4, 6);
    }
    (void)first, (void)took;  // (times may go back and wrap: the bucket only promises it does not take more than it has)
    CHECK(b.tokens <= 6);
}

// the input's first byte: who we are and who sends; the rest: the datagram
void one_datagram(const uint8_t* d, size_t n) {
    if (n < 1) return;
    const bool host = d[0] & 1;
    const net::Role want = host ? net::Role::kHost : net::Role::kGuest;
    if (net::role() != want) {
        std::string why;
        CHECK(host ? net::start(net::Role::kHost, "", 0, "Host", 0, why) : net::start(net::Role::kGuest, "127.0.0.1", kHostPort, "Guest", 1, why));
    }
    const sockaddr_in from = local(kPeers[(d[0] >> 1) % (sizeof kPeers / sizeof kPeers[0])]);
    testing::receive(from, d + 1, n - 1, g_h);
    // a guest told to leave: as poll() would, start again
    if (!testing::left_why().empty()) net::stop(nullptr);
}

// a random datagram that looks like a real one more often than not: a valid head, then a control body of messages with
// sensible ids and lengths, or a state; then a few bytes changed
std::string make_datagram(Rng& r) {
    std::string p;
    p += (char)r.below(256);
    if (r.below(8) == 0) {  // pure noise
        const size_t n = r.below(64);
        for (size_t i = 0; i < n; i++) p += (char)r.below(256);
        return p;
    }
    const bool clean = r.below(3) == 0;  // (left as made: a join, a goodbye, a message in order reach their paths)
    if (clean && r.below(3) == 0) {  // a guest's hello, or a goodbye
        if (r.below(2)) return p + control(0, 1, {{net::kHello, 0, hello_body(std::string(r.below(60), 'n'), (uint8_t)r.below(256))}});
        const uint32_t t = testing::token((int)r.below(net::kMaxPlayers));  // (a link's number: right now and then)
        return p + testing::head(0, 0, 0) + std::string("\0\0\0\0", 4) + (char)net::kBye + std::string((const char*)&t, 4);
    }
    const uint8_t kind = r.below(4) == 0 ? (uint8_t)r.below(256) : r.below(3) == 0 ? 0xFE : r.below(2) ? 0 : (uint8_t)(1 + r.below(8));
    p += testing::head(kind, (uint8_t)r.below(256), r.below(4) == 0 ? r.below(16) : r.below(3));  // (an ack past what was sent: dropped)
    if (kind == 0) {
        uint32_t first = !clean && r.below(3) == 0 ? r.next() : 1 + r.below(clean ? 4 : 12);
        p.append((const char*)&first, 4);
        const int msgs = (int)r.below(6);
        for (int i = 0; i < msgs; i++) {
            const uint8_t type = r.below(4) == 0 ? (uint8_t)r.below(256) : (uint8_t)(1 + r.below(net::kRupees));
            std::string body = type == net::kHello && r.below(2) ? hello_body(std::string(r.below(100), 'n'), (uint8_t)r.below(256)) : std::string();
            if (body.empty()) {
                const size_t n = r.below(4) == 0 ? r.below(1500) : r.below(24);
                for (size_t k = 0; k < n; k++) body += (char)r.below(256);
            }
            uint16_t len = !clean && r.below(16) == 0 ? (uint16_t)r.below(65536) : (uint16_t)body.size();
            p += (char)type, p += (char)r.below(256), p.append((const char*)&len, 2), p += body;
        }
        if (!clean && r.below(3) == 0) p.append(std::string{"\0\0\0\0", 4}) += (char)net::kBye;
    } else if (kind == 1 && r.below(2)) {
        p += g_valid_pose_bytes;
    } else {
        const size_t n = r.below(300);
        for (size_t k = 0; k < n; k++) p += (char)r.below(256);
    }
    if (clean) return p;
    const int flips = (int)r.below(4);
    for (int i = 0; i < flips && p.size() > 1; i++) p[1 + r.below((uint32_t)p.size() - 1)] = (char)r.below(256);
    if (r.below(10) == 0 && p.size() > 2) p.resize(1 + r.below((uint32_t)p.size() - 1));
    return p;
}

// a progress message as a sender makes one (whole fields, bit bytes with masks), changed now and then
std::string make_progress(Rng& r) {
    namespace pr = mods::coop::progress;
    std::string m;
    m += (char)(r.below(16) == 0 ? 0 : 1);  // (the first byte: 0 a fresh save)
    const int k = 1 + (int)r.below(8);
    for (int i = 0; i < k; i++) {
        const pr::Field& f = pr::fields()[r.below((uint32_t)pr::fields().size())];
        const bool bits = f.mode == pr::kBits;
        const uint16_t off = bits ? (uint16_t)(f.off + r.below(f.size)) : f.off;
        const uint8_t size = bits ? 1 : (uint8_t)f.size;
        m += (char)(off & 0xFF), m += (char)(off >> 8), m += (char)size;
        for (int b = 0; b < size * (bits ? 2 : 1); b++) m += (char)(r.below(4) == 0 ? 0xFF : r.below(256));
    }
    for (int flips = (int)r.below(3); flips > 0 && m.size() > 1; flips--) m[1 + r.below((uint32_t)m.size() - 1)] = (char)r.below(256);
    return m;
}

std::string make_bytes(Rng& r, size_t most) {
    std::string b(r.below((uint32_t)most), '\0');
    for (char& c : b) c = (char)r.below(256);
    return b;
}

std::string make_pose(Rng& r) {
    std::string b = g_valid_pose_bytes;
    const int flips = 1 + (int)r.below(6);
    for (int i = 0; i < flips; i++) b[r.below((uint32_t)b.size())] = (char)r.below(256);
    if (r.below(4) == 0) b.resize(r.below((uint32_t)b.size() + 1));
    if (r.below(8) == 0) b += std::string(r.below(4000), (char)r.below(256));
    return b;
}

}  // namespace

#ifdef WWHD_LIBFUZZER
extern "C" int LLVMFuzzerTestOneInput(const uint8_t* d, size_t n) {
    static const bool once = (setup_pose(), true);
    (void)once;
    if (!n) return 0;
    switch (d[0]) {
    case 0xFF: one_pose(d + 1, n - 1); break;
    case 0xFE: one_progress(d + 1, n - 1); break;
    case 0xFD: one_world(d + 1, n - 1); break;
    case 0xFC: one_world_text(d + 1, n - 1); break;
    case 0xFB: one_voice(d + 1, n - 1); break;
    case 0xFA: one_snapshots(d + 1, n - 1); break;
    default: one_datagram(d, n); break;
    }
    return 0;
}
#else
int main() {
    setup_pose();
    const char* it = getenv("WWHD_FUZZ_ITERS");
    const char* sd = getenv("WWHD_FUZZ_SEED");
    const long iters = it ? atol(it) : 100000;
    Rng r{sd ? strtoull(sd, nullptr, 10) : 0x5EED1234ABCDull};
    for (long i = 0; i < iters; i++) {
        const std::string p = make_datagram(r);
        one_datagram((const uint8_t*)p.data(), p.size());
        if (i % 20 == 0 && !p.empty() && (uint8_t)p[0] < 0xFA) seed(0, p);
        if (i % 4 == 0) {
            const std::string b = make_pose(r);
            one_pose((const uint8_t*)b.data(), b.size());
            if (i % 80 == 0) seed(0xFF, b);
        }
        if (i % 4 == 1) {
            const std::string b = make_progress(r);
            one_progress((const uint8_t*)b.data(), b.size());
            if (i % 80 == 1) seed(0xFE, b);
        }
        if (i % 50 == 2) {
            std::string b = make_bytes(r, 2400);
            if (b.size() > 12 && r.below(2)) {  // (in the world: a known stage, room, layer and places)
                b[0] = (char)r.below(200), b[1] = (char)r.below(64), b[3] = (char)0xFF;
                for (int k = 4; k < 12; k++) b[k] = 0;
            }
            one_world((const uint8_t*)b.data(), b.size());
            if (i % 500 == 2) seed(0xFD, b);
        }
        if (i % 16 == 3) {
            const std::string b = make_bytes(r, 4 * 163 + 10);
            one_voice((const uint8_t*)b.data(), b.size());
            if (i % 800 == 3) seed(0xFB, b);
        }
        if (i % 16 == 5) {  // times: a stream, then crafted ones
            std::string b;
            uint32_t t = r.next();
            for (int k = (int)r.below(80); k > 0; k--) {
                t = r.below(4) == 0 ? r.next() : r.below(8) == 0 ? t + 0x80000000u : t + r.below(60);
                b.append((const char*)&t, 4);
            }
            one_snapshots((const uint8_t*)b.data(), b.size());
            if (i % 160 == 5) seed(0xFA, b);
        }
        if (i % 1000 == 999) net::stop(nullptr);  // (a fresh session now and then: hellos are taken again)
    }
    net::stop(nullptr);
    std::printf("coop_fuzz_test: %ld datagrams, %zu messages, %d states, %zu joins, %zu leaves: ok\n", iters, g_h.messages.size(),
                g_h.states, g_h.joined_ids.size(), g_h.left_ids.size());
    // the generator reached the paths it is for
    CHECK((long)g_h.joined_ids.size() > iters / 1000 && (long)g_h.messages.size() > iters / 1000 && g_h.states > 0 && !g_h.left_ids.empty());
    std::printf("coop_fuzz_test: %zu worlds, %zu taken\n", g_worlds, g_worlds_taken);
    CHECK(g_worlds_taken > 0 && g_worlds_taken < g_worlds);
    return 0;
}
#endif
