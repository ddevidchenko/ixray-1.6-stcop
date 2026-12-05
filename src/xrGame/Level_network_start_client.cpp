#include "StdAfx.h"
//#include "PHdynamicdata.h"
//#include "Physics.h"
#include "Level.h"
#include "../xrEngine/x_ray.h"
#include "../xrEngine/IGame_Persistent.h"

#include "ai_space.h"
#include "game_cl_base.h"
#include "NET_Queue.h"
#include "file_transfer.h"
#include "HUDManager.h"

#include "../xrPhysics/IPHWorld.h"

bool CLevel::net_Start_client	( const char* options )
{
	return false;
}
#include "../xrEngine/string_table.h"
bool	CLevel::net_start_client1				()
{
	PROF_EVENT("CLevel::net_start_client1");
	pApp->LoadBegin	();
	// name_of_server
	string64					name_of_server = "";
//	xr_strcpy						(name_of_server,*m_caClientOptions);
	if (strchr(*m_caClientOptions, '/'))
		strncpy_s(name_of_server,*m_caClientOptions, strchr(*m_caClientOptions, '/')-*m_caClientOptions);

	if (strchr(name_of_server,'/'))	*strchr(name_of_server,'/') = 0;

	// Startup client
	string256					temp;
	xr_sprintf						(temp,"%s %s",
								g_pStringTable->translate("st_client_connecting_to").c_str(), name_of_server);

	g_pGamePersistent->SetLoadStageTitle				(temp);

	g_pGamePersistent->LoadTitle();
	return true;
}

#include "xrServer.h"
#include "ai_space.h"
#include "game_sv_mp.h"

bool	CLevel::net_start_client2				()
{
	PROF_EVENT("CLevel::net_start_client2");
	BeginClientConnection();
	return true;
}
bool CLevel::PollLoadingClockSync()
{
	if (!connected_to_server || psNET_direct_connect)
	{
		return true;
	}

	using Multiplayer::LegacyClockSyncStatus;
	PollNetworkTransport();
	const auto Status = PollClockSync();
	if (!net_isDisconnected())
	{
		if (Status == LegacyClockSyncStatus::Pending)
		{
			return false;
		}
		if (Status == LegacyClockSyncStatus::Ready)
		{
			return true;
		}
	}

	Msg("! Client clock synchronization failed during connection");
	StopClientStartup();
	return true;
}

void rescan_mp_archives()
{
	FS_Path* mp_archs_path = FS.get_path("$game_arch_mp$");
	FS.rescan_path(mp_archs_path->m_Path,
		mp_archs_path->m_Flags.is(FS_Path::flRecurse)
	);
}

