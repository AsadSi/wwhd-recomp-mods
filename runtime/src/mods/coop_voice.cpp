// Online co-op's proximity voice chat (coop_voice.h).
//
// A frame is 320 samples (20 ms at 16 kHz): {s16 first sample, u8 step index} and 160 bytes of 4-bit IMA ADPCM codes
// (the standard tables), two to a byte, low nibble first. Each frame starts its own predictor from its header, so a
// lost one costs only itself.
#include "coop_voice.h"
#include "coop_voice_codec.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <mutex>
#include <cstring>
#include <string>

#include "coop_mic.h"
#include "coop_net.h"
#include "coop_sync.h"
#include "mods.h"
#include "../sfx.h"

namespace mods::coop::voice {
namespace {

constexpr int kGateHold = 15;          // frames the gate stays open after the last loud one (300 ms)
constexpr double kGateLevel = 600;     // RMS of a frame (of 32767) that opens it

bool g_open = false;
int g_hold = 0;
std::string g_status = "Voice chat: off";
std::mutex g_status_mu;  // g_status: written on the game thread, read by the menu
void set_status(std::string s) {
    std::lock_guard<std::mutex> lk(g_status_mu);
    g_status = std::move(s);
}
int16_t g_rec[kFrame];
int g_rec_n = 0;

}  // namespace

void step(bool on, bool live) {
    static std::string failed;  // (not tried again while the setting stays on)
    if (!on || net::role() == net::Role::kOff) {
        if (g_open) mic::close(), g_open = false;
        failed.clear(), set_status("Voice chat: off");
        return;
    }
    // a frame recorded: through the gate, out while someone speaks
    const auto frame = [&] {
        double rms = 0;
        for (const int16_t s : g_rec) rms += (double)s * s;
        g_hold = std::sqrt(rms / kFrame) > kGateLevel ? kGateHold : std::max(0, g_hold - 1);
        if (g_hold && live) net::add_state(sync::kVoice, codec::encode(g_rec));
    };
    // test aid: WWHD_COOP_VOICE_TONE=1, a tone in place of the microphone (440 Hz, a second in every three)
    if (static const bool tone = getenv("WWHD_COOP_VOICE_TONE"); tone) {
        static const uint32_t t0 = net::now_ms();
        static uint64_t made = 0;
        for (const uint64_t due = (uint64_t)(net::now_ms() - t0) * mic::kRate / 1000; made + kFrame <= due; made += kFrame) {
            for (int i = 0; i < kFrame; i++)
                g_rec[i] = (made + i) / mic::kRate % 3 ? 0 : (int16_t)(8000 * std::sin(2 * M_PI * 440 * (double)(made + i) / mic::kRate));
            frame();
        }
        set_status("Voice chat: a test tone");
        return;
    }
    if (!g_open && failed.empty()) {
        std::string why;
        if (mic::open(why)) g_open = true, set_status("Voice chat: on"), trace("coop: voice chat on");
        else failed = why, set_status("Microphone: " + why), trace("coop: voice chat: %s", why.c_str());
    }
    if (!g_open) return;
    int16_t got[kFrame];
    for (size_t n; (n = mic::take(got, kFrame - g_rec_n)) > 0;) {
        memcpy(g_rec + g_rec_n, got, n * sizeof(int16_t));
        if ((g_rec_n += (int)n) < kFrame) continue;
        g_rec_n = 0;
        frame();
    }
}

int received(int from, const uint8_t* d, size_t n, const float* at) {
    if (!at) return 0;
    int16_t pcm[kFrame];
    int played = 0;
    for (size_t o = 0; o + kFrameBytes <= n; o += kFrameBytes, played++) {
        codec::decode(d + o, pcm);
        sfx::stream(from, pcm, kFrame, mic::kRate, at[0], at[1] + 80, at[2]);  // (at his head)
    }
    return played;
}

std::string status() {
    std::lock_guard<std::mutex> lk(g_status_mu);
    return g_status;
}

}  // namespace mods::coop::voice
