#pragma once

#include "../../xrCore/ScalarTypes.h"

#include <algorithm>
#include <span>
#include <vector>

namespace Multiplayer
{
struct ControllerAuraParams
{
	float Radius = 0.f;
	// From entering the aura, and from each effector, to the next effector.
	u32 HitDelay = 0;
	// From an effector to its hit.
	u32 EffectorDelay = 0;
};

// A player that a controller's aura measured on a scheduled turn.
struct ControllerAuraPresence
{
	u16 Id = 0;
	float Distance = 0.f;
};

enum class ControllerAuraPulse : u8
{
	// The player sees the aura's hit effector.
	Effector,
	// The player takes the aura's telepathic hit.
	Hit,
};

// The players inside one controller's psy aura and where each stands in its cycle. A player strictly inside the radius
// on a scheduled turn starts a cycle at that turn. Each update moves a player's cycle by at most one phase: the effector
// strictly after the hit delay, then the hit strictly after the effector delay, and the next effector counts from the
// previous one. A player who leaves the radius or is no longer measured starts over.
class ControllerAuraExposures
{
public:
	void Measure(u32 Now, std::span<const ControllerAuraPresence> Players, float Radius)
	{
		std::vector<Exposure> Next;
		Next.reserve(Players.size());
		for (const ControllerAuraPresence& Player : Players)
		{
			if (!(Player.Distance < Radius))
			{
				continue;
			}
			const auto Found = std::ranges::find(Exposures, Player.Id, &Exposure::Id);
			Next.push_back(Found != Exposures.end() ? *Found : Exposure{Player.Id, Now, false});
		}
		std::ranges::sort(Next, {}, &Exposure::Id);
		Exposures = std::move(Next);
	}

	template <typename Callback>
	void Advance(u32 Now, const ControllerAuraParams& Params, Callback&& OnPulse)
	{
		for (Exposure& Player : Exposures)
		{
			const s32 Elapsed = static_cast<s32>(Now - Player.Since);
			if (!Player.Striking)
			{
				if (Elapsed > 0 && static_cast<u32>(Elapsed) > Params.HitDelay)
				{
					Player.Since = Now;
					Player.Striking = true;
					OnPulse(Player.Id, ControllerAuraPulse::Effector);
				}
			}
			else if (Elapsed > 0 && static_cast<u32>(Elapsed) > Params.EffectorDelay)
			{
				Player.Striking = false;
				OnPulse(Player.Id, ControllerAuraPulse::Hit);
			}
		}
	}

	[[nodiscard]] bool Exposed(u16 Id) const
	{
		return std::ranges::find(Exposures, Id, &Exposure::Id) != Exposures.end();
	}

	void Reset() noexcept { Exposures.clear(); }

private:
	struct Exposure
	{
		u16 Id = 0;
		// When the player entered, or when its last effector started.
		u32 Since = 0;
		bool Striking = false;
	};

	std::vector<Exposure> Exposures;
};
} // namespace Multiplayer
