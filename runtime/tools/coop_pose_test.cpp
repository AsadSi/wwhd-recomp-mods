// A pose's bytes (runtime/src/mods/coop_pose_wire.cpp): pack and unpack agree, and unpack refuses what would go wrong in
// the game (audit 2026-11-27 #3 rope points, #8 the sword trail and held models, #12 floats).
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>

#include "mods/coop_pose.h"

#define CHECK(x)                                                                    \
    do {                                                                            \
        if (!(x)) {                                                                 \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #x); \
            std::exit(1);                                                           \
        }                                                                           \
    } while (0)

using namespace mods::coop;

static Pose sample() {
    Pose p;
    memcpy(p.stage, "sea\0\0\0\0", 8);
    p.room = 11, p.flags = 0x10, p.pos[0] = 100.5f, p.pos[1] = -3, p.pos[2] = 2e5f, p.yaw = -1234, p.proc = 7, p.equip = 0x38;
    Model body;
    body.k = 0, body.shown = 0xF, body.j.resize(40);
    for (size_t i = 0; i < body.j.size(); i++) body.j[i] = {{(int16_t)i, 2, 3, 32767}, {1, (int16_t)-i, 3}, 64};
    Model sword;
    sword.k = kHeld, sword.file = 0x21, sword.diff = 0x11020203, sword.brk = 12.5f, sword.j.resize(2);
    p.models = {body, sword};
    p.trail = 20, p.trail_idx = 5, p.trail_color = 2, p.trail_top = 0.5f;
    p.trail_pts.assign(kTrailPts, 7);
    p.chain = 12, p.chain_root[0] = 9, p.chain_angle[1] = -5;
    p.rope_width = 1.5f, p.rope_pts.assign(3 * 50, -2);
    return p;
}

static bool round_trip(const Pose& p, Pose& q, std::string* bytes = nullptr) {
    std::string b;
    pack(p, b);
    if (bytes) *bytes = b;
    size_t used = 0;
    return unpack((const uint8_t*)b.data(), b.size(), q, &used) && used == b.size();
}

