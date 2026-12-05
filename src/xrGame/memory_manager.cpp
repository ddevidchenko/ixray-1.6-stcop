////////////////////////////////////////////////////////////////////////////
//	Module 		: memory_manager.cpp
//	Created 	: 02.10.2001
//  Modified 	: 19.11.2003
//	Author		: Dmitriy Iassenev
//	Description : Memory manager
////////////////////////////////////////////////////////////////////////////

#include "StdAfx.h"
#include "pch_script.h"
#include "memory_manager.h"
#include "Level.h"
#include "visual_memory_manager.h"
#include "sound_memory_manager.h"
#include "hit_memory_manager.h"
#include "enemy_manager.h"
#include "item_manager.h"
#include "danger_manager.h"
#include "ai/stalker/ai_stalker.h"
#include "ai/stalker/ai_stalker_impl.h"
#include "agent_manager.h"
#include "agent_member_manager.h"
#include "memory_space_impl.h"
#include "ai_object_location.h"
#include "level_graph.h"
#include "agent_enemy_manager.h"
#include "script_game_object.h"

CMemoryManager::CMemoryManager		(CEntityAlive *entity_alive, CSound_UserDataVisitor *visitor)
{
	VERIFY				(entity_alive);
	m_object			= entity_alive ? entity_alive->cast_creature() : NULL;
	m_stalker			= m_object ? m_object->cast_stalker() : NULL;

	if (m_stalker)
		m_visual		= new CVisualMemoryManager(m_stalker);
	else
		m_visual		= new CVisualMemoryManager(m_object);

	m_sound				= new CSoundMemoryManager	(m_object, m_stalker, visitor);
	m_hit				= new CHitMemoryManager		(m_object, m_stalker);
	m_enemy				= new CEnemyManager			(m_object);
	m_item				= new CItemManager			(m_object);
	m_danger			= new CDangerManager		(m_object);
}

Multiplayer::PerceptionClock CMemoryManager::Perception() const noexcept
{
	if (m_stalker && g_pGameLevel)
	{
		return Level().WorkerPerceptionClock();
	}
	return Multiplayer::PerceptionClock(Device.dwTimeGlobal);
}

CMemoryManager::~CMemoryManager		()
{
	xr_delete			(m_visual);
	xr_delete			(m_sound);
	xr_delete			(m_hit);
	xr_delete			(m_enemy);
	xr_delete			(m_item);
	xr_delete			(m_danger);
}

void CMemoryManager::Load			(const char* section)
{
	sound().Load		(section);
	hit().Load			(section);
	enemy().Load		(section);
	item().Load			(section);
	danger().Load		(section);
}

void CMemoryManager::reinit			()
{
	visual().reinit		();
	sound().reinit		();
	hit().reinit		();
	enemy().reinit		();
	item().reinit		();
	danger().reinit		();
}

void CMemoryManager::reload			(const char* section)
{
	visual().reload		(section);
	sound().reload		(section);
	hit().reload		(section);
	enemy().reload		(section);
	item().reload		(section);
	danger().reload		(section);
}

#ifdef _DEBUG
extern bool g_enemy_manager_second_update;
#endif // _DEBUG

void CMemoryManager::update_enemies	(const bool &registered_in_combat)
{
	PROF_EVENT("CMemoryManager::update_enemies");
#ifdef _DEBUG
	g_enemy_manager_second_update	= false;
#endif // _DEBUG
	enemy().update		();

	if (NeedsSquadEnemyDistribution(registered_in_combat))
	{
		m_stalker->agent_manager().enemy().distribute_enemies	();

		if (visual().enabled())
			update		(visual().objects(),true);

		update			(sound().objects(),true);
		update			(hit().objects(),true);

#ifdef _DEBUG
		g_enemy_manager_second_update	= true;
#endif // _DEBUG
		enemy().update	();
	}
}

bool CMemoryManager::NeedsSquadEnemyDistribution(bool Registered) const
{
	if (!Registered || !m_stalker)
	{
		return false;
	}
	const auto* Selected = enemy().selected();
	auto* SelectedStalker = Selected ? const_cast<CEntityAlive*>(Selected)->cast_stalker() : nullptr;
	return !Selected || (SelectedStalker && SelectedStalker->wounded());
}

bool CMemoryManager::RegisteredInCombat() const
{
	return m_stalker && m_stalker->agent_manager().member().registered_in_combat(m_stalker);
}

void CMemoryManager::UpdateObservations(float Seconds)
{
	visual().update(Seconds);
	sound().update();
	hit().update();
}

