// Online co-op's link layer (runtime/src/mods/coop_net.cpp) without the game: datagrams handed in as poll() takes them,
// the control packets it would send read back. Audit 2026-11-27 items #5 (a message over the MTU), #6 (the menu's
// copies), #10 (who may refuse a guest) and #12 (item numbers from peers), and the earlier direction and id rules.
#include <atomic>
#include <chrono>
#include <string>
#include <thread>
#ifndef _WIN32
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include "coop_wire.h"
#include "mods/coop_item_ids.h"
#include "mods/coop_sync.h"

using namespace coop_test;
namespace testing = net::testing;

static constexpr uint16_t kGuestA = 40101, kGuestB = 40102, kStranger = 40199;

// a host with guest A joined (as player 1)
static void host_with_guest(Recorder& h, const std::string& name = "A") {
    std::string why;
    CHECK(net::start(net::Role::kHost, "", 0, "Host", 0, why));
    feed(local(kGuestA), control(0, 1, {{net::kHello, 0, hello_body(name)}}), h);
    CHECK(testing::link_on(1));
    CHECK(net::connected(1));
}

static void names() {
    CHECK(net::cap_name("short") == "short");
    CHECK(net::cap_name(std::string(40, 'x')) == std::string(32, 'x'));
    // 31 ASCII bytes then a 2-byte character across the 32-byte cut: the character is left out whole
    const std::string s = std::string(31, 'a') + "\xC3\xA6" + "b";
    CHECK(net::cap_name(s) == std::string(31, 'a'));
    // a 3-byte character ending exactly at 32: kept
    const std::string t = std::string(29, 'a') + "\xE2\x82\xAC" + "zz";
    CHECK(net::cap_name(t) == std::string(29, 'a') + "\xE2\x82\xAC");

    Recorder h;
    host_with_guest(h, std::string(8000, 'N'));  // (a hello's name of 8 KB, as the audit's scenario)
    CHECK(net::name(1).size() == net::kMaxName);
    std::string why;
    CHECK(net::start(net::Role::kHost, "", 0, std::string(100, 'H'), 0, why));
    CHECK(net::name(0).size() == net::kMaxName);
    net::stop(nullptr);
}

static void mtu() {
    Recorder h;
    host_with_guest(h);
    // the welcome (1) and the host's own "joined" (2) are queued; acked, the queue is empty
    feed(local(kGuestA), testing::head(0, 0, 2), h);
    CHECK(testing::queued(1) == 0);
    // a body bigger than a packet still goes, first in the queue, alone
    CHECK(net::send(1, net::kProgress, std::string(5000, 'p')));  // 3
    CHECK(net::send(1, net::kProgress, std::string(500, 'q')));   // 4
    CHECK(testing::control_packet(1).size() == testing::head_size() + 4 + 4 + 5000);
    // acked, the next goes
    feed(local(kGuestA), testing::head(0, 0, 3), h);
    CHECK(testing::queued(1) == 1);
    CHECK(testing::control_packet(1).size() == testing::head_size() + 4 + 4 + 500);
    // over kMaxBody: refused, nothing queued (and no id used)
    CHECK(!net::send(1, net::kProgress, std::string(net::kMaxBody + 1, 'x')));
    CHECK(testing::queued(1) == 1);
    CHECK(net::send(1, net::kProgress, std::string(net::kMaxBody, 'x')));  // 5
    feed(local(kGuestA), testing::head(0, 0, 5), h);
    CHECK(testing::queued(1) == 0);
    // 27 sounds of 44 bytes (the audit's normal-play case): over 1200, still sent
    CHECK(net::send(1, net::kSound, std::string(27 * 44, 's')));  // 6
    CHECK(testing::control_packet(1).size() > 1200);
    net::stop(nullptr);
}

