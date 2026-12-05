#include "stdafx.h"
#include "CoopClientTransport.h"
#include "GnsProcessRuntime.h"
#include "Multiplayer/GnsOutgoingSend.h"

#include <memory>

namespace Multiplayer::Coop
{
struct CoopClientTransport::Connection
{
	GnsProcessEndpoint Endpoint;
};

CoopClientTransport::~CoopClientTransport()
{
	Close();
}

bool CoopClientTransport::Open(u32 IPv4, u16 Port) noexcept
{
	if (Peer || !IPv4 || !Port)
	{
		return false;
	}
	SteamNetworkingIPAddr Address{};
	Address.SetIPv4(IPv4, Port);
	SteamNetworkingErrMsg Error{};
	Peer = xr_new<Connection>();
	if (!Peer->Endpoint.OpenClient(GetGnsProcessRuntime().AcquireServer(Error), Address, {}))
	{
		Close();
		return false;
	}
	return true;
}

bool CoopClientTransport::Poll(Receiver Receive, void* Context) noexcept
{
	if (!Peer || !Receive)
	{
		return false;
	}
	const auto View = Peer->Endpoint.Get();
	View.Sockets->RunCallbacks();
	SteamNetConnectionInfo_t Info{};
	if (!View.Sockets->GetConnectionInfo(View.Connection, &Info))
	{
		return false;
	}
	if (Info.m_eState == k_ESteamNetworkingConnectionState_Connecting ||
		Info.m_eState == k_ESteamNetworkingConnectionState_FindingRoute)
	{
		return true;
	}
	if (Info.m_eState != k_ESteamNetworkingConnectionState_Connected)
	{
		return false;
	}
	for (u32 Count = 0; Count < 32; ++Count)
	{
		SteamNetworkingMessage_t* Raw = nullptr;
		const int Received = View.Sockets->ReceiveMessagesOnConnection(View.Connection, &Raw, 1);
		const auto Release = [](SteamNetworkingMessage_t* Packet) { Packet->Release(); };
		const std::unique_ptr<SteamNetworkingMessage_t, decltype(Release)> Packet(Raw, Release);
		if (!Received)
		{
			return true;
		}
		if (Received != 1 || !Packet || !Packet->m_pData || Packet->m_cbSize <= 0 ||
			static_cast<std::size_t>(Packet->m_cbSize) > Wire::MaxMessageSize ||
			!Receive(Context, {static_cast<const u8*>(Packet->m_pData), static_cast<std::size_t>(Packet->m_cbSize)}))
		{
			return false;
		}
	}
	return true;
}

ReliableSendAttempt CoopClientTransport::Send(xr_span<const u8> Packet, bool Reliable) noexcept
{
	if (!Peer)
	{
		return ReliableSendAttempt::Failed;
	}
	const auto View = Peer->Endpoint.Get();
	switch (SubmitGnsOutgoing(*View.Sockets, View.Connection, Reliable ? OutgoingTraffic::Control : OutgoingTraffic::Command, Packet))
	{
	case GnsSendAttempt::Accepted: return ReliableSendAttempt::Accepted;
	case GnsSendAttempt::Deferred: return ReliableSendAttempt::Backpressured;
	case GnsSendAttempt::Failed: return ReliableSendAttempt::Failed;
	}
	return ReliableSendAttempt::Failed;
}

void CoopClientTransport::Close() noexcept
{
	xr_delete(Peer);
}
}