void CMemoryManager::ReadMemoryCandidates(bool Registered, bool IncludeWorkerAssignments)
{
	enemy().reset();
	item().reset();

	if (visual().enabled())
	{
		update(visual().objects(), true, IncludeWorkerAssignments);
	}
	update(sound().objects(), Registered, IncludeWorkerAssignments);
	update(hit().objects(), Registered, IncludeWorkerAssignments);
}

void CMemoryManager::BeginWorkerEnemySelection()
{
	const bool Registered = RegisteredInCombat();
	ReadMemoryCandidates(Registered, Registered);
	enemy().update();
	if (NeedsSquadEnemyDistribution(Registered))
	{
		m_stalker->agent_manager().enemy().distribute_enemies();
	}
}

void CMemoryManager::FinishWorkerEnemySelection(u64 Tick)
{
	const bool Registered = RegisteredInCombat();
	if (Registered && m_stalker->agent_manager().enemy().WorkerDistributionPublished(Tick))
	{
		ReadMemoryCandidates(true, true);
		enemy().update();
	}
	item().update();
	danger().update();
}

void CMemoryManager::update(float Seconds)
{
	PROF_EVENT("CMemoryManager::update");
	UpdateObservations(Seconds);
	const bool Registered = RegisteredInCombat();
	ReadMemoryCandidates(Registered, false);
	update_enemies(Registered);
	item().update();
	danger().update();
}

void CMemoryManager::enable			(const CObject *object, bool enable)
{
	visual().enable		(object,enable);
	sound().enable		(object,enable);
	hit().enable		(object,enable);
}

template <typename T>
void CMemoryManager::update			(const xr_vector<T> &objects, bool add_enemies, bool IncludeWorkerAssignments)
{
	PROF_EVENT("CMemoryManager::update");
	u64 mask = m_stalker ? m_stalker->agent_manager().member().mask(m_stalker) : 0;

	for (auto& member : objects)
	{
		if (!member.m_enabled)
			continue;
		
		const bool HasEvidence = !m_stalker || member.m_squad_mask.test(mask);
		if (!HasEvidence && !IncludeWorkerAssignments)
			continue;

		if (!member.m_object)
			continue;

		if (member.m_object->getDestroy())
			continue;

		if (!HasEvidence)
		{
			auto* Enemy = const_cast<CGameObject*>(member.m_object)->cast_entity_alive();
			if (Enemy && m_stalker->agent_manager().enemy().AssignedEnemy(Enemy, mask))
			{
				enemy().add(Enemy);
			}
			continue;
		}

		danger().add(member);
		
		if (CEntityAlive* entity_alive = const_cast<CGameObject*>(member.m_object)->cast_entity_alive())
		{
			bool AddEnemy = add_enemies;
			if constexpr (std::is_same_v<T, CHitObject>)
			{
				AddEnemy |= m_stalker && member.m_amount > 0.f && entity_alive->ID() == hit().last_hit_object_id();
			}
			if (AddEnemy && enemy().add(entity_alive))
			{
				continue;
			}

			const CAI_Stalker* stalker = entity_alive->cast_stalker();
		if (m_stalker && stalker)
			continue;
		}

		item().add(member.m_object);
	}
}

CMemoryInfo CMemoryManager::memory(const CObject* object) const
{
	CMemoryInfo						result;
	if (!this->object().g_Alive())
		return						(result);

	u64 level_time = 0;
	const CGameObject* game_object = object ? const_cast<CObject*>(object)->cast_game_object() : nullptr;
	VERIFY(game_object);
	u64 mask = m_stalker ? m_stalker->agent_manager().member().mask(m_stalker) : u64(-1);

	{
		xr_vector<CVisibleObject>::const_iterator	I = std::find(visual().objects().begin(), visual().objects().end(), CMemoryObject::object_id(object));
		if (visual().objects().end() != I) {
			(CMemoryObject&)result = (CMemoryObject&)(*I);
			result.visible((*I).visible(mask));
			result.m_visual_info				= true;
			level_time							= I->Observation().Time;
			VERIFY(result.m_object);
		}
	}

	{
		xr_vector<CSoundObject>::const_iterator	I = std::find(sound().objects().begin(), sound().objects().end(), CMemoryObject::object_id(object));
		if ((sound().objects().end() != I) && (level_time < I->Observation().Time)) {
			(CMemoryObject&)result = (CMemoryObject&)(*I);
			result.m_sound_info						= true;
			level_time								= I->Observation().Time;
			VERIFY(result.m_object);
		}
	}
	
	{
		xr_vector<CHitObject>::const_iterator	I = std::find(hit().objects().begin(), hit().objects().end(), CMemoryObject::object_id(object));
		if ((hit().objects().end() != I) && (level_time < I->Observation().Time)) {
			(CMemoryObject&)result = (CMemoryObject&)(*I);
			result.m_object							= game_object;
			result.m_hit_info						= true;
			VERIFY(result.m_object);
		}
	}

	return		(result);
}

