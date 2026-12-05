#include "CoopLanListener.h"
#include "GnsReceive.h"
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

void LanListener::Apply(const TransportEvent& Event) noexcept
{
	auto Peers = xr_span(Connected).first(Count);
	const auto Peer = std::ranges::find(Peers, Event.Peer);
	switch (Event.Kind)
	{
	case TransportEventKind::Connected:
		if (Peer == Peers.end())
		{
			if (Count == Connected.size())
			{
				Endpoint.Get().Sockets->CloseConnection(Event.Peer.Handle, 0, nullptr, false);
			}
			else
			{
				Connected[Count++] = Event.Peer;
			}
		}
		break;
	case TransportEventKind::Disconnected:
		if (Peer != Peers.end())
		{
			*Peer = Connected[--Count];
		}
		break;
	case TransportEventKind::Packet:
		// Gameplay admission and packet dispatch belong to the next integration step.
		break;
	}
}

bool LanListener::Poll() noexcept
{
	const auto View = Endpoint.Get();
	if (!View.Sockets)
	{
		return false;
	}
	const GnsCallbackPump<Inbox>::ServerRoute Route{View, Ingress};
	const auto Result = Callbacks.Poll(&Route, nullptr);
	const auto Drain = [this] {
		return Ingress.Drain(Events.size(), [this](const TransportEvent& Event) noexcept { Apply(Event); }).has_value();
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
