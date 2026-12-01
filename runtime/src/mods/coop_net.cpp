// Online co-op over UDP (coop_net.h).
//
// A link is one other game this one talks to: the guest has one (the host), the host one a guest. Every packet starts
// with a Head: the protocol, the newest reliable message taken in order from that link (ack), and this game's clock
// with an echo of the other's, for the ping. Kind 0 carries the reliable messages not yet acked (each resent at every
// tick until it is); other kinds are a player's newest state, which the host passes on to the other guests as it comes.
// A game the host does not know becomes a link only by a valid hello as its first message.
#include "coop_net.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <random>

#include "../build_info.h"
#include "coop_guard.h"
#include "coop_net_testing.h"
#include "mods.h"

#ifdef _WIN32
using socket_t = SOCKET;
static constexpr socket_t kNoSocket = INVALID_SOCKET;
static void close_socket(socket_t s) { closesocket(s); }
#else
using socket_t = int;
static constexpr socket_t kNoSocket = -1;
static void close_socket(socket_t s) { close(s); }
#endif

namespace mods::coop::net {
namespace {

constexpr uint32_t kMagic = 0x4F435757;  // "WWCO"
constexpr uint8_t kControl = 0, kRefuse = 0xFE;
constexpr uint32_t kTick = 33, kKeepAlive = 1000;  // (a tick each game step: 30 Hz)
constexpr size_t kMtu = 1200;
// a link's reliable messages not yet acked, at most (more: it is too far behind, and dropped); the messages taken from
// one link in one poll, at most (the rest are taken when they come again, as they do until acked)
constexpr size_t kMaxOut = 4096, kMaxOutBytes = 1 << 20;
constexpr int kTakeBudget = 128;

#pragma pack(push, 1)
struct Head {
    uint32_t magic;
    uint16_t proto;
    uint8_t kind, origin;    // kind 0: reliable messages; else a state of player `origin`, taken at its time `ot`
    uint32_t ack, t, echo;   // newest message taken in order; this game's clock; the other's last clock seen
    uint16_t held;           // ms since that clock arrived
    uint32_t ot;
};
#pragma pack(pop)

struct Rel { uint32_t id; Msg type; uint8_t origin; std::string body; };
struct Link {
    bool on = false;
    sockaddr_in addr{};
    std::deque<Rel> out;
    uint32_t next = 1, got = 0, sent_got = ~0u, last_ctrl = 0, heard = 0, their_t = 0, their_t_at = 0;
    int ping = -1;
    bool welcomed = false;  // host: its hello taken (once: a later one is not a join again)
    size_t out_bytes = 0;   // the bodies in `out`
    bool overflow = false;  // more queued than kMaxOut / kMaxOutBytes: dropped at the next poll
    uint32_t budget_at = 0; // the poll whose messages `taken` counts (its clock)
    int taken = 0;
    uint32_t token = 0;     // the host's random number for this link (its welcome): a goodbye carries it
    guard::Bucket shots[3]; // kFired, kBoatShot, kBombed taken from it (each makes an actor in every game)
    guard::Bucket relay;    // host: the messages from it that are passed on to the other guests (but sounds, effects)
    guard::Bucket relay_fx; //   and its sounds and effects passed on (each step's: more with Turbo held)
};
struct Player { bool on = false; std::string name; int tunic = 0; };

socket_t g_sock = kNoSocket;
std::atomic<Role> g_role{Role::kOff};  // (atomic: the menu reads them on the render thread)
std::atomic<int> g_me{0};
Link g_link[kMaxPlayers];     // host: [i] guest i; guest: [0] the host
Player g_player[kMaxPlayers];
std::map<uint8_t, std::pair<uint32_t, std::string>> g_states;  // this game's newest, by kind (time, bytes)
uint32_t g_next_tick = 0;
std::string g_status = "Off";
std::string g_my_name;
int g_my_tunic = 0;
std::string g_left_why;  // guest: why the host is gone (reported at the next poll)
// g_status and g_player are written on the game thread and read by the menu on the render thread: writes and the
// other thread's reads go under this
std::mutex g_mu;

void set_status(std::string s) {
    std::lock_guard<std::mutex> lk(g_mu);
    g_status = std::move(s);
}
void set_player(int id, Player p) {
    std::lock_guard<std::mutex> lk(g_mu);
    g_player[id] = std::move(p);
}

void raw(const sockaddr_in& to, const std::string& p) { sendto(g_sock, p.data(), (int)p.size(), 0, (const sockaddr*)&to, sizeof to); }

std::string head(Link& l, uint8_t kind, uint8_t origin, uint32_t ot) {
    const uint32_t now = now_ms();
    Head h{kMagic, (uint16_t)kProto, kind, origin, l.got, now, l.their_t, (uint16_t)std::min<uint32_t>(now - l.their_t_at, 65535), ot};
    return std::string((const char*)&h, sizeof h);
}

// the control packet: the reliable messages not yet acked that fit in kMtu, and always the first of them (one bigger
// than kMtu alone goes as a bigger datagram; else it, and all after it, would never go)
std::string control_packet(Link& l) {
    std::string p = head(l, kControl, (uint8_t)g_me, 0);
    if (!l.out.empty()) {
        p.append((const char*)&l.out.front().id, 4);
        for (const Rel& r : l.out) {
            if (&r != &l.out.front() && p.size() + 4 + r.body.size() > kMtu) break;
            const uint16_t n = (uint16_t)r.body.size();
            p += (char)r.type, p += (char)r.origin, p.append((const char*)&n, 2), p += r.body;
        }
    }
    return p;
}
void control(Link& l) {
    raw(l.addr, control_packet(l));
    l.sent_got = l.got, l.last_ctrl = now_ms();
}

bool queue(Link& l, Msg type, uint8_t origin, const std::string& body) {
    if (body.size() > kMaxBody) {
        mods::trace("coop: message %d of %zu bytes not sent (at most %zu)", (int)type, body.size(), kMaxBody);
        return false;
    }
    if (l.out.size() >= kMaxOut || l.out_bytes + body.size() > kMaxOutBytes) {  // (it does not take what it is sent)
        if (!l.overflow) mods::trace("coop: %zu messages (%zu bytes) not acked: the link is too far behind", l.out.size(), l.out_bytes);
        l.overflow = true;
        return false;
    }
    l.out_bytes += body.size();
    l.out.push_back({l.next++, type, origin, body});
    return true;
}

std::string player_line(int id) {
    std::string b(1, (char)id);
    b += (char)g_player[id].tunic, b += g_player[id].name;
    return b;
}

std::string bye_packet(Link& l, const std::string& why = {}) {
    return head(l, kControl, (uint8_t)g_me, 0) + std::string("\0\0\0\0", 4) + (char)kBye + std::string((const char*)&l.token, 4) + why;
}

void drop(int id, const char* why, Handler& h) {
    if (!g_link[id].on && !g_player[id].on) return;
    // host: a guest dropped by a rule is told why (a goodbye with its link's number and the reason), not left to time out
    Link& l = g_link[id];
    if (g_role == Role::kHost && l.on && l.token && g_sock != kNoSocket && strcmp(why, "Connection lost") && strcmp(why, "left"))
        for (int k = 0; k < 3; k++) raw(l.addr, bye_packet(l, why));
    g_link[id] = Link{};
    { std::lock_guard<std::mutex> lk(g_mu); g_player[id].on = false; }
    mods::trace("coop: player %d (%s) left: %s", id, g_player[id].name.c_str(), why);
    if (g_role == Role::kHost)
        for (Link& l : g_link) if (l.on) queue(l, kLeft, 0, std::string(1, (char)id));
    h.left(id, why);
}

// a hello from a game the host does not know yet: a new link, or a refusal sent straight back
void hello(const sockaddr_in& from, uint16_t head_proto, const uint8_t* d, size_t n, Handler& h) {
    // control body: u32 first id, then {type, origin, u16 len, body}; the hello must be message 1
    uint32_t first;
    std::string no;
    if (n < 8 || (memcpy(&first, d, 4), first != 1) || d[4] != kHello) return;
    uint16_t len;
    memcpy(&len, d + 6, 2);
    const uint8_t* b = d + 8;
    if (8u + len > n || len < 7) return;
    uint16_t proto;
    uint32_t build;
    memcpy(&proto, b, 2), memcpy(&build, b + 2, 4);
    if (head_proto != kProto) proto = head_proto;  // (its packets' own: the hello's alone would let in a link whose packets are not taken)
    int id = 0;
    for (int i = 1; i < kMaxPlayers && !id; i++) if (!g_link[i].on) id = i;
    char t[160];
    if (proto != kProto) snprintf(t, sizeof t, "Different version of co-op: host %d, you %d. Both need the same build.", kProto, proto), no = t;
    else if (build != build_hash()) snprintf(t, sizeof t, "Different build: host %08X, you %08X. Both need the same build.", build_hash(), build), no = t;
    else if (!id) no = "The host's game is full (4 players).";
    if (!no.empty()) {
        Link tmp;
        raw(from, head(tmp, kRefuse, 0, 0) + no);
        mods::trace("coop: refused %s:%d: %s", inet_ntoa(from.sin_addr), ntohs(from.sin_port), no.c_str());
        return;
    }
    Link& l = g_link[id];
    l = Link{}, l.on = true, l.addr = from, l.heard = now_ms();
    // the tunic asked for, or the next one no one wears (green, red, blue, purple)
    int tunic = b[6] % 4;
    for (int k = 0; k < 4; k++, tunic = (b[6] + k) % 4) {
        bool worn = false;
        for (int i = 0; i < kMaxPlayers; i++) worn |= i != id && g_player[i].on && g_player[i].tunic == tunic;
        if (!worn) break;
    }
    set_player(id, {true, cap_name(std::string((const char*)b + 7, len - 7)), tunic});
    (void)h;  // (the hello itself is taken below, as message 1 of the new link)
}

void take(int li, const uint8_t* d, size_t n, Handler& h, uint32_t now) {
    Link& l = g_link[li];
    uint32_t id;
    if (n < 4) return;
    memcpy(&id, d, 4);
    if (l.budget_at != now) l.budget_at = now, l.taken = 0;
    for (size_t o = 4; o + 4 <= n; id++) {
        const Msg type = (Msg)d[o];
        // whose message: on the host the link it came on (a guest can't speak for another); on a guest as the host
        // says, a player id (as states are taken in poll)
        const uint8_t origin = g_role == Role::kHost ? (uint8_t)li : (uint8_t)(d[o + 1] % kMaxPlayers);
        uint16_t len;
        memcpy(&len, d + o + 2, 2);
        const uint8_t* b = d + o + 4;
        o += 4 + len;
        if (o > n) return;
        if (id != l.got + 1) continue;  // taken already, or one before it is missing (it comes again)
        if (++l.taken > kTakeBudget) return;  // (enough from this link for this poll: the rest come again)
        l.got = id;
        if (g_role == Role::kHost && !l.welcomed && type != kHello) return drop(li, "no hello", h);  // (a guest's first is its hello)
        // link messages go one way only: hello guest -> host; welcome, joined and left host -> guest
        if ((type == kHello && g_role != Role::kHost) ||
            ((type == kWelcome || type == kJoined || type == kLeft) && g_role != Role::kGuest)) continue;
        if (type == kWelcome && (len < 2 || b[0] == 0 || b[0] >= kMaxPlayers)) continue;  // (the host gives ids 1..3)
        if (type == kHello) {  // host: the new guest in, everyone told (once: a guest's later hello is ignored)
            if (l.welcomed) continue;
            l.welcomed = true;
            g_link[li].heard = now_ms();
            static std::random_device rd;
            do l.token = rd(); while (!l.token);
            std::string w{(char)li, (char)g_player[li].tunic};
            w.append((const char*)&l.token, 4);
            queue(l, kWelcome, 0, w);
            for (int i = 0; i < kMaxPlayers; i++) if (g_player[i].on && i != li) queue(l, kJoined, 0, player_line(i));
            for (int i = 1; i < kMaxPlayers; i++) if (i != li && g_link[i].on) queue(g_link[i], kJoined, 0, player_line(li));
            mods::trace("coop: %s joined as player %d from %s:%d", g_player[li].name.c_str(), li, inet_ntoa(l.addr.sin_addr), ntohs(l.addr.sin_port));
            h.joined(li);
        } else if (type == kWelcome && len >= 2) {
            if (len >= 6) memcpy(&l.token, b + 2, 4);
            g_me = b[0], set_player(g_me, {true, g_my_name, b[1] % 4});
            { std::lock_guard<std::mutex> lk(g_mu); g_player[0].on = true; }
            mods::trace("coop: welcomed as player %d", g_me.load());
        } else if (type == kJoined && len >= 2) {
            set_player(b[0] % kMaxPlayers, {true, cap_name(std::string((const char*)b + 2, len - 2)), b[1] % 4});
            h.joined(b[0] % kMaxPlayers);
        } else if (type == kLeft && len >= 1) {
            drop(b[0] % kMaxPlayers, "left", h);
        } else {
            // (a player's cannon shots, boat shots and bombs: a few a second each; a guest's link carries everyone's)
            if (type == kFired || type == kBoatShot || type == kBombed) {
                const float k = g_role == Role::kHost ? 1.f : (float)(kMaxPlayers - 1);
                if (!l.shots[type == kFired ? 0 : type == kBoatShot ? 1 : 2].take(now, 4 * k, 6 * k)) continue;
            }
            if (g_role == Role::kHost && (type == kFired || type == kEffect || type == kBoatShot || type == kProgress || type == kSound || type == kPlayerHit || type == kBombed || type == kMonHit || type == kMonGone || type == kDoorMove || type == kRupees)) {  // passed on to the other guests
                // a guest is judged by what it sends itself: far more than play makes and it is dropped. Its sounds and
                // effects (a batch each a step: many more with Turbo held, which runs the game uncapped) past their own
                // budget are not passed on, and it is not dropped for them. A guest that does not take what it is sent
                // is the slow one: while half its queue waits, it is spared the passed-on sounds and effects, and dropped
                // only when the queue is full (queue())
                const bool fx = type == kSound || type == kEffect;
                if ((fx ? l.relay_fx : l.relay).take(now, 300, 600)) {
                    for (int i = 1; i < kMaxPlayers; i++)
                        if (i != li && g_link[i].on && !(fx && g_link[i].out.size() >= kMaxOut / 2))
                            queue(g_link[i], type, origin, std::string((const char*)b, len));
                } else if (!fx) {
                    return drop(li, "sends more than the others take", h);
                }
            }
            h.message(origin, type, b, len);
        }
    }
}

int link_of(const sockaddr_in& a) {
    for (int i = 0; i < kMaxPlayers; i++)
        if (g_link[i].on && g_link[i].addr.sin_addr.s_addr == a.sin_addr.s_addr && g_link[i].addr.sin_port == a.sin_port) return i;
    return -1;
}

}  // namespace

uint32_t now_ms() {
    using namespace std::chrono;
    return (uint32_t)duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

uint32_t build_hash() {
    static uint32_t h = 0;
    if (h) return h;
    if (const char* e = getenv("WWHD_COOP_BUILD")) return h = (uint32_t)strtoul(e, nullptr, 16);  // (test aid: another build)
    char path[4096];
    uint32_t size = sizeof path;
    h = 2166136261u;
    // A clean build is known by its commit, so friends' own builds and other systems' match; a build with local changes by its bytes
    const std::string commit = build::commit();
    if (commit != "unknown" && commit.find("-dirty") == std::string::npos) {
        for (const char c : commit) h = (h ^ (uint8_t)c) * 16777619u;
        return h;
    }
#ifdef __APPLE__
    const bool have = _NSGetExecutablePath(path, &size) == 0;
#elif defined(_WIN32)
    const bool have = GetModuleFileNameA(nullptr, path, size) > 0;
#else
    const ssize_t got = readlink("/proc/self/exe", path, size - 1);
    const bool have = got > 0;
    if (have) path[got] = 0;
#endif
    if (FILE* f = have ? fopen(path, "rb") : nullptr) {
        static uint8_t buf[1 << 20];
        for (size_t n; (n = fread(buf, 1, sizeof buf, f)) > 0;)
            for (size_t i = 0; i < n; i++) h = (h ^ buf[i]) * 16777619u;
        fclose(f);
    }
    return h;
}

Role role() { return g_role; }
int my_id() { return g_me; }
std::string status() {
    std::lock_guard<std::mutex> lk(g_mu);
    return g_status;
}
int ping_ms(int id) { return id < 0 || id >= kMaxPlayers ? -1 : g_link[g_role == Role::kGuest ? 0 : id].ping; }
std::string name(int id) {
    if (id < 0 || id >= kMaxPlayers) return {};
    std::lock_guard<std::mutex> lk(g_mu);
    return g_player[id].name;
}
int tunic(int id) {
    if (id < 0 || id >= kMaxPlayers) return 0;
    std::lock_guard<std::mutex> lk(g_mu);
    return g_player[id].tunic;
}
bool connected(int id) {
    if (id < 0 || id >= kMaxPlayers) return false;
    std::lock_guard<std::mutex> lk(g_mu);
    return g_player[id].on;
}
std::string cap_name(const std::string& s) {
    if (s.size() <= kMaxName) return s;
    size_t n = kMaxName;
    while (n > 0 && ((uint8_t)s[n] & 0xC0) == 0x80) n--;  // (not inside a character: back to where s[n] starts one)
    return s.substr(0, n);
}

bool start(Role r, const std::string& addr, int port, const std::string& my_name, int my_tunic, std::string& why) {
    stop(nullptr);
    if (r == Role::kOff) return true;
#ifdef _WIN32
    static const bool wsa = [] { WSADATA d; return WSAStartup(MAKEWORD(2, 2), &d) == 0; }();
    if (!wsa) { why = "no sockets"; return false; }
#endif
    g_sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (g_sock == kNoSocket) { why = "no socket"; return false; }
#ifdef _WIN32
    u_long nonblocking = 1;
    ioctlsocket(g_sock, FIONBIO, &nonblocking);
    // (SIO_UDP_CONNRESET off: else a packet to a guest that has gone makes the next recvfrom fail, and that stops poll's loop)
    BOOL report = FALSE;
    DWORD unused = 0;
    WSAIoctl(g_sock, 0x9800000C, &report, sizeof report, nullptr, 0, &unused, nullptr, nullptr);
#else
    fcntl(g_sock, F_SETFL, O_NONBLOCK);
#endif
    sockaddr_in me{};
    me.sin_family = AF_INET, me.sin_addr.s_addr = htonl(INADDR_ANY), me.sin_port = htons(r == Role::kHost ? port : 0);
    if (bind(g_sock, (sockaddr*)&me, sizeof me) < 0) {
        why = "port " + std::to_string(port) + " is in use";
        close_socket(g_sock), g_sock = kNoSocket;
        return false;
    }
    g_role = r, g_me = 0, g_my_name = cap_name(my_name), g_my_tunic = my_tunic % 4, g_next_tick = now_ms(), g_left_why.clear();
    for (int i = 0; i < kMaxPlayers; i++) set_player(i, Player{});
    if (r == Role::kHost) {
        set_player(0, {true, g_my_name, g_my_tunic});
        set_status("Hosting on port " + std::to_string(port));
    } else {
        addrinfo hints{}, *res = nullptr;
        hints.ai_family = AF_INET, hints.ai_socktype = SOCK_DGRAM;
        if (getaddrinfo(addr.c_str(), std::to_string(port).c_str(), &hints, &res) != 0 || !res) {
            why = "cannot find " + addr;
            stop(nullptr);
            return false;
        }
        Link& l = g_link[0];
        l.on = true, memcpy(&l.addr, res->ai_addr, sizeof l.addr), l.heard = now_ms();
        freeaddrinfo(res);
        std::string b(6, '\0');
        const uint16_t proto = kProto;
        const uint32_t build = build_hash();
        memcpy(&b[0], &proto, 2), memcpy(&b[2], &build, 4);
        b += (char)g_my_tunic, b += g_my_name;
        queue(l, kHello, 0, b);
        set_status("Joining " + addr + ":" + std::to_string(port));
    }
    mods::trace("coop: %s (build %08X): %s", r == Role::kHost ? "host" : "guest", build_hash(), status().c_str());
    return true;
}

void stop(const char* why) {
    if (g_sock != kNoSocket) {
        for (Link& l : g_link)
            if (l.on) for (int k = 0; k < 3; k++) raw(l.addr, bye_packet(l));
        close_socket(g_sock);
        mods::trace("coop: stopped%s%s", why ? ": " : "", why ? why : "");
    }
    g_sock = kNoSocket, g_role = Role::kOff, g_me = 0;
    set_status(why ? why : "Off");
    for (Link& l : g_link) l = Link{};
    for (int i = 0; i < kMaxPlayers; i++) set_player(i, Player{});
    g_states.clear();
}

bool send(int to, Msg type, const std::string& body) {
    bool ok = true;
    for (int i = 0; i < kMaxPlayers; i++)
        if (g_link[i].on && (to < 0 || i == (g_role == Role::kGuest ? 0 : to))) ok &= queue(g_link[i], type, (uint8_t)g_me, body);
    return ok;
}

void put_state(uint8_t kind, const std::string& body) { g_states[kind] = {now_ms(), body}; }
void add_state(uint8_t kind, const std::string& more) {
    auto& s = g_states[kind];
    if (s.second.empty()) s.first = now_ms();
    if (s.second.size() + more.size() <= 1000) s.second += more;  // (a late tick: the newest dropped, under the packet size)
}

// one datagram as it came from `from`, at poll's clock `now` (the timeout below compares with it: a later clock here
// would put `heard` after it, and now - heard would wrap)
void receive(const sockaddr_in& from, const uint8_t* buf, size_t n, Handler& h, uint32_t now) {
    if (g_role == Role::kOff || n < sizeof(Head)) return;  // (a stray short datagram is skipped)
    Head hd;
    memcpy(&hd, buf, sizeof hd);
    const uint8_t* d = buf + sizeof hd;
    const size_t dn = n - sizeof hd;
    if (hd.magic != kMagic) return;
    int li = link_of(from);
    // only the host can refuse a guest, from its own address, and only before its welcome (an address can be spoofed:
    // after the welcome only a goodbye with the link's number ends the session)
    if (hd.kind == kRefuse) {
        if (g_role != Role::kGuest || li != 0 || g_me != 0) return;
        g_left_why = std::string((const char*)d, std::min<size_t>(dn, 200));
        mods::trace("coop: the host refused: %s", g_left_why.c_str());
        return;
    }
    if (li < 0 && g_role == Role::kHost && hd.kind == kControl) hello(from, hd.proto, d, dn, h), li = link_of(from);
    if (li < 0 || hd.proto != kProto) return;
    Link& l = g_link[li];
    if (hd.ack >= l.next) return;  // (an ack of a message never sent: not from the peer, whose acks are below next)
    l.heard = now, l.their_t = hd.t, l.their_t_at = now;
    if (hd.echo) l.ping = (int)(now - hd.echo - hd.held);
    while (!l.out.empty() && l.out.front().id <= hd.ack) l.out_bytes -= l.out.front().body.size(), l.out.pop_front();
    if (hd.kind == kControl) {
        // leaving (with the link's number from the welcome: a goodbye sent from a spoofed address without it is ignored)
        if (dn >= 9 && d[4] == kBye && !memcmp(d, "\0\0\0\0", 4) && l.token && !memcmp(d + 5, &l.token, 4)) {
            if (g_role == Role::kGuest)  // (with a reason after the number: the host dropped this guest)
                g_left_why = dn > 9 ? "The host dropped you: " + std::string((const char*)d + 9, std::min<size_t>(dn - 9, 200)) : "Host left";
            else drop(li, "left", h);
            return;
        }
        take(li, d, dn, h, now);
    } else {
        const int origin = g_role == Role::kHost ? li : hd.origin % kMaxPlayers;
        if (g_role == Role::kHost)  // passed on as it comes
            for (int i = 1; i < kMaxPlayers; i++)
                if (i != li && g_link[i].on) raw(g_link[i].addr, head(g_link[i], hd.kind, (uint8_t)li, hd.ot) + std::string((const char*)d, dn));
        h.state(origin, hd.kind, hd.ot, d, dn);
    }
}

void poll(Handler& h) {
    if (g_sock == kNoSocket) return;
    const uint32_t now = now_ms();
    static uint8_t buf[8192];  // (a control packet is at most a Head, 4, 4 and kMaxBody: under this)
    static_assert(sizeof(Head) + 8 + kMaxBody <= sizeof buf, "the biggest control packet must fit");
    sockaddr_in from{};
    socklen_t fl = sizeof from;
    for (;; fl = sizeof from) {
        const int n = (int)recvfrom(g_sock, (char*)buf, sizeof buf, 0, (sockaddr*)&from, &fl);
        if (n < 0) {
#ifdef _WIN32
            // (a datagram bigger than buf: Winsock drops it and says so; the next ones are still to be read)
            if (WSAGetLastError() == WSAEMSGSIZE) continue;
#endif
            break;
        }
        receive(from, buf, (size_t)n, h, now);
        if (g_sock == kNoSocket) return;  // (stopped by a handler)
    }
    // gone: 5 s of nothing (test aid: WWHD_COOP_TIMEOUT, in ms), or (guest) the host said so
    static const uint32_t kTimeout = getenv("WWHD_COOP_TIMEOUT") ? (uint32_t)strtoul(getenv("WWHD_COOP_TIMEOUT"), nullptr, 10) : 5000;
    for (int i = 0; i < kMaxPlayers; i++)
        if (g_link[i].on && (int32_t)(now - g_link[i].heard) > (int32_t)kTimeout) {
            if (g_role == Role::kGuest) g_left_why = g_me ? "Connection lost" : "No answer from the host";
            else drop(i, "Connection lost", h);
        } else if (g_link[i].on && g_link[i].overflow) {  // (queue())
            if (g_role == Role::kGuest) g_left_why = "The host does not take what it is sent";
            else drop(i, "too far behind", h);
        }
    if (g_role == Role::kGuest && !g_left_why.empty()) {
        const std::string why = g_left_why;
        stop(why.c_str());
        h.left(0, why.c_str());
        return;
    }
    if ((int32_t)(now - g_next_tick) < 0) return;
    g_next_tick = std::max(g_next_tick + kTick, now - kTick);
    for (Link& l : g_link) {
        if (!l.on) continue;
        if (g_role == Role::kHost || g_me)
            for (auto& [kind, s] : g_states) raw(l.addr, head(l, kind, (uint8_t)g_me, s.first) + s.second);
        if (!l.out.empty() || l.sent_got != l.got || now - l.last_ctrl >= kKeepAlive) control(l);
    }
    g_states.clear();
    int players = 0, worst = -1;
    for (int i = 0; i < kMaxPlayers; i++) players += g_player[i].on, worst = std::max(worst, g_link[i].on ? g_link[i].ping : -1);
    if (g_role == Role::kHost || g_me)
        set_status(std::string(g_role == Role::kHost ? "Hosting" : "Joined") + ", " + std::to_string(players) + " player" +
                   (players == 1 ? "" : "s") + (worst >= 0 ? ", ping " + std::to_string(worst) + " ms" : ""));
}

namespace testing {
void receive(const sockaddr_in& from, const uint8_t* d, size_t n, Handler& h) { net::receive(from, d, n, h, now_ms()); }
std::string control_packet(int li) { return li < 0 || li >= kMaxPlayers ? std::string() : net::control_packet(g_link[li]); }
size_t queued(int li) { return li < 0 || li >= kMaxPlayers ? 0 : g_link[li].out.size(); }
bool link_on(int li) { return li >= 0 && li < kMaxPlayers && g_link[li].on; }
const std::string& left_why() { return g_left_why; }
size_t head_size() { return sizeof(Head); }
uint32_t token(int li) { return li < 0 || li >= kMaxPlayers ? 0 : g_link[li].token; }
std::string head(uint8_t kind, uint8_t origin, uint32_t ack) {
    Head h{kMagic, (uint16_t)kProto, kind, origin, ack, now_ms(), 0, 0, 0};
    return std::string((const char*)&h, sizeof h);
}
}  // namespace testing

}  // namespace mods::coop::net
