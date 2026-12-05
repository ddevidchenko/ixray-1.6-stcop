#include "CoopLanListener.h"
#include "GnsReceive.h"
#include "GnsReliableSend.h"
#include "GnsSnapshotSend.h"
#include "LoopbackListener.h"

#include <SDL3/SDL_timer.h>

#include <algorithm>

namespace Multiplayer::Coop
{
bool LanListener::Open(const SteamNetworkingIPAddr& Address) noexcept
{
	if (Endpoint.Get().Sockets)
	{
		return false;
	}
	SteamNetworkingErrMsg Error{};
	const auto Callback = Callbacks.CallbackOption();
	auto Bind = Address;
	const auto OpenPort = [&](u16 Port) {
		Bind.m_port = Port;
		return Endpoint.OpenServer(Runtime.AcquireServer(Error), Bind, xr_span(&Callback, 1));
	};
	if (Address.m_port)
	{
		if (!OpenPort(Address.m_port))
		{
			return false;
		}
	}
	else if (!Address.IsIPv4() || Address.GetIPv4() != LoopbackIPv4 ||
		!FindLoopbackPort(static_cast<u32>(SDL_GetPerformanceCounter()), [&](u16 Port) {
			return OpenPort(Port).has_value();
		}))
	{
		return false;
	}
	if (!this->Address())
	{
		Close();
		return false;
	}
	return true;
}

std::optional<SteamNetworkingIPAddr> LanListener::Address() const noexcept
{
	const auto View = Endpoint.Get();
	SteamNetworkingIPAddr Bound{};
	return View.Sockets && View.Sockets->GetListenSocketAddress(View.Listener, &Bound) && Bound.m_port ?
		std::optional(Bound) : std::nullopt;
}

void LanListener::Close() noexcept
{
	// Closing the listener also closes the connections that it accepted.
	Endpoint.Close();
	Ingress.ResetAfterClose();
	Count = 0;
}

ISteamNetworkingSockets* LanListener::PeerSocket(TransportPeer Peer) const noexcept
{
	auto* Sockets = Endpoint.Get().Sockets;
	return Sockets && std::ranges::find(Peers(), Peer) != Peers().end() &&
		Sockets->GetConnectionUserData(Peer.Handle) == static_cast<s64>(Peer.Generation) ? Sockets : nullptr;
}

ReliableSendAttempt LanListener::Send(TransportPeer Peer, xr_span<const u8> Packet) noexcept
{
	auto* Sockets = PeerSocket(Peer);
	return Sockets ? SubmitGnsReliableFrame(*Sockets, Peer.Handle, Packet) : ReliableSendAttempt::Failed;
}

SnapshotSendAttempt LanListener::SendSnapshot(TransportPeer Peer, xr_span<const u8> Packet) noexcept
{
	auto* Sockets = PeerSocket(Peer);
	return Sockets ? SubmitGnsSnapshot(*Sockets, Peer.Handle, Packet) : SnapshotSendAttempt::Failed;
}

void LanListener::Disconnect(TransportPeer Peer) noexcept
{
	auto ConnectedPeers = xr_span(Connected).first(Count);
	const auto Entry = std::ranges::find(ConnectedPeers, Peer);
	if (Entry == ConnectedPeers.end())
	{
		return;
	}
	if (auto* Sockets = PeerSocket(Peer))
	{
		Sockets->CloseConnection(Peer.Handle, 0, nullptr, false);
	}
	*Entry = Connected[--Count];
}

void LanListener::Apply(const TransportEvent& Event, LanEventConsumer Consume, void* Context) noexcept
{
	auto Peers = xr_span(Connected).first(Count);
	const auto Peer = std::ranges::find(Peers, Event.Peer);
	if (Event.Kind == TransportEventKind::Connected)
	{
		if (Peer != Peers.end())
		{
			return;
		}
		if (Count == Connected.size())
		{
			Endpoint.Get().Sockets->CloseConnection(Event.Peer.Handle, 0, nullptr, false);
			return;
		}
		Connected[Count++] = Event.Peer;
	}
	else
	{
		if (Peer == Peers.end())
		{
			return;
		}
		if (Event.Kind == TransportEventKind::Disconnected)
		{
			*Peer = Connected[--Count];
		}
	}
	if (Consume)
	{
		Consume(Context, Event);
	}
}

bool LanListener::Poll(LanEventConsumer Consume, void* Context) noexcept
{
	const auto View = Endpoint.Get();
	if (!View.Sockets)
	{
		return false;
	}
	const GnsCallbackPump<Inbox>::ServerRoute Route{View, Ingress};
	const auto Result = Callbacks.Poll(&Route, nullptr);
	const auto Drain = [&] {
		return Ingress.Drain(Events.size(), [&](const TransportEvent& Event) noexcept {
			Apply(Event, Consume, Context);
		}).has_value();
	};
	if (!Result || Result->Server != GnsEndpointEventStatus::Ok || !Drain())
	{
		Close();
		return false;
	}

	for (std::size_t Index = 0; Index < Events.size(); ++Index)
	{
		const auto Packet = ReceiveGnsPacket(View, Ingress);
		if (!Packet)
		{
			const auto Error = Packet.error();
			if (Error == GnsIngressError{TransportInboxError::PacketTooLarge} ||
				Error == GnsIngressError{GnsReceiveError::UntaggedPacket})
			{
				continue;
			}
			Close();
			return false;
		}
		if (!*Packet)
		{
			break;
		}
	}
	if (!Drain())
	{
		Close();
		return false;
	}
	return true;
}
}