u32 CMemoryManager::memory_time(const CObject* Object) const
{
	if (!object().g_Alive())
	{
		return 0;
	}

	const u16 Id = CMemoryObject::object_id(Object);
	Multiplayer::PerceptionStamp Latest{};
	const auto Consider = [&](const auto& Observations) {
		const auto Entry = std::find(Observations.begin(), Observations.end(), Id);
		if (Entry != Observations.end() && Entry->Observation().Time > Latest.Time)
		{
			Latest = Entry->Observation();
		}
	};

	Consider(visual().objects());
	Consider(sound().objects());
	Consider(hit().objects());
	return Latest.FrameTime;
}

Fvector CMemoryManager::memory_position	(const CObject *object) const
{
	u64 time = 0;
	Fvector				result = Fvector().set(0.f,0.f,0.f);
	if (!this->object().g_Alive())
		return			(result);

	const CGameObject	*game_object = object ? const_cast<CObject*>(object)->cast_game_object() : NULL;
	VERIFY				(game_object);

	{
		xr_vector<CVisibleObject>::const_iterator	I = std::find(visual().objects().begin(),visual().objects().end(), CMemoryObject::object_id(object));
		if (visual().objects().end() != I) {
			time		= I->Observation().Time;
			result		= (*I).m_object_params.m_position;
		}
	}

	{
		xr_vector<CSoundObject>::const_iterator	I = std::find(sound().objects().begin(),sound().objects().end(), CMemoryObject::object_id(object));
		if ((sound().objects().end() != I) && (time < I->Observation().Time)) {
			time		= I->Observation().Time;
			result		= (*I).m_object_params.m_position;
		}
	}
	
	{
		xr_vector<CHitObject>::const_iterator	I = std::find(hit().objects().begin(),hit().objects().end(), CMemoryObject::object_id(object));
		if ((hit().objects().end() != I) && (time < I->Observation().Time)) {
			time		= I->Observation().Time;
			result		= (*I).m_object_params.m_position;
		}
	}

	return				(result);
}

void CMemoryManager::remove_links	(CObject *object)
{
	if (m_object->g_Alive()) {
		visual().remove_links	(object);
		sound().remove_links	(object);
		hit().remove_links		(object);
	}

	danger().remove_links		(object);
	enemy().remove_links		(object);
	item().remove_links			(object);
}

void CMemoryManager::on_restrictions_change	()
{
	if (!m_object->g_Alive())
		return;

//	danger().on_restrictions_change	();
//	enemy().on_restrictions_change	();
	item().on_restrictions_change	();
}

void CMemoryManager::make_object_visible_somewhen	(const CEntityAlive *enemy)
{
	if (!enemy || enemy->getDestroy()) // safety check if enemy disappears (usual scenario for fast fight command)
		return;

	u64				mask = stalker().agent_manager().member().mask(&stalker());
	MemorySpace::CVisibleObject	*obj = visual().visible_object(enemy);

	bool						prev = obj ? obj->visible(mask) : false;
	visual().add_visible_object	(enemy,.001f,true);
	MemorySpace::CVisibleObject	*obj1 = object().memory().visual().visible_object(enemy);
	VERIFY						(obj1);
//	if (obj1)
//		Msg						("[%6d] make_object_visible_somewhen [%s] = %x",Device.dwTimeGlobal,*enemy->cName(),obj1->m_squad_mask.get());
	obj1->visible				(mask,prev);
}

void CMemoryManager::save							(NET_Packet &packet) const
{
	visual().save				(packet);
	sound().save				(packet);
	hit().save					(packet);
	danger().save				(packet);
}

void CMemoryManager::load							(IReader &packet)
{
	visual().load				(packet);
	sound().load				(packet);
	hit().load					(packet);
	danger().load				(packet);
}

// we do this due to the limitation of client spawn manager
// should be revisited from the acrhitectural point of view
void CMemoryManager::on_requested_spawn				(CObject *object)
{
	visual().on_requested_spawn	(object);
	sound().on_requested_spawn	(object);
	hit().on_requested_spawn	(object);
}