static void refusal() {
    Recorder h;
    std::string why;
    // a guest of the host at 127.0.0.1:40150
    CHECK(net::start(net::Role::kGuest, "127.0.0.1", 40150, "G", 1, why));
    const std::string refuse = testing::head(0xFE, 0, 0) + "Go away";
    feed(local(kStranger), refuse, h);  // anyone else: ignored
    CHECK(testing::left_why().empty());
    feed(local(40150), refuse, h);  // the host: taken
    CHECK(testing::left_why() == "Go away");
    net::stop(nullptr);

    // a host takes no refusal at all
    host_with_guest(h);
    feed(local(kGuestA), refuse, h);
    CHECK(testing::left_why().empty());
    CHECK(testing::link_on(1));
    net::stop(nullptr);
}

static void directions() {
    std::string why;
    {  // a guest's welcome to the host is not taken; its "left" for another player neither
        Recorder h;
        host_with_guest(h);
        feed(local(kGuestB), control(0, 1, {{net::kHello, 0, hello_body("B")}}), h);
        CHECK(testing::link_on(2));
        feed(local(kGuestA), control(0, 2, {{net::kWelcome, 0, std::string{(char)3, 0}}, {net::kLeft, 0, std::string(1, (char)2)}}), h);
        CHECK(net::my_id() == 0);
        CHECK(testing::link_on(2));
        // a guest's message is from its own link, whatever its origin byte says
        feed(local(kGuestA), control(0, 4, {{net::kDoorAsk, 2, std::string(8, 's')}}), h);
        CHECK(!h.messages.empty() && h.messages.back().first == 1);
        net::stop(nullptr);
    }
    {  // a guest: a welcome id outside 1..3 is not taken; 2 is
        Recorder h;
        CHECK(net::start(net::Role::kGuest, "127.0.0.1", 40150, "G", 1, why));
        feed(local(40150), control(0, 1, {{net::kWelcome, 0, std::string{(char)200, 0}}}), h);
        CHECK(net::my_id() == 0);
        feed(local(40150), control(0, 2, {{net::kWelcome, 0, std::string{(char)2, 1}}}), h);
        CHECK(net::my_id() == 2);
        // a joined player's name is capped too
        feed(local(40150), control(0, 3, {{net::kJoined, 0, std::string{(char)1, 0} + std::string(500, 'J')}}), h);
        CHECK(net::name(1).size() == net::kMaxName);
        net::stop(nullptr);
    }
}

// poll() as the game runs it, over real sockets: a guest whose host answers every step never times out (a datagram
// taken a millisecond after poll read its clock once made "heard" later than "now", and the link was lost at once)
static void live_link() {
#ifdef _WIN32
    using sock = SOCKET;
#else
    using sock = int;
#endif
    const sock host = socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in at = local(40160);
    CHECK(bind(host, (const sockaddr*)&at, sizeof at) == 0);
#ifdef _WIN32
    u_long nb = 1;
    ioctlsocket(host, FIONBIO, &nb);
#else
    fcntl(host, F_SETFL, O_NONBLOCK);
#endif
    std::string why;
    Recorder h;
    CHECK(net::start(net::Role::kGuest, "127.0.0.1", 40160, "G", 1, why));
    sockaddr_in guest{};
    bool known = false;
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
    uint32_t ack = 0;
    while (std::chrono::steady_clock::now() < until) {
        net::poll(h);
        CHECK(net::role() == net::Role::kGuest);  // (not stopped: "Connection lost")
        CHECK(h.left_ids.empty());
        char buf[2048];
        sockaddr_in from{};
        socklen_t fl = sizeof from;
        while (recvfrom(host, buf, sizeof buf, 0, (sockaddr*)&from, &fl) > 0) guest = from, known = true, fl = sizeof from;
        if (known) {  // the host's answer: its welcome first, then keep-alives
            const std::string p = ack == 0 ? control(1, 1, {{net::kWelcome, 0, std::string{(char)1, 0}}}) : testing::head(0, 0, 1);
            sendto(host, p.data(), (int)p.size(), 0, (const sockaddr*)&guest, sizeof guest);
            ack = 1;
        }
        std::this_thread::sleep_for(std::chrono::microseconds(300));
    }
    CHECK(known && net::my_id() == 1);
    net::stop(nullptr);
#ifdef _WIN32
    closesocket(host);
#else
    close(host);
#endif
}

