#pragma once

#include "../../xrCore/ScalarTypes.h"

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

namespace Multiplayer
{
// Health loss factors of an object thrown by telekinesis, one per single-player difficulty.
struct TelekineticHitFactors
{
	float Novice = 0.f;
	float Stalker = 0.f;
	float Veteran = 0.f;
	float Master = 0.f;

	[[nodiscard]] constexpr float ForDifficulty(u32 Difficulty) const noexcept
	{
		switch (Difficulty)
		{
			case 0:
				return Novice;
			case 1:
				return Stalker;
			case 2:
				return Veteran;
			case 3:
				return Master;
		}
		return 0.f;
	}

	bool operator==(const TelekineticHitFactors&) const = default;
};

enum class TelekineticTarget : u8
{
	Other,
	Actor,
	Stalker,
};

// The body a thrown object touched first.
struct TelekineticContact
{
	TelekineticTarget Target = TelekineticTarget::Other;
	bool Collides = true;
	bool Alive = true;
	bool Invulnerable = false;
	// A map worker has no local player.
	bool Worker = false;
	bool LocalActor = false;
	bool GodMode = false;
	u32 Difficulty = 0;
};

struct TelekineticImpact
{
	// Scales the target's maximum health.
	float HealthFactor = 0.f;
	// The struck player pays stamina first.
	bool DrainsStamina = false;
	// The local player may drop the active item and play a kick animation.
	bool LocalReaction = false;

	[[nodiscard]] constexpr bool Hits() const noexcept { return HealthFactor > 0.f; }
	bool operator==(const TelekineticImpact&) const = default;
};

// Players take the factor of the current difficulty and stalkers the stalker factor. God mode protects only the local
// player, and only the local player on an ordinary level reacts on its HUD.
[[nodiscard]] constexpr TelekineticImpact ResolveTelekineticImpact(
	const TelekineticHitFactors& Factors, const TelekineticContact& Contact
) noexcept
{
	if (!Contact.Collides || !Contact.Alive || Contact.Invulnerable || Contact.Target == TelekineticTarget::Other)
	{
		return {};
	}

	const bool Player = Contact.Target == TelekineticTarget::Actor;
	const bool LocalPlayer = Player && Contact.LocalActor && !Contact.Worker;
	if (LocalPlayer && Contact.GodMode)
	{
		return {};
	}

	const float Factor = Player ? Factors.ForDifficulty(Contact.Difficulty) : Factors.Stalker;
	if (Factor <= 0.f)
	{
		return {};
	}
	return {Factor, Player, LocalPlayer};
}

[[nodiscard]] constexpr std::optional<float> DrainedStamina(float Stamina, float Loss) noexcept
{
	if (Stamina > Loss)
	{
		return Stamina - Loss;
	}
	return {};
}

// Objects that telekinesis threw keep their impact until their first contact, so the impact outlives the hold that
// threw them. Retiring an object drops its impact, so a later object with the same ID cannot inherit it.
class TelekineticImpactLedger
{
public:
	void Arm(u16 ObjectId, const TelekineticHitFactors& Factors)
	{
		if (auto* Armed = Find(ObjectId))
		{
			Armed->Factors = Factors;
			return;
		}
		Impacts.push_back({ObjectId, Factors});
	}

	[[nodiscard]] std::optional<TelekineticHitFactors> Resolve(u16 ObjectId)
	{
		const auto* Armed = Find(ObjectId);
		if (!Armed)
		{
			return {};
		}

		const auto Factors = Armed->Factors;
		(void)Retire(ObjectId);
		return Factors;
	}

	bool Retire(u16 ObjectId)
	{
		return std::erase_if(Impacts, [ObjectId](const Impact& Armed)
							 { return Armed.ObjectId == ObjectId; }) > 0;
	}

	// Detaches every armed object once, in arm order.
	template <class Detach>
	void Clear(Detach DetachObject)
	{
		const auto Armed = std::exchange(Impacts, {});
		for (const auto& Impact : Armed)
		{
			DetachObject(Impact.ObjectId);
		}
	}

	[[nodiscard]] bool Empty() const noexcept { return Impacts.empty(); }

private:
	struct Impact
	{
		u16 ObjectId;
		TelekineticHitFactors Factors;
	};

	[[nodiscard]] Impact* Find(u16 ObjectId)
	{
		const auto Found = std::ranges::find(Impacts, ObjectId, &Impact::ObjectId);
		return Found == Impacts.end() ? nullptr : &*Found;
	}

	std::vector<Impact> Impacts;
};
} // namespace Multiplayer
