#pragma once

#include "GnsCallbackPump.h"
#include "SnapshotSendQueue.h"
#include "ReliableSendQueue.h"
#include "GnsRuntime.h"

namespace Multiplayer::Coop
{
// The standalone coordinator owns the runtime, callbacks and inbox on one lane.
struct CoordinatorLane {};
struct CoordinatorLaneGuard
{
	explicit CoordinatorLaneGuard(CoordinatorLane*) noexcept {}
};

using LanEventConsumer = void (*)(void*, const TransportEvent&) noexcept;
using LanRuntime = GnsRuntime<CoordinatorLane, CoordinatorLaneGuard>;

class LanListener
{
public:
	explicit LanListener(LanRuntime& Runtime) noexcept : Runtime(Runtime) {}
	LanListener(const LanListener&) = delete;
	LanListener& operator=(const LanListener&) = delete;

	[[nodiscard]] bool Open(const SteamNetworkingIPAddr& Address) noexcept;
	[[nodiscard]] bool Poll(LanEventConsumer Consume = nullptr, void* Context = nullptr) noexcept;
	[[nodiscard]] ReliableSendAttempt Send(TransportPeer Peer, xr_span<const u8> Packet) noexcept;
	[[nodiscard]] SnapshotSendAttempt SendSnapshot(TransportPeer Peer, xr_span<const u8> Packet) noexcept;
	void Disconnect(TransportPeer Peer) noexcept;
	void Close() noexcept;
	[[nodiscard]] std::optional<SteamNetworkingIPAddr> Address() const noexcept;
	[[nodiscard]] xr_span<const TransportPeer> Peers() const noexcept { return xr_span(Connected).first(Count); }

private:
	using Inbox = TransportInbox<CoordinatorLane, CoordinatorLaneGuard>;
	[[nodiscard]] ISteamNetworkingSockets* PeerSocket(TransportPeer Peer) const noexcept;
	void Apply(const TransportEvent& Event, LanEventConsumer Consume, void* Context) noexcept;

	LanRuntime& Runtime;
	GnsEndpoint<LanRuntime::Lease> Endpoint;
	xr_array<TransportEvent, 64> Events;
	Inbox Ingress{Events};
	GnsCallbackPump<Inbox> Callbacks;
	xr_array<TransportPeer, 16> Connected{};
	std::size_t Count = 0;
};
}
