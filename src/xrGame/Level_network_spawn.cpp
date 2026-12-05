#include "StdAfx.h"
#include "pch_script.h"
#include "xrServer_Objects_ALife_All.h"
#include "Level.h"
#include "game_cl_base.h"
#include "NET_Queue.h"
#include "ai_space.h"
#include "Multiplayer/StalkerNavigation.h"
#include "game_level_cross_table.h"
#include "level_graph.h"
#include "client_spawn_manager.h"
#include "../xrEngine/xr_object.h"
#include "../xrEngine/IGame_Persistent.h"
#include "patrol_path_params.h"

void CLevel::cl_Process_Spawn(NET_Packet& P)
{
	// Begin analysis
	shared_str			s_name;
	P.r_stringZ			(s_name);
	PROF_EVENT("cl_Process_Spawn")
	// Create DC (xrSE)
	CSE_Abstract*	E	= F_entity_Create	(*s_name);
	R_ASSERT2(E, *s_name);


	E->Spawn_Read		(P);
	if (E->s_flags.is(M_SPAWN_UPDATE))
		E->UPDATE_Read	(P);

	if (!E->match_configuration())
	{
		F_entity_Destroy(E);
		return;
	}
//-------------------------------------------------
//.	Msg ("M_SPAWN - %s[%d][%x] - %d %d", *s_name,  E->ID, E,E->ID_Parent, Device.dwFrame);
//-------------------------------------------------
	//force object to be local for server client
	if (OnServer())		{
		E->s_flags.set(M_SPAWN_OBJECT_LOCAL, true);
	};

	/*
	game_spawn_queue.push_back(E);
	if (g_bDebugEvents)		ProcessGameSpawns();
	/*/
	g_sv_Spawn					(E);

	F_entity_Destroy			(E);
	//*/
};

void CLevel::g_cl_Spawn		(const char* name, u8 rp, u16 flags, Fvector pos)
{
	// Create
	CSE_Abstract*		E	= F_entity_Create(name);
	VERIFY				(E);

	// Fill
	E->s_name			= name;
	E->set_name_replace	("");
//.	E->s_gameid			=	u8(GameID());
	E->s_RP				=	rp;
	E->ID				=	0xffff;
	E->ID_Parent		=	0xffff;
	E->ID_Phantom		=	0xffff;
	E->s_flags.assign	(flags);
	E->RespawnTime		=	0;
	E->o_Position		= pos;

	// Send
	NET_Packet			P;
	E->Spawn_Write		(P,true);
	Send				(P,net_flags(true));

	// Destroy
	F_entity_Destroy	(E);
}

#ifdef DEBUG
	extern Flags64				psAI_Flags;
	extern float				debug_on_frame_gather_stats_frequency;
#	include "ai_debug.h"
#endif // DEBUG

void CLevel::g_sv_Spawn(CSE_Abstract* Record)
{
	if (!StalkerNavigation::CanSpawn(*Record))
	{
		return;
	}

	// Minimize local update traffic in single-player.
	psNET_Flags.set(NETFLAG_MINIMIZEUPDATES, GameID() == eGameIDSingle);
	auto* Object = CreateLiveObject(*Record);
	if (!Object)
	{
		if (!g_dedicated_server)
		{
			client_spawn_manager().clear(Record->ID);
		}
		return;
	}

	if (!g_dedicated_server)
	{
		client_spawn_manager().callback(Object);
	}

	if (Record->s_flags.is(M_SPAWN_OBJECT_LOCAL) && Record->s_flags.is(M_SPAWN_OBJECT_ASPLAYER))
	{
		if (IsDemoPlayStarted())
		{
			if (Record->s_flags.is(M_SPAWN_OBJECT_PHANTOM))
			{
				SetControlEntity(Object);
				SetEntity(Object);
				SetDemoSpectator(Object);
			}
		}
		else
		{
			if (CurrentEntity())
			{
				if (auto* Previous = CurrentEntity()->cast_game_object())
				{
					Previous->On_B_NotCurrentEntity();
				}
			}
			SetControlEntity(Object);
			SetEntity(Object);
		}
	}

	if (Record->ID_Parent != u16(-1))
	{
		NET_Packet Packet;
		Packet.write_start();
		Packet.w_u16(Object->ID());
		Packet.read_start();
		cl_Process_Event(Record->ID_Parent, GE_OWNERSHIP_TAKE, Packet);
	}

	Game().OnSpawn(Object);
}

CSE_Abstract *CLevel::spawn_item		(const char* section, const Fvector &position, u32 level_vertex_id, u16 parent_id, bool return_item)
{
	CSE_Abstract			*abstract = F_entity_Create(section);
	R_ASSERT3				(abstract,"Cannot find item with section",section);
	CSE_ALifeDynamicObject	*dynamic_object = smart_cast<CSE_ALifeDynamicObject*>(abstract);
	if (dynamic_object && ai().get_level_graph()) {
		dynamic_object->m_tNodeID	= level_vertex_id;
		if (ai().level_graph().valid_vertex_id(level_vertex_id) && ai().get_game_graph() && ai().get_cross_table())
			dynamic_object->m_tGraphID	= ai().cross_table().vertex(level_vertex_id).game_vertex_id();
	}

	//оружие спавним с полным магазинои
	CSE_ALifeItemWeapon* weapon = abstract->cast_item_weapon();
	if(weapon)
		weapon->a_elapsed.MagazineElapsed	= weapon->get_ammo_magsize();
	
	// Fill
	abstract->s_name._set(section);
	abstract->set_name_replace	(section);
//.	abstract->s_gameid		= u8(GameID());
	abstract->o_Position	= position;
	abstract->s_RP			= 0xff;
	abstract->ID			= 0xffff;
	abstract->ID_Parent		= parent_id;
	abstract->ID_Phantom	= 0xffff;
	abstract->s_flags.assign(M_SPAWN_OBJECT_LOCAL);
	abstract->RespawnTime	= 0;

	if (!return_item) {
		NET_Packet				P;
		abstract->Spawn_Write	(P,true);
		Send					(P,net_flags(true));
		F_entity_Destroy		(abstract);
		return					(0);
	}
	else
		return				(abstract);
}

void CLevel::SpawnItem(const char* section, const Fvector& position, u32 level_vertex_id, u16 parent_id) {
	spawn_item(section, position, level_vertex_id, parent_id, false);
}

IGame_Patrol* CLevel::CreatePatrol(const char* patrol) {
	return new CPatrolPathParams(patrol);
}

void	CLevel::ProcessGameSpawns	()
{
	while (!game_spawn_queue.empty())
	{
		CSE_Abstract*	E			= game_spawn_queue.front();

		g_sv_Spawn					(E);

		F_entity_Destroy			(E);

		game_spawn_queue.pop_front	();
	}
}