// #6: the menu reads status and names on its own thread while the game thread changes them
static void threads() {
    std::atomic<bool> done{false};
    std::thread menu([&] {
        size_t n = 0;
        while (!done) {
            n += net::status().size();
            for (int i = 0; i < net::kMaxPlayers; i++) n += net::name(i).size() + net::connected(i) + net::tunic(i);
            n += net::my_id() + (int)net::role();
        }
        CHECK(n > 0);
    });
    for (int k = 0; k < 200; k++) {
        Recorder h;
        host_with_guest(h, "Guest number " + std::to_string(k));
        net::poll(h);
        net::stop(k & 1 ? "Stopped, with a longer reason than the short one" : nullptr);
    }
    done = true;
    menu.join();
}

static void items() {
    namespace pr = mods::coop::progress;
    CHECK(pr::item_ok(pr::kInventory + 0, 0x20));   // telescope
    CHECK(pr::item_ok(pr::kInventory + 1, 0x78) && pr::item_ok(pr::kInventory + 1, 0x77));  // sail, HD swift sail (SAIL-1)
    CHECK(!pr::item_ok(pr::kInventory + 1, 0x76));
    CHECK(!pr::item_ok(pr::kInventory + 0, 0x21));  // not in the telescope's slot
    CHECK(pr::item_ok(pr::kInventory + 12, 0x36));  // bow with light arrows
    CHECK(pr::item_ok(pr::kInventory + 15, 0x57));  // a fairy in a bottle
    CHECK(!pr::item_ok(pr::kInventory + 15, 0x60));
    CHECK(!pr::item_ok(pr::kInventory + 20, 0xFF));  // emptied (F5: a peer can't take an item)
    CHECK(pr::item_ok(pr::kInventory + 15, 0xFF));   // a bottle: may be empty
    CHECK(pr::item_ok(pr::kSelectEquip, 0xFF));      // no sword (the Forsaken Fortress)
    CHECK(!pr::item_ok(pr::kInventory + 20, 0x00));
    CHECK(pr::item_ok(pr::kSelectEquip, 0x3E));      // master sword, full power
    CHECK(!pr::item_ok(pr::kSelectEquip + 1, 0x38));  // a sword as the shield
    CHECK(pr::item_ok(0x624, 0x00));                  // not an item byte
    for (int v = 0; v < 256; v++) (void)pr::item_ok(pr::kInventory + 7, (uint8_t)v);
}

// security review 2026-11-30 NET-1: a guest's hello taken again (one datagram of 2000 of them) is not a join again: no
// welcome, no "joined" to the others, joined() once
static void one_join() {
    Recorder h;
    host_with_guest(h);
    feed(local(kGuestB), control(0, 1, {{net::kHello, 0, hello_body("B")}}), h);
    CHECK(h.joined_ids.size() == 2);
    const size_t a = testing::queued(1), b = testing::queued(2);
    std::vector<Msg> again;
    for (int i = 0; i < 2000; i++) again.push_back({net::kHello, 0, std::string()});
    feed(local(kGuestA), control(0, 2, again), h);                                // ids 2..2001 on A's link
    feed(local(kGuestB), control(0, 1, {{net::kHello, 0, hello_body("B")}}), h);  // B's hello resent (as it is until acked)
    feed(local(kGuestB), control(0, 2, {{net::kHello, 0, hello_body("B")}}), h);  // and B's next message a hello again
    CHECK(h.joined_ids.size() == 2);
    CHECK(testing::queued(1) == a && testing::queued(2) == b);
    net::stop(nullptr);
}

// NET-3: a hello in a packet whose head has another protocol makes no link (its later packets would be taken with no join)
static void half_open() {
    Recorder h;
    std::string why;
    CHECK(net::start(net::Role::kHost, "", 0, "Host", 0, why));
    std::string p = control(0, 1, {{net::kHello, 0, hello_body("X")}});
    p[4] = 99, p[5] = 0;  // Head.proto
    feed(local(kGuestA), p, h);
    CHECK(!testing::link_on(1) && !net::connected(1));
    feed(local(kGuestA), control(0, 1, {{net::kProgress, 0, std::string(5, 'p')}}), h);
    CHECK(h.messages.empty() && h.joined_ids.empty());
    net::stop(nullptr);
}