int main() {
    // the same pose back
    const Pose p = sample();
    Pose q;
    std::string bytes;
    CHECK(round_trip(p, q, &bytes));
    CHECK(!memcmp(q.stage, p.stage, 8) && q.room == p.room && q.pos[2] == p.pos[2] && q.yaw == p.yaw);
    CHECK(q.models.size() == 2 && q.models[0].j.size() == 40 && q.models[1].file == 0x21 && q.models[1].brk == 12.5f);
    CHECK(q.trail == 20 && q.trail_idx == 5 && q.trail_color == 2 && q.trail_pts.size() == kTrailPts && trail_ok(q));
    CHECK(q.chain == 12 && q.rope_pts.size() == 150 && q.rope_width == 1.5f);

    // every shorter input refused, and nothing read past it
    for (size_t n = 0; n < bytes.size(); n++) {
        std::string cut = bytes.substr(0, n);
        Pose r;
        CHECK(!unpack((const uint8_t*)cut.data(), cut.size(), r));
    }
    // the size field larger than the data: refused
    {
        std::string b = bytes;
        const uint32_t big = (uint32_t)b.size() + 1;
        memcpy(&b[0], &big, 4);
        Pose r;
        CHECK(!unpack((const uint8_t*)b.data(), b.size(), r));
    }

    // #3: more rope points than a rope line holds (200), or a chain over 300
    {
        Pose a = sample();
        a.rope_pts.assign(3 * 201, 1);
        CHECK(!round_trip(a, q));
        a.rope_pts.assign(3 * 200, 1);
        CHECK(round_trip(a, q));
        a.chain = 301;
        CHECK(!round_trip(a, q));
    }
    // #12: a float that isn't finite, anywhere the game would use it
    const float bad[] = {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity()};
    for (float f : bad) {
        Pose a = sample();
        a.pos[1] = f;
        CHECK(!round_trip(a, q));
        a = sample(), a.rope_width = f;
        CHECK(!round_trip(a, q));
        a = sample(), a.models[1].brk = f;
        CHECK(!round_trip(a, q));
        a = sample(), a.trail_top = f;  // (the trail dropped, the pose kept)
        CHECK(round_trip(a, q) && q.trail == 0 && q.trail_pts.empty());
    }
    // #8: the sword trail's fields outside the game's ranges: the trail dropped, the pose kept. Review pose F1: the index
    // is 10 x the swing's frame (0x95 for a jump cut's landing) into a 0x300-entry buffer, the count at most 58
    {
        const int32_t idx[] = {-1, kTrailIdxMax, 1 << 30};
        for (int32_t v : idx) {
            Pose a = sample();
            a.trail_idx = v;
            CHECK(round_trip(a, q) && q.trail == 0 && !trail_ok(q) && q.models.size() == 2);
        }
        const int32_t real_idx[] = {0, 61, 0x95, 300, kTrailIdxMax - 1};  // (a slash past frame 6, a jump cut's landing)
        for (int32_t v : real_idx) {
            Pose a = sample();
            a.trail_idx = v;
            CHECK(round_trip(a, q) && q.trail == 20 && q.trail_idx == v && trail_ok(q));
        }
        Pose a = sample();
        a.trail = kTrailCountMax + 1;  // (draw would read point 60, past the 60 of each)
        CHECK(round_trip(a, q) && q.trail == 0);
        a = sample(), a.trail = 60;
        CHECK(round_trip(a, q) && q.trail == 0);
        a = sample(), a.trail_color = kTrailColors;
        CHECK(round_trip(a, q) && q.trail == 0);
        a = sample(), a.trail_idx = kTrailIdxMax - 1, a.trail = kTrailCountMax, a.trail_color = kTrailColors - 1;
        CHECK(round_trip(a, q) && trail_ok(q));
    }
    // a puppet's held copies past kMaxHeldPerPuppet: one it does not hold now goes, a copy not made
    // first, then the one wanted least lately; never one in its pose
    {
        Pose now = sample();  // (holds file 0x21)
        std::vector<Held> held;
        for (int h = 0; h < kMaxHeldPerPuppet; h++) held.push_back({(uint16_t)(0x20 + h), 100u + h, 200u + h, 50u - h});
        CHECK(held_to_free(held, now) == kMaxHeldPerPuppet - 1);  // (the least lately wanted)
        held[3].model = 0, held[3].heap = 0;
        CHECK(held_to_free(held, now) == 3);  // (not made)
        held[1].model = 0, held[1].used = 0;
        CHECK(held_to_free(held, now) == 3);  // (file 0x21: held now)
        now.models.clear();
        CHECK(held_to_free(held, now) == 1);
        for (int h = 0; h < kMaxHeldPerPuppet; h++) {
            Model m;
            m.k = kHeld, m.file = held[h].file;
            now.models.push_back(m);
        }
        CHECK(held_to_free(held, now) == -1);  // (all held now: none goes)
        now.models[2].k = 0;  // (Link's own model k 0 is not a held one)
        CHECK(held_to_free(held, now) == 2);
        CHECK(held_to_free({}, now) == -1);
    }
    // more models than a pose may have
    {
        Pose a = sample();
        a.models.resize(kMaxPoseModels + 1);
        for (int i = 0; i < kMaxPoseModels + 1; i++) a.models[i].k = (uint8_t)i, a.models[i].file = 0;  // (each once)
        CHECK(!round_trip(a, q));
        a.models.resize(kMaxPoseModels);
        CHECK(round_trip(a, q));
    }
    // on the sea (kOnSea): his height above his own waves goes with it, and back; refused when it is cut off, not finite
    // or past kSeaDyMax; a pose off the sea has none
    {
        Pose a = sample();
        a.flags |= kOnSea, a.sea_dy = -35.5f;
        std::string b;
        CHECK(round_trip(a, q, &b) && (q.flags & kOnSea) && q.sea_dy == -35.5f && b.size() == bytes.size() + 4);
        for (size_t n = bytes.size(); n < b.size(); n++) {
            std::string cut = b.substr(0, n);
            const uint32_t size = (uint32_t)n;
            memcpy(&cut[0], &size, 4);  // (its size field says so too)
            Pose r;
            CHECK(!unpack((const uint8_t*)cut.data(), cut.size(), r));
        }
        for (float f : bad) {
            a.sea_dy = f;
            CHECK(!round_trip(a, q));
        }
        a.sea_dy = kSeaDyMax + 1;
        CHECK(!round_trip(a, q));
        a.sea_dy = -kSeaDyMax;
        CHECK(round_trip(a, q) && q.sea_dy == -kSeaDyMax);
        a = sample(), a.sea_dy = 50;  // (not on the sea: not sent)
        CHECK(round_trip(a, q, &b) && q.sea_dy == 0 && b == bytes);
    }
    // a blend on the sea: sea_dy between the two; one end off the sea: b's
    {
        Pose a = sample(), b = sample(), out;
        a.flags |= kOnSea, b.flags |= kOnSea, a.sea_dy = -10, b.sea_dy = 30;
        blend(a, b, 0.25f, out);
        CHECK(out.sea_dy == 0 && (out.flags & kOnSea));
        a.flags &= ~kOnSea;
        blend(a, b, 0.25f, out);
        CHECK(out.sea_dy == 30);
    }
    // security review POSE-2: a model twice (Link's by k, a held one by file) is refused: entered twice in one draw, its
    // packet links to itself and the draw never ends
    {
        Pose a = sample();
        a.models.push_back(a.models[0]);  // Link's model 0 again
        CHECK(!round_trip(a, q));
        a = sample(), a.models.push_back(a.models[1]);  // the same held file again
        CHECK(!round_trip(a, q));
        a = sample(), a.models.push_back(a.models[1]), a.models.back().file = 0x22;  // another held file: fine
        CHECK(round_trip(a, q) && q.models.size() == 3);
        a = sample(), a.models.push_back(a.models[0]), a.models.back().k = 1;  // Link's model 1: fine
        CHECK(round_trip(a, q));
    }
    // security review POSE-4: a place far outside the world is refused (two of them blended, or carried on, would overflow
    // to infinity: puppet matrices, a hookshot actor, sounds and the voice at it)
    {
        const float far[] = {3e38f, -3e38f, kMaxPlace * 1.01f, -kMaxPlace * 1.01f};
        for (int axis = 0; axis < 3; axis++)
            for (float f : far) {
                Pose a = sample();
                a.pos[axis] = f;
                CHECK(!round_trip(a, q));
            }
        Pose a = sample(), b = sample(), out;
        a.pos[0] = -350000, a.pos[1] = -kMaxPlace, b.pos[0] = 350000, b.pos[1] = kMaxPlace;  // (the chart's corners, as high as may be)
        CHECK(round_trip(a, q) && round_trip(b, q));
        for (float t : {0.f, 0.5f, 1.f, 1 + 250.f})  // (pose_at carries on for at most 250 ms past the last of two 1 ms apart)
            for (int i = 0; i < 3; i++) {
                blend(a, b, t, out);
                CHECK(std::isfinite(out.pos[i]));
            }
    }
    // blend of a pose with itself is itself
    {
        Pose out;
        blend(p, p, 0.5f, out);
        CHECK(out.pos[0] == p.pos[0] && out.models[0].j[3].t[1] == p.models[0].j[3].t[1]);
    }
    std::puts("coop_pose_test: ok");
    return 0;
}
