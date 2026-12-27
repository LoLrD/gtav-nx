#pragma once

#include <cstdint>

namespace rex::system::system_link {

uint16_t HostPort(uint16_t guest_port);
uint16_t GuestPort(uint16_t host_port);
bool LanAddress(uint32_t* ip, uint32_t* mask = nullptr);
int SendFromPort(uint16_t from, uint32_t ip, uint16_t port, const uint8_t* data, uint32_t size);
void SeedInternetPeer(uint32_t ip, uint16_t guest_port, uint16_t port, uint64_t session);
void NameConsoleLan(uint32_t ip, uint64_t session, uint32_t lan_ip);
bool HeardInternetPeer(uint32_t ip, uint16_t port, uint16_t* guest_port);
void ForgetInternetPeers();
int64_t OpenSideSocket(uint16_t port, bool* bound);
void CloseSideSocket(int64_t socket);
void PumpSideSocket();

}  // namespace rex::system::system_link
