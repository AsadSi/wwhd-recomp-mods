// A pose's bytes (coop_pose.h): pack, unpack and blend. No game here, so the tests (runtime/tools/coop_pose_test.cpp,
// coop_fuzz_test.cpp) build it alone. A pose comes from another player's game: unpack checks everything that goes into
// ours as it is (counts, floats, the sword trail's fields).
#include "coop_pose.h"

#include <cmath>
#include <cstring>

namespace mods::coop {

void pack(const Pose& p, std::string& out) {
    auto put_bytes = [&](const void* v, size_t n) { out.append((const char*)v, n); };
    const size_t start = out.size();
    uint32_t size = 0;
    put_bytes(&size, 4);  // filled in below
    put_bytes(p.stage, 8), put_bytes(&p.room, 1), put_bytes(&p.flags, 1), put_bytes(p.pos, 12), put_bytes(&p.yaw, 2);
    put_bytes(&p.proc, 2), put_bytes(&p.equip, 2);
    const uint8_t nm = (uint8_t)p.models.size();
    put_bytes(&nm, 1);
    for (const Model& m : p.models) {
        const uint8_t nj = (uint8_t)m.j.size();
        put_bytes(&m.k, 1), put_bytes(&m.shown, 4), put_bytes(&nj, 1);
        if (m.k == kHeld) put_bytes(&m.file, 2), put_bytes(&m.diff, 4), put_bytes(&m.brk, 4);
        for (const Joint& j : m.j) put_bytes(j.q, 8), put_bytes(j.t, 6), put_bytes(&j.s, 1);
    }
    put_bytes(&p.trail, 4);
    if (p.trail > 0) {
        put_bytes(&p.trail_idx, 4), put_bytes(&p.trail_color, 4), put_bytes(&p.trail_top, 4);
        put_bytes(p.trail_pts.data(), 2 * p.trail_pts.size());
    }
    put_bytes(&p.chain, 2);
    if (p.chain) put_bytes(p.chain_root, 6), put_bytes(p.chain_angle, 4);
    const uint8_t nr = (uint8_t)(p.rope_pts.size() / 3);
    put_bytes(&nr, 1);
    if (nr) put_bytes(&p.rope_width, 4), put_bytes(p.rope_pts.data(), 6 * nr);
    if (p.flags & kOnSea) put_bytes(&p.sea_dy, 4);
    size = (uint32_t)(out.size() - start);
    memcpy(&out[start], &size, 4);
}

bool trail_ok(const Pose& p) {
    // (only the count and colour are read by the trail's draw; the index is read only by copySwBlur, which a puppet's
    // trail never runs, and is kept within the buffer it indexes all the same)
    return p.trail > 0 && p.trail <= kTrailCountMax && p.trail_idx >= 0 && p.trail_idx < kTrailIdxMax && p.trail_color >= 0 &&
           p.trail_color < kTrailColors && std::isfinite(p.trail_top) && p.trail_pts.size() == kTrailPts;
}

int held_to_free(const std::vector<Held>& held, const Pose& now) {
    int best = -1;
    for (size_t h = 0; h < held.size(); h++) {
        bool holds = false;
        for (const Model& m : now.models) holds |= m.k == kHeld && m.file == held[h].file;
        if (holds) continue;
        // (a copy not made before one made, then the older want)
        if (best < 0 || (!held[h].model && held[best].model) ||
            (!held[h].model == !held[best].model && held[h].used < held[best].used))
            best = (int)h;
    }
    return best;
}

bool unpack(const uint8_t* d, size_t n, Pose& p, size_t* used) {
    size_t o = 0;
    auto get = [&](void* v, size_t k) {
        if (o + k > n) return false;
        memcpy(v, d + o, k), o += k;
        return true;
    };
    uint32_t size = 0;
    if (!get(&size, 4) || size > n || size < 35) return false;
    n = size;
    uint8_t nm = 0;
    if (!get(p.stage, 8) || !get(&p.room, 1) || !get(&p.flags, 1) || !get(p.pos, 12) || !get(&p.yaw, 2) ||
        !get(&p.proc, 2) || !get(&p.equip, 2) || !get(&nm, 1))
        return false;
    // (finite and in the world: the sea chart is +-350000; a blend or the late carry-on of two far apart stays finite)
    for (const float v : p.pos) if (!(std::fabs(v) <= kMaxPlace)) return false;
    if (nm > kMaxPoseModels) return false;
    p.models.resize(nm);
    for (Model& m : p.models) {
        uint8_t nj = 0;
        if (!get(&m.k, 1) || !get(&m.shown, 4) || !get(&nj, 1)) return false;
        if (m.k == kHeld && (!get(&m.file, 2) || !get(&m.diff, 4) || !get(&m.brk, 4))) return false;
        if (m.k == kHeld && !(std::isfinite(m.brk) && m.brk < 100000)) return false;  // (a frame, or -1: none)
        m.j.resize(nj);
        for (Joint& j : m.j)
            if (!get(j.q, 8) || !get(j.t, 6) || !get(&j.s, 1)) return false;
    }
    // each model once (Link's by k, held ones by file): one entered twice in a draw links its packet to itself, and the
    // draw never ends (the sender's own take() has each once)
    for (size_t a = 0; a < p.models.size(); a++)
        for (size_t b = a + 1; b < p.models.size(); b++)
            if (p.models[a].k == p.models[b].k && (p.models[a].k != kHeld || p.models[a].file == p.models[b].file)) return false;
    if (!get(&p.trail, 4)) return false;
    p.trail_pts.clear();
    if (p.trail > 0) {
        p.trail_pts.resize(kTrailPts);
        if (!get(&p.trail_idx, 4) || !get(&p.trail_color, 4) || !get(&p.trail_top, 4) || !get(p.trail_pts.data(), 2 * kTrailPts)) return false;
        if (!trail_ok(p)) p.trail = 0, p.trail_pts.clear();  // (they go into the game's own trail struct: drawn without it)
    }
    uint8_t nr = 0;
    if (!get(&p.chain, 2) || (p.chain && (!get(p.chain_root, 6) || !get(p.chain_angle, 4))) || !get(&nr, 1)) return false;
    if (p.chain > 300 || nr > 200) return false;  // the sender's own caps; a rope line is made for 200 points (make_rope)
    p.rope_pts.resize(3 * nr);
    if (nr && (!get(&p.rope_width, 4) || !get(p.rope_pts.data(), 6 * nr))) return false;
    if (nr && !std::isfinite(p.rope_width)) return false;
    p.sea_dy = 0;
    if ((p.flags & kOnSea) && (!get(&p.sea_dy, 4) || !std::isfinite(p.sea_dy) || std::fabs(p.sea_dy) > kSeaDyMax)) return false;
    if (used) *used = size;
    return o == size;
}

void blend(const Pose& a, const Pose& b, float t, Pose& out) {
    out = b;
    for (int i = 0; i < 3; i++) out.pos[i] = a.pos[i] + (b.pos[i] - a.pos[i]) * t;
    out.yaw = (int16_t)(a.yaw + (int16_t)(b.yaw - a.yaw) * t);
    if (a.flags & b.flags & kOnSea) out.sea_dy = a.sea_dy + (b.sea_dy - a.sea_dy) * t;
    for (Model& m : out.models)
        for (const Model& n : a.models) {
            if (n.k != m.k || n.file != m.file || n.j.size() != m.j.size()) continue;
            for (size_t i = 0; i < m.j.size(); i++) {
                const Joint &x = n.j[i], &y = m.j[i];
                const int dot = x.q[0] * y.q[0] + x.q[1] * y.q[1] + x.q[2] * y.q[2] + x.q[3] * y.q[3], sign = dot < 0 ? -1 : 1;
                Joint& o = m.j[i];
                for (int e = 0; e < 4; e++) o.q[e] = (int16_t)std::lround(sign * x.q[e] + (y.q[e] - sign * x.q[e]) * t);  // (put() normalises)
                for (int e = 0; e < 3; e++) o.t[e] = (int16_t)std::lround(x.t[e] + (y.t[e] - x.t[e]) * t);
                o.s = (uint8_t)std::lround(x.s + (y.s - x.s) * t);
            }
            break;
        }
}

}  // namespace mods::coop
