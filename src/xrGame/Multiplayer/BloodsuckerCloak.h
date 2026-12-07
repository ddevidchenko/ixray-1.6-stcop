#pragma once

#include "../../xrCore/ScalarTypes.h"

#include <optional>

namespace Multiplayer
{
// How much of a bloodsucker shows. The values match CAI_Bloodsucker::visibility_t, which scripts read.
enum class BloodsuckerVisibility : s8
{
	Unset = -1,
	None = 0,
	Partial = 1,
	Full = 2,
};

// What a cloak change asks of the level besides the simulation.
struct BloodsuckerCloakCues
{
	// The change-visibility sound, which creatures hear on every level.
	bool Sound = false;
	// The model to present: the predator when true, the default model when false.
	std::optional<bool> ShowPredator;

	bool operator==(const BloodsuckerCloakCues&) const = default;
};

// The authored radii and the minimum time between visibility changes.
struct BloodsuckerVisibilityRules
{
	float FullRadius = 0.f;
	float PartialRadius = 0.f;
	u32 ChangeDelay = 0;
};

// A runaway shows partially for its first 500 ms and hides until 3 s have passed.
inline constexpr u32 BloodsuckerRunawayPartialTime = 500;
inline constexpr u32 BloodsuckerRunawayTime = 3000;

// The level a bloodsucker asks for: full view when dead or without an enemy, the runaway windows, then the enemy's
// distance with the radii included. Times read a wrapping clock, so an earlier clock is past the runaway.
[[nodiscard]] constexpr BloodsuckerVisibility SelectBloodsuckerVisibility(bool Alive, u32 Now, std::optional<u32> RunawayStart,
	std::optional<float> EnemyDistance, float FullRadius, float PartialRadius) noexcept
{
	if (!Alive)
	{
		return BloodsuckerVisibility::Full;
	}
	if (RunawayStart)
	{
		const u32 Elapsed = Now - *RunawayStart;
		if (Elapsed < BloodsuckerRunawayPartialTime)
		{
			return BloodsuckerVisibility::Partial;
		}
		if (Elapsed < BloodsuckerRunawayTime)
		{
			return BloodsuckerVisibility::None;
		}
	}
	if (!EnemyDistance)
	{
		return BloodsuckerVisibility::Full;
	}
	if (*EnemyDistance <= FullRadius)
	{
		return BloodsuckerVisibility::Full;
	}
	return *EnemyDistance <= PartialRadius ? BloodsuckerVisibility::Partial : BloodsuckerVisibility::None;
}

// Everything that hides a bloodsucker. The visibility level decides whether creatures see it and whether it is drawn,
// the cloak gives it the invisible gait, the predator is its see-through model, and concealment hides the object
// outright for scripts and the alien mode. Changes return the cues that the level presents.
class BloodsuckerCloak
{
public:
	using Cues = BloodsuckerCloakCues;

	// The level that scripts and creatures read: a forced level wins over the current one.
	[[nodiscard]] BloodsuckerVisibility Level() const noexcept { return Forced != BloodsuckerVisibility::Unset ? Forced : Current; }
	[[nodiscard]] BloodsuckerVisibility CurrentLevel() const noexcept { return Current; }
	[[nodiscard]] bool SeenByAI() const noexcept { return Level() == BloodsuckerVisibility::Full; }
	[[nodiscard]] bool Rendered() const noexcept { return Current != BloodsuckerVisibility::None; }
	[[nodiscard]] bool Cloaked() const noexcept { return InCloak; }
	[[nodiscard]] bool Predator() const noexcept { return ShowsPredator; }
	[[nodiscard]] bool Concealed() const noexcept { return IsConcealed; }
	// Hidden enough to ignore hits, for bloodsuckers authored to be invulnerable while invisible.
	[[nodiscard]] bool Invulnerable() const noexcept
	{
		return ShowsPredator || Current == BloodsuckerVisibility::None || (InCloak && IsConcealed);
	}

	// Asks for the level the enemy's distance and the runaway select.
	[[nodiscard]] Cues Update(bool Alive, std::optional<float> EnemyDistance, u32 Now, const BloodsuckerVisibilityRules& Rules) noexcept
	{
		return Request(SelectBloodsuckerVisibility(Alive, Now, Runaway, EnemyDistance, Rules.FullRadius, Rules.PartialRadius), Now,
			Rules.ChangeDelay);
	}