// NET-2: what one link may make the host queue is bounded: a guest relaying far more than play makes is dropped (not
// the slower one), a link that never acks is dropped once 4096 messages wait, and at most 128 messages are taken from
// a link in one poll (the rest come again). Sounds and effects past their budget (a guest holding Turbo) are only not
// passed on
static void bounded() {
    {
        Recorder h;
        host_with_guest(h);
        feed(local(kGuestB), control(0, 1, {{net::kHello, 0, hello_body("B")}}), h);
        std::vector<Msg> flood(2000, Msg{net::kEffect, 0, std::string()});
        uint32_t first = 2;
        feed(local(kGuestA), control(0, first, flood), h);
        for (int k = 0; k < 40; k++) {
            first += (uint32_t)std::min<size_t>(128, h.messages.size());
            h.messages.clear();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            feed(local(kGuestA), control(0, first, flood), h);
            feed(local(kGuestB), testing::head(0, 0, 0), h);
        }
        CHECK(testing::link_on(1) && testing::link_on(2));  // (A sent 5000+ effects: kept, B not flooded)
        CHECK(testing::queued(2) < 2048);
        net::stop(nullptr);
    }
    {
        Recorder h;
        host_with_guest(h);
        feed(local(kGuestB), control(0, 1, {{net::kHello, 0, hello_body("B")}}), h);
        std::vector<Msg> flood(2000, Msg{net::kProgress, 0, std::string(5, 'p')});
        uint32_t first = 2;
        feed(local(kGuestA), control(0, first, flood), h);
        CHECK(h.messages.size() <= 128);
        for (int k = 0; k < 400 && testing::link_on(1); k++) {
            first += (uint32_t)std::min<size_t>(128, h.messages.size());  // (the next not taken yet)
            h.messages.clear();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));  // (another poll's clock)
            feed(local(kGuestA), control(0, first, flood), h);
            feed(local(kGuestB), testing::head(0, 0, 0), h);  // B keeps its link, acks nothing
            CHECK(testing::queued(2) <= 2048 + 128 + 8);
        }
        CHECK(!testing::link_on(1) && testing::link_on(2));
        net::stop(nullptr);
    }
    {
        Recorder h;
        host_with_guest(h);
        int sent = 0;
        for (int k = 0; k < 5000; k++) sent += net::send(1, net::kProgress, "p");
        CHECK(sent < 4096 && testing::queued(1) <= 4096);
        net::poll(h);
        CHECK(!testing::link_on(1) && h.left_ids == std::vector<int>{1});
        net::stop(nullptr);
    }
}

// a guest sending at a normal rate stays on while another guest's link is far behind (that one is the
// slow one: it is spared the sounds and effects passed on, still sent the rest, and dropped only when its queue is full)
static void slow_receiver() {
    Recorder h;
    host_with_guest(h);
    feed(local(kGuestB), control(0, 1, {{net::kHello, 0, hello_body("B")}}), h);
    for (int k = 0; k < 2100; k++) CHECK(net::send(2, net::kProgress, "p"));  // (the host's own traffic: B acks none)
    const size_t b = testing::queued(2);
    CHECK(b >= 2048);
    feed(local(kGuestA), control(0, 2, {{net::kSound, 0, std::string(44, 's')}, {net::kEffect, 0, std::string(8, 'e')}, {net::kProgress, 0, std::string(5, 'p')}}), h);
    CHECK(testing::link_on(1) && testing::link_on(2));
    CHECK(h.messages.size() == 3);
    CHECK(testing::queued(2) == b + 1);  // (the progress only)
    net::stop(nullptr);
}

