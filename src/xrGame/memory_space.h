////////////////////////////////////////////////////////////////////////////
//	Module 		: memory_space.h
//	Created 	: 25.12.2003
//  Modified 	: 25.12.2003
//	Author		: Dmitriy Iassenev
//	Description : Memory space
////////////////////////////////////////////////////////////////////////////

#pragma once

#include "../xrSound/ai_sounds.h"
#include "Multiplayer/PerceptionClock.h"
#include "xrServer_Space.h"
#include "alife_space.h"
#include "../xrScripts/script_export_space.h"

#define USE_STALKER_VISION_FOR_MONSTERS

class CEntityAlive;
class CGameObject;

namespace MemorySpace 
{
	struct CNotYetVisibleObject
	{
		const CGameObject* m_object;
		float m_value;
		u64   m_update_time;
		u32   m_prev_time;
	};

	struct SObjectParams 
	{
		u32     m_level_vertex_id;
		Fvector m_position;
	};

	struct CObjectParams :
		public SObjectParams 
	{
		IC void fill(const CGameObject* game_object);
	};

	struct SMemoryObject
	{
		// Lua compares these frame timestamps with time_global().
		u32  m_level_time;
		u32  m_last_level_time;
		bool m_enabled;

		SMemoryObject() :
			m_level_time(0),
			m_last_level_time(0),
			m_enabled(true)
		{
		}

		[[nodiscard]] Multiplayer::PerceptionStamp Observation() const noexcept { return {ObservedAt, m_level_time}; }
		[[nodiscard]] Multiplayer::PerceptionStamp PreviousObservation() const noexcept { return {PreviouslyObservedAt, m_last_level_time}; }

		void SetObservations(Multiplayer::PerceptionStamp Current, Multiplayer::PerceptionStamp Previous) noexcept
		{
			ObservedAt = Current.Time;
			PreviouslyObservedAt = Previous.Time;
			m_level_time = Current.FrameTime;
			m_last_level_time = Previous.FrameTime;
		}

		void Observe(Multiplayer::PerceptionStamp Now) noexcept
		{
			SetObservations(Now, Observation());
			m_enabled = true;
		}

	private:
		u64 ObservedAt = 0;
		u64 PreviouslyObservedAt = 0;
	};

	struct CMemoryObject :
		public SMemoryObject
	{
		const CGameObject* m_object;
		CObjectParams m_object_params;
		CObjectParams m_self_params;
		Flags64 m_squad_mask;

		IC			CMemoryObject();
		    bool	operator==(u16 id) const; 
	 static u16		object_id(const CObject* object);
		IC	void	fill(const CGameObject* game_object, const CGameObject* self, const u64& mask, Multiplayer::PerceptionStamp Now);
	};

	struct CVisibleObject : 
		CMemoryObject 
	{
		using inherited = CMemoryObject;
		Flags64 m_visible;

	public:
		IC CVisibleObject()
		{
			m_visible.zero();
		}

		IC bool visible(const u64& mask) const
		{
			return (!!m_visible.test(mask));
		}

		IC void visible(const u64& mask, bool value)
		{
			m_visible.set(mask, value ? true : false);
		}

		IC void fill(const CGameObject* game_object, const CGameObject* self, const u64& mask, const u64& visibility_mask, Multiplayer::PerceptionStamp Now)
		{
			inherited::fill(game_object, self, mask, Now);
			m_visible.set(visibility_mask, true);
		}
	};

	struct CHitObject : 
		public CMemoryObject
	{
		Fvector m_direction;
		u16     m_bone_index;
		float   m_amount;
	};

	struct CSoundObject : 
		public CMemoryObject
	{
		ESoundTypes m_sound_type;
		float       m_power;

		IC void fill(const CGameObject* game_object, const CGameObject* self, const ESoundTypes sound_type, const float sound_power, const u64& mask, Multiplayer::PerceptionStamp Now)
		{
			CMemoryObject::fill(game_object, self, mask, Now);
			m_sound_type = sound_type;
			m_power = sound_power;
		}

		IC int	sound_type() const
		{
			return (int(m_sound_type));
		}
	};

	struct CMemoryInfo : 
		public CVisibleObject 
	{
		bool m_visual_info;
		bool m_sound_info;
		bool m_hit_info;

		CMemoryInfo()
		{
			m_visual_info = false;
			m_sound_info = false;
			m_hit_info = false;
		}
		DECLARE_SCRIPT_REGISTER_FUNCTION
	};

	struct SLevelTimePredicate 
	{
		bool operator()(const CMemoryObject& object1, const CMemoryObject& object2) const
		{
			return object1.Observation().Time < object2.Observation().Time;
		}
	};
};

using namespace MemorySpace;