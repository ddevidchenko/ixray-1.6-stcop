#pragma once

#include "NET_Shared.h"
#include "Multiplayer/ReliableSendQueue.h"

namespace Multiplayer::Coop
{
// Owner-polled direct-IP connection. Callbacks run on the caller's frame lane.
class XRNETSERVER_API CoopClientTransport
{
public:
	CoopClientTransport() noexcept = default;
	~CoopClientTransport();
	CoopClientTransport(const CoopClientTransport&) = delete;
	CoopClientTransport& operator=(const CoopClientTransport&) = delete;

	using Receiver = bool (*)(void*, xr_span<const u8>) noexcept;
	[[nodiscard]] bool Open(u32 IPv4, u16 Port) noexcept;
	[[nodiscard]] bool Poll(Receiver Receive, void* Context) noexcept;
	[[nodiscard]] ReliableSendAttempt Send(xr_span<const u8> Packet, bool Reliable) noexcept;
	void Close() noexcept;

private:
	struct Connection;
	Connection* Peer = nullptr;
};
}