// from a spoofed address, a refusal after the welcome does not end the session, and an ack of a message
// never sent does not empty the link's queue
static void spoofed() {
    {
        Recorder h;
        std::string why;
        CHECK(net::start(net::Role::kGuest, "127.0.0.1", 40150, "G", 1, why));
        feed(local(40150), control(0, 1, {{net::kWelcome, 0, std::string{(char)1, 0}}}), h);
        CHECK(net::my_id() == 1);
        feed(local(40150), testing::head(0xFE, 0, 0) + "Go away", h);
        CHECK(testing::left_why().empty());
        net::stop(nullptr);
    }
    {
        Recorder h;
        host_with_guest(h);
        CHECK(testing::queued(1) == 2);  // (the welcome, the host's "joined")
        feed(local(kGuestA), testing::head(0, 0, 0xFFFFFFFFu), h);
        feed(local(kGuestA), testing::head(0, 0, 3), h);
        CHECK(testing::queued(1) == 2);
        feed(local(kGuestA), testing::head(0, 0, 2), h);
        CHECK(testing::queued(1) == 0);
        net::stop(nullptr);
    }
}

// NET-5: a goodbye counts only with the link's number from the welcome (one from a spoofed address has not seen it)
static std::string bye(uint32_t t) { return testing::head(0, 0, 0) + std::string("\0\0\0\0", 4) + (char)net::kBye + std::string((const char*)&t, 4); }
static void goodbye() {
    {
        Recorder h;
        host_with_guest(h);
        const uint32_t t = testing::token(1);
        CHECK(t != 0);
        feed(local(kGuestA), testing::head(0, 0, 0) + std::string("\0\0\0\0", 4) + (char)net::kBye, h);  // (no number)
        feed(local(kGuestA), bye(t + 1), h);
        CHECK(testing::link_on(1));
        feed(local(kGuestA), bye(t), h);
        CHECK(!testing::link_on(1) && h.left_ids == std::vector<int>{1});
        net::stop(nullptr);
    }
    {  // a guest: the host's goodbye with the number it was welcomed with
        Recorder h;
        std::string why;
        CHECK(net::start(net::Role::kGuest, "127.0.0.1", 40150, "G", 1, why));
        std::string w{(char)2, 1};
        const uint32_t t = 0x12345678;
        w.append((const char*)&t, 4);
        feed(local(40150), control(0, 1, {{net::kWelcome, 0, w}}), h);
        CHECK(net::my_id() == 2);
        feed(local(40150), bye(t ^ 1), h);
        CHECK(testing::left_why().empty());
        feed(local(40150), bye(t), h);
        CHECK(testing::left_why() == "Host left");
        net::stop(nullptr);
    }
}

// a guest the host drops by a rule is told why (a goodbye with its link's number and the reason), and a
// guest shows that reason
static void told_why() {
#ifdef _WIN32
    using sock = SOCKET;
#else
    using sock = int;
#endif
    // (guest A at a port of its own, to read what the host sends it: a free one, as other tests may run at the same time)
    const sock a = socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in at = local(0);
    CHECK(bind(a, (const sockaddr*)&at, sizeof at) == 0);
    socklen_t al = sizeof at;
    CHECK(getsockname(a, (sockaddr*)&at, &al) == 0);
#ifdef _WIN32
    u_long nb = 1;
    ioctlsocket(a, FIONBIO, &nb);
#else
    fcntl(a, F_SETFL, O_NONBLOCK);
#endif
    {
        Recorder h;
        std::string why;
        CHECK(net::start(net::Role::kHost, "", 0, "Host", 0, why));
        feed(local(ntohs(at.sin_port)), control(0, 1, {{net::kHello, 0, hello_body("A")}}), h);
        CHECK(testing::link_on(1));
        const uint32_t t = testing::token(1);
        for (int k = 0; k < 5000; k++) net::send(1, net::kProgress, "p");
        net::poll(h);
        CHECK(!testing::link_on(1));
        // (the host's earlier control packets come first: the goodbye is looked for among them)
        const std::string want = std::string("\0\0\0\0", 4) + (char)net::kBye + std::string((const char*)&t, 4) + "too far behind";
        char buf[8192];
        bool told = false;
        for (int k = 0; k < 200 && !told; k++) {
            const int n = (int)recvfrom(a, buf, sizeof buf, 0, nullptr, nullptr);
            if (n < 0) std::this_thread::sleep_for(std::chrono::milliseconds(5));
            else told = n == (int)(testing::head_size() + want.size()) && std::string(buf + testing::head_size(), want.size()) == want;
        }
        CHECK(told);
        net::stop(nullptr);
    }
#ifdef _WIN32
    closesocket(a);
#else
    close(a);
#endif
    {
        Recorder h;
        std::string why;
        CHECK(net::start(net::Role::kGuest, "127.0.0.1", 40150, "G", 1, why));
        std::string w{(char)1, 1};
        const uint32_t t = 0x2468ACE1;
        w.append((const char*)&t, 4);
        feed(local(40150), control(0, 1, {{net::kWelcome, 0, w}}), h);
        feed(local(40150), bye(t) + "too far behind", h);
        CHECK(testing::left_why() == "The host dropped you: too far behind");
        net::stop(nullptr);
    }
}

