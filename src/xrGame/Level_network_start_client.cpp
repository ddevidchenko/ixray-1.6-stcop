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


#include "PHCommander.h"
#include "physics_game.h"
extern	pureFrame*				g_pNetProcessor;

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
		const char*					level_name = nullptr;
		const char*					level_ver = nullptr;
		const char*					download_url = nullptr;

		if (psNET_direct_connect)	//single
		{
			shared_str const & server_options = Server->GetConnectOptions();
			level_name	= name().c_str();//Server->level_name		(server_options).c_str();
			level_ver	= Server->level_version		(server_options).c_str(); //1.0
		} else					//multiplayer
		{
			level_name		= get_net_DescriptionData().map_name;
			level_ver		= get_net_DescriptionData().map_version;
			download_url	= get_net_DescriptionData().download_url;
		}
		// Dedicated DM already mounted the map and loaded its collision. A rescan here
		// could change the map index after the server prepared it.
		const auto* ServerGame = Server && Server->game ? Server->game->cast_game_sv_mp() : nullptr;
		const bool PreparedMap = g_dedicated_server && ServerGame && ServerGame->Type() == eGameIDDeathmatch;
		if (PreparedMap && (xr_strcmp(level_name, map_data.m_name.c_str()) ||
			xr_strcmp(level_ver, map_data.m_map_version.c_str()) || (ServerGame->RequiresBotNavigation() && !ai().ArenaNavigationReady())))
		{
			Msg("! The local client description does not match the prepared dedicated map");
			StopClientStartup();
			return true;
		}
		if (!PreparedMap && !psNET_direct_connect)
		{
			rescan_mp_archives();
		}

		// Determine internal level-ID
		int						level_id = pApp->Level_ID(level_name, level_ver, true);
		if (level_id==-1)	
		{
			Disconnect			();

			connected_to_server = false;
			Msg("! Level (name:%s), (version:%s), not found, try to download from:%s",
				level_name, level_ver, download_url);
			map_data.m_name					= level_name;
			map_data.m_map_version			= level_ver;
			map_data.m_map_download_url		= download_url;
			map_data.m_map_loaded			= false;
			return false;
		}
#ifdef DEBUG
		Msg("--- net_start_client3: level_id [%d], level_name[%s], level_version[%s]", level_id, level_name, level_ver);
#endif // #ifdef DEBUG
		map_data.m_name					= level_name;
		map_data.m_map_version			= level_ver;
		map_data.m_map_download_url		= download_url;
		map_data.m_map_loaded			= true;
		
		deny_m_spawn			= false;
		// Load level
		if (!Load(u32(level_id)))
		{
			Msg("! Loading level '%s' failed", level_name);
			StopClientStartup();
			return true;
		}
		map_data.m_level_geom_crc32 = 0;
		if (!IsGameTypeSingle())
			CalculateLevelCrc32		();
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

		const auto* PreviousPhysics = MapProbeTicks != 0 ? physics_world() : nullptr;

		// Send physics to single or multithreaded mode

		create_physics_world(!!psDeviceFlags.test(mtPhysics), &ObjectSpace, &Objects);
		R_ASSERT(physics_world());

		m_ph_commander_physics_worldstep = new CPHCommander();
		physics_world()->set_update_callback(m_ph_commander_physics_worldstep);

		physics_world()->set_default_contact_shotmark(ContactShotMark);
		physics_world()->set_default_character_contact_shotmark(CharacterContactShotMark);

		if (MapProbeTicks != 0)
		{
			Msg("COOP-003 map physics: map=%s phase=internal_client status=%s",
				map_data.m_name.c_str(), PreviousPhysics == physics_world() ? "reused" : "created");
		}

		// Send network to single or multithreaded mode
		// *note: release version always has "mt_*" enabled
		Device.seqFrameMT.Remove(g_pNetProcessor);
		Device.seqFrame.Remove(g_pNetProcessor);
		if (psDeviceFlags.test(mtNetwork))	Device.seqFrameMT.Add(g_pNetProcessor, REG_PRIORITY_HIGH + 2);
		else								Device.seqFrame.Add(g_pNetProcessor, REG_PRIORITY_LOW - 2);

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
		if (!g_dedicated_server)
		{
			g_pGamePersistent->SetLoadStageTitle("st_loading_textures");
			g_pGamePersistent->LoadTitle();
			Device.m_pRender->DeferredLoad(false);
			Device.m_pRender->ResourcesDeferredUpload();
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

		if (game)
		{
			if (!g_dedicated_server)
			{
				game->OnConnected();
			}

			if (game->Type() != eGameIDSingle)
			{
				m_file_transfer = new file_transfer::client_site();
			}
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