	// Changes the level unless it is current or the last change was less than Delay ago. A forced level replaces Wanted.
	[[nodiscard]] Cues Request(BloodsuckerVisibility Wanted, u32 Now, u32 Delay) noexcept
	{
		if (Forced != BloodsuckerVisibility::Unset)
		{
			Wanted = Forced;
		}
		if (Wanted == BloodsuckerVisibility::Unset || Wanted == Current || Now - LastChange < Delay)
		{
			return {};
		}
		return Enter(Wanted, Now);
	}

	// Scripts force a level until they force Unset.
	[[nodiscard]] Cues Force(BloodsuckerVisibility Wanted, u32 Now, u32 Delay) noexcept
	{
		Forced = Wanted;
		return Request(Wanted, Now, Delay);
	}

	// A legacy client follows the level its server sends, at once.
	[[nodiscard]] Cues Sync(BloodsuckerVisibility Wanted, u32 Now) noexcept
	{
		return Level() == Wanted ? Cues{} : Enter(Wanted, Now);
	}

	[[nodiscard]] Cues EnterCloak() noexcept
	{
		InCloak = true;
		return StartPredator();
	}

	[[nodiscard]] Cues LeaveCloak() noexcept
	{
		InCloak = false;
		return StopPredator();
	}

	[[nodiscard]] Cues StartPredator() noexcept
	{
		if (Pin == PinnedModel::Default)
		{
			return {};
		}
		if (Pin == PinnedModel::Predator)
		{
			ShowsPredator = false;
		}
		return ShowPredator(true);
	}

	[[nodiscard]] Cues StopPredator() noexcept
	{
		if (Pin == PinnedModel::Predator)
		{
			return {};
		}
		if (Pin == PinnedModel::Default)
		{
			ShowsPredator = true;
		}
		return ShowPredator(false);
	}

	// Keeps one model shown, as the drag jump does with the predator; the pinned model shows again even when shown.
	[[nodiscard]] Cues PinPredator(bool Shown) noexcept
	{
		Pin = Shown ? PinnedModel::Predator : PinnedModel::Default;
		return Shown ? StartPredator() : StopPredator();
	}

	void Conceal() noexcept
	{
		InCloak = true;
		IsConcealed = true;
	}

	void Reveal() noexcept
	{
		InCloak = false;
		IsConcealed = false;
	}

	// A corpse is revealed and leaves its cloak.
	[[nodiscard]] Cues ReleaseCorpse() noexcept
	{
		IsConcealed = false;
		return InCloak ? LeaveCloak() : Cues{};
	}

	void StartRunaway(u32 Now) noexcept { Runaway = Now; }
	void ClearRunaway() noexcept { Runaway.reset(); }

	// A new life keeps the level and its delay.
	void Reset() noexcept
	{
		Forced = BloodsuckerVisibility::Unset;
		Pin = PinnedModel::None;
		Runaway.reset();
		InCloak = false;
		ShowsPredator = false;
		IsConcealed = false;
	}

private:
	enum class PinnedModel : u8
	{
		None,
		Predator,
		Default,
	};

	[[nodiscard]] Cues Enter(BloodsuckerVisibility Wanted, u32 Now) noexcept
	{
		LastChange = Now;
		Current = Wanted;
		if (Wanted == BloodsuckerVisibility::Full)
		{
			return LeaveCloak();
		}
		if (Wanted == BloodsuckerVisibility::Partial)
		{
			return EnterCloak();
		}
		return {true, std::nullopt};
	}

	[[nodiscard]] Cues ShowPredator(bool Shown) noexcept
	{
		if (ShowsPredator == Shown)
		{
			return {};
		}
		ShowsPredator = Shown;
		return {true, Shown};
	}

	BloodsuckerVisibility Current = BloodsuckerVisibility::Unset;
	BloodsuckerVisibility Forced = BloodsuckerVisibility::Unset;
	u32 LastChange = 0;
	std::optional<u32> Runaway;
	PinnedModel Pin = PinnedModel::None;
	bool InCloak = false;
	bool ShowsPredator = false;
	bool IsConcealed = false;
};
}