// F4: a guest's cannon shots, boat shots and bombs are taken a few a second (each makes an actor in every game)
static void shots() {
    Recorder h;
    host_with_guest(h);
    feed(local(kGuestB), control(0, 1, {{net::kHello, 0, hello_body("B")}}), h);
    const size_t b = testing::queued(2);
    std::vector<Msg> flood(100, Msg{net::kBombed, 0, std::string(21, 'b')});
    for (int i = 0; i < 100; i++) flood.push_back({net::kFired, 0, std::string(23, 'f')});
    feed(local(kGuestA), control(0, 2, flood), h);
    CHECK(h.messages.size() <= 12);           // (6 of each at once)
    CHECK(testing::queued(2) - b <= 12);      // nor relayed more
    net::stop(nullptr);
}

// DOOR-1: a guest's second door soon after its first is asked, not dropped (the guest asks once and waits); only a
// change to an ask still waiting is limited
void door_asks() {
    namespace sy = mods::coop::sync;
    std::deque<sy::DoorAsk> q;
    uint32_t made = 0;
    CHECK(sy::door_ask_take(q, 1, "A", 1000, made) && q.size() == 1);
    q.pop_front();                                                   // answered (No)
    CHECK(sy::door_ask_take(q, 1, "B", 2500, made) && q.size() == 1 && q.front().stage == "B");  // 1.5 s on: asked
    CHECK(sy::door_ask_take(q, 1, "B", 2600, made) && q.size() == 1 && q.front().no == made);    // the same: kept
    CHECK(!sy::door_ask_take(q, 1, "C", 3000, made) && q.front().stage == "B");                  // changed too soon: refused
    CHECK(sy::door_ask_take(q, 2, "C", 3000, made) && q.size() == 2);                             // another guest
    CHECK(sy::door_ask_take(q, 1, "C", 7600, made) && q.size() == 2 && q.front().stage == "C");   // 5 s on: the newest
}

// SPAWN-1: past 16 kSpawn a step, the rest wait in order (a kKill after a held-back kSpawn waits with it)
void world_steps() {
    namespace sy = mods::coop::sync;
    namespace nt = mods::coop::net;
    std::vector<sy::WorldMsg> held;
    CHECK(sy::world_step_end(held, 16) == 0);
    for (int k = 0; k < 20; k++) held.push_back({0, nt::kSpawn, std::string(1, (char)k)});
    held.insert(held.begin() + 3, {0, nt::kFired, ""});
    held.push_back({0, nt::kKill, std::string(1, (char)18)});
    CHECK(sy::world_step_end(held, 16) == 17);  // the 16 spawns and the shot among them; the 17th spawn on wait
    CHECK(held[17].type == nt::kSpawn && held.back().type == nt::kKill);
    held.erase(held.begin(), held.begin() + 17);
    CHECK(sy::world_step_end(held, 16) == held.size());  // next step: the rest, the kill after its spawn
}

int main() {
    names();
    shots();
    goodbye();
    bounded();
    slow_receiver();
    spoofed();
    told_why();
    half_open();
    one_join();
    mtu();
    refusal();
    directions();
    threads();
    live_link();
    items();
    door_asks();
    world_steps();
    std::puts("coop_net_test: ok");
    return 0;
}
