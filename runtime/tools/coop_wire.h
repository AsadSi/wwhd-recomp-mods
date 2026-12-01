// Shared by the co-op tests: building packets as a peer would send them, and a handler that checks what it is given.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "mods/coop_net.h"
#include "mods/coop_net_testing.h"

namespace coop_test {

namespace net = mods::coop::net;

#define CHECK(x)                                                                    \
    do {                                                                            \
        if (!(x)) {                                                                 \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #x); \
            std::exit(1);                                                           \
        }                                                                           \
    } while (0)

inline sockaddr_in local(uint16_t port) {
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(0x7F000001);  // 127.0.0.1: nothing a test sends leaves this computer
    a.sin_port = htons(port);
    return a;
}

struct Msg { uint8_t type, origin; std::string body; };
// a control packet: head, then the first message's id and each message
inline std::string control(uint32_t ack, uint32_t first, const std::vector<Msg>& ms) {
    std::string p = net::testing::head(0, 0, ack);
    p.append((const char*)&first, 4);
    for (const Msg& m : ms) {
        const uint16_t n = (uint16_t)m.body.size();
        p += (char)m.type, p += (char)m.origin, p.append((const char*)&n, 2), p += m.body;
    }
    return p;
}
inline std::string hello_body(const std::string& name, uint8_t tunic = 1) {
    std::string b(6, '\0');
    const uint16_t proto = (uint16_t)net::kProto;
    const uint32_t build = net::build_hash();
    memcpy(&b[0], &proto, 2), memcpy(&b[2], &build, 4);
    b += (char)tunic, b += name;
    return b;
}

// every call checked: player ids in range, sizes as given
struct Recorder : net::Handler {
    std::vector<std::pair<int, net::Msg>> messages;
    std::vector<int> joined_ids, left_ids;
    int states = 0;
    void message(int from, net::Msg type, const uint8_t* d, size_t n) override {
        CHECK(from >= 0 && from < net::kMaxPlayers);
        CHECK(d != nullptr || n == 0);
        messages.push_back({from, type});
    }
    void state(int from, uint8_t, uint32_t, const uint8_t* d, size_t n) override {
        CHECK(from >= 0 && from < net::kMaxPlayers);
        CHECK(d != nullptr || n == 0);
        states++;
    }
    void joined(int id) override {
        CHECK(id >= 0 && id < net::kMaxPlayers);
        joined_ids.push_back(id);
    }
    void left(int id, const char*) override {
        CHECK(id >= 0 && id < net::kMaxPlayers);
        left_ids.push_back(id);
    }
};

inline void feed(const sockaddr_in& from, const std::string& p, net::Handler& h) {
    net::testing::receive(from, (const uint8_t*)p.data(), p.size(), h);
}

}  // namespace coop_test
