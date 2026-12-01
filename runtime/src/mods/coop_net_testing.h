// Test entry points into coop_net.cpp (runtime/tools/coop_net_test.cpp, coop_fuzz_test.cpp): a datagram handed in as if
// it came from the socket, and what the next control packet to a link would be. Not used by the game.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <netinet/in.h>
#endif

#include "coop_net.h"

namespace mods::coop::net::testing {

void receive(const sockaddr_in& from, const uint8_t* d, size_t n, Handler& h);  // one datagram, as poll() takes it
std::string control_packet(int link);  // what control() would send on that link now
size_t queued(int link);               // reliable messages not yet acked on that link
bool link_on(int link);
const std::string& left_why();         // guest: why it is about to leave ("" while it stays)
size_t head_size();
std::string head(uint8_t kind, uint8_t origin, uint32_t ack);  // a packet head as a peer would send it
uint32_t token(int link);              // the link's number from the welcome (a goodbye carries it)

}  // namespace mods::coop::net::testing