bool	CLevel::net_start_client3				()
{
	PROF_EVENT("CLevel::net_start_client3");
	if(connected_to_server)
	{
		shared_str LevelName;
		shared_str LevelVersion;
		if (psNET_direct_connect)
		{
			LevelName = name();
			LevelVersion = Server->level_version(Server->GetConnectOptions());
		}
		else
		{
			const auto& Description = get_net_DescriptionData();
			LevelName = Description.map_name;
			LevelVersion = Description.map_version;
			map_data.m_map_download_url = Description.download_url;
		}
		// Dedicated DM already started map physics. Preserve the mounted map
		// and its collision for the internal client.
		const auto* ServerGame = Server && Server->game ? Server->game->cast_game_sv_mp() : nullptr;
		const bool PreparedMap = g_dedicated_server && ServerGame && ServerGame->Type() == eGameIDDeathmatch;
		if (PreparedMap && (!MapPhysicsCommander || xr_strcmp(LevelName.c_str(), map_data.m_name.c_str()) ||
			xr_strcmp(LevelVersion.c_str(), map_data.m_map_version.c_str()) || (ServerGame->RequiresBotNavigation() && !ai().ArenaNavigationReady())))
		{
			Msg("! The internal client could not attach to the prepared dedicated map");
			StopClientStartup();
			return true;
		}
		if (!PreparedMap && !psNET_direct_connect)
		{
			rescan_mp_archives();
		}

		using Multiplayer::ClientMapOpenResult;
		deny_m_spawn = false;
		const auto Result = OpenClientMap({LevelName.c_str(), LevelVersion.c_str()},
			{.ReusePreparedPhysics = PreparedMap, .VerifyVersion = false});
		if (Result == ClientMapOpenResult::MapNotFound)
		{
			Disconnect();
			connected_to_server = false;
			const char* Download = map_data.m_map_download_url.c_str();
			Msg("! Level (name:%s), (version:%s), not found, try to download from:%s",
				LevelName.c_str(), LevelVersion.c_str(), Download ? Download : "");
			map_data.m_name = LevelName;
			map_data.m_map_version = LevelVersion;
			map_data.m_map_loaded = false;
			return false;
		}
		if (Result != ClientMapOpenResult::Opened)
		{
			Msg("! Loading level '%s' failed", LevelName.c_str() ? LevelName.c_str() : "");
			StopClientStartup();
			return true;
		}
		map_data.m_level_geom_crc32 = 0;
		if (!IsGameTypeSingle())
		{
			CalculateLevelCrc32();
		}
	}
	return true;
}

bool CLevel::net_start_client4()
{
	PROF_EVENT("CLevel::net_start_client4");
	if (connected_to_server)
	{
		// Begin spawn
		g_pGamePersistent->LoadTitle();

		if (MapProbeTicks != 0)
		{
			Msg("COOP-003 map physics: map=%s phase=internal_client status=%s",
				map_data.m_name.c_str(), MapProbePhysics == physics_world() ? "reused" : "replaced");
		}

		StartLegacyClientProcessing();
	}
	return true;
}

void CLevel::ClientSendProfileData	()
{
#ifdef DEBUG
	Msg("* Sending profile data");
#endif
	NET_Packet								NP;
	NP.w_begin								(M_CREATE_PLAYER_STATE);
	game_PlayerState	tmp_player_state	(nullptr);
	tmp_player_state.net_Export				(NP, true);
	SecureSend								(NP,net_flags(true, true, true, true));
}

bool CLevel::net_start_client5()
{
	PROF_EVENT("CLevel::net_start_client5");
	if (connected_to_server)
	{
		if (!PrepareClientMapRendering())
		{
			StopClientStartup();
			return true;
		}
		sended_request_connection_data = false;
		deny_m_spawn = true;
	}

	return true;
}

bool CLevel::net_start_client6()
{
	PROF_EVENT("CLevel::net_start_client6");
	if (connected_to_server)
	{
		// Sync
		if (!synchronize_map_data())
			return false;

		if (!game_configured)
		{
			pApp->LoadEnd();
			return true;
		}
		if (!g_dedicated_server)
		{
			g_hud->Load();
			g_hud->OnConnected();
		}

		if (!g_dedicated_server && game)
		{
			game->OnConnected();
		}

		if (!AttachClientMapPresentation(true))
		{
			StopClientStartup();
			net_start_result_total = false;
			pApp->LoadEnd();
			return true;
		}

		if (game && game->Type() != eGameIDSingle)
		{
			m_file_transfer = new file_transfer::client_site();
		}
		g_pGamePersistent->SetLoadStageTitle("st_client_synchronising");
		pApp->LoadForceFinish();
		g_pGamePersistent->LoadTitle();
		Device.PreCache(60, true, true);
		if (!g_dedicated_server && OnClient() && game && game->Type() == eGameIDDeathmatch && strstr(Core.Params, "-coop_lan_probe"))
		{
			Msg("DM client ready: map=%s", map_data.m_name.c_str());
		}
	}

	net_start_result_total = connected_to_server;

	pApp->LoadEnd();
	return true;
}

