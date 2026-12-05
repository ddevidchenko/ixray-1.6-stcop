#include "StdAfx.h"
#include "Level.h"
#include "../xrEngine/x_ray.h"
#include "../xrEngine/XR_IOConsole.h"
#include "../xrEngine/xr_input.h"
#include "../xrPhysics/IPHWorld.h"

#include <algorithm>

bool CLevel::RunRenderedMapProbe()
{
	using Multiplayer::ClientMapOpenResult;
	const xr_string_view Options = m_caClientOptions.c_str();
	const auto Slash = Options.find('/');
	const auto Name = Options.substr(0, Slash);
	const xr_string Map(Name.data(), static_cast<u32>(Name.size()));
	const bool Reopen = Slash != xr_string_view::npos && Options.substr(Slash) == "/reopen";

	const auto Trace = [&](const char* Phase) {
		Msg("COOP-003 rendered map probe: map=%s phase=%s", Map.c_str(), Phase);
	};
	const auto Finish = [&](const char* Phase) {
		Trace(Phase);
		xrLogger::FlushLog();
		pApp->LoadEnd();
		Console->Execute("quit");
		return true;
	};
	const auto HasCallbacks = [this](bool Attached) {
		const auto Count = [](const auto& Sequence, auto* Receiver) {
			return std::ranges::count_if(Sequence.pure_objects, [Receiver](const auto& Entry) {
				return Entry.object == Receiver && Entry.priority != REG_PRIORITY_INVALID;
			});
		};
		const int Expected = Attached ? 1 : 0;
		return Count(Device.seqFrame, static_cast<pureFrame*>(this)) == Expected &&
			Count(Device.seqRender, static_cast<pureRender*>(this)) == Expected &&
			pInput->CurrentIR() != this;
	};
	if (Name.empty() || Name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") != xr_string_view::npos ||
		(Slash != xr_string_view::npos && !Reopen))
	{
		return Finish("failed");
	}
	if (!Reopen)
	{
		if (OpenClientMap({Map.c_str(), "99.99"}, {}) != ClientMapOpenResult::VersionMismatch ||
			bReady || pLevel || physics_world() || !HasCallbacks(false))
		{
			return Finish("failed");
		}
		Trace("version-rejected");
	}

	if (OpenClientMap({Map.c_str(), "1.0"}, {}) != ClientMapOpenResult::Opened || !bReady || !pLevel ||
		!MapPhysicsCommander || !physics_world() || !HasCallbacks(false))
	{
		return Finish("failed");
	}
	if (Reopen)
	{
		if (!PrepareClientMapRendering() || !AttachClientMapPresentation(false) || !HasCallbacks(true))
		{
			return Finish("failed");
		}
		Trace("reopened");
	}
	if (!CloseClientMap() || CloseClientMap() || bReady || physics_world() || !HasCallbacks(false))
	{
		return Finish("failed");
	}
	if (Reopen)
	{
		return Finish("closed");
	}

	Trace("cancelled");
	pApp->LoadEnd();
	const auto Command = "start client(" + Map + "/reopen)";
	Console->Execute(Command.c_str()); // Normal level replacement disconnects and destroys this instance first.
	return true;
}
