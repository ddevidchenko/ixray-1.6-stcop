#pragma once

#include "../../xrCore/ScalarTypes.h"

#include <optional>

namespace Multiplayer
{
// What the level that runs a controller's psy tube does with it besides the simulation.
struct ControllerTubeRoles
{
	// The level presents the cues to its own player.
	bool PresentHere = false;
	// The level broadcasts the cues to its clients, which present them to the target.
	bool Broadcast = false;
	// The level owns the target's body and pushes it at the glide.
	bool PushHere = false;
	// The level hides the target's weapon during the glide.
	bool BlockWeapon = false;
	// The Gunslinger mode turns the target's weapon on them.
	bool Suicide = false;

	bool operator==(const ControllerTubeRoles&) const = default;
};

// A single-player level simulates the tube on its own player and presents it there. A legacy multiplayer server
// broadcasts the cues; the target's client presents them and pushes its own body, and the weapon block reaches it as a
// player event. A worker pushes the survivor body it simulates. It does not route the weapon block, and its broadcast
// reaches no co-op client yet. The suicide mode reads the level's own player, so it runs only in single player.
[[nodiscard]] constexpr ControllerTubeRoles ResolveControllerTubeRoles(bool SinglePlayer, bool Worker, bool SuicideEnabled) noexcept
{
	if (SinglePlayer)
	{
		return {true, false, true, true, SuicideEnabled};
	}
	return {false, true, Worker, !Worker, false};
}

// Presentation cues of one tube. The values travel in GE_CONTROLLER_PSY_FIRE.
enum class ControllerTubeCue : u8
{
	// The controller starts preparing.
	Prepare = 0,
	// The target is pulled into the tube.
	Glide = 1,
	// The tube strikes and the target's view comes back.
	Strike = 2,
	// The pull ends before the strike.
	Hit = 3,
	// The tube ends, struck or not.
	Release = 4,
};

// What the next psy attack animation of a tube starts.
enum class ControllerTubeStep : u8
{
	Glide,
	Hit,
	Strike,
	Finish,
};

// One controller's psy tube: its target, its animation stage, whether it hid the target's weapon, and the cooldown
// from its last strike on the monster clock.
class ControllerTube
{
public:
	// A new life has no tube and may start one at once.
	void Reset() noexcept
	{
		Held.reset();
		LastStrike.reset();
		Index = 0;
		Blocked = false;
	}

	// The delay must pass strictly since the last strike. An earlier clock measures no time.
	[[nodiscard]] bool Ready(u32 Now, u32 Delay) const noexcept
	{
		if (!LastStrike)
		{
			return true;
		}
		const s32 Elapsed = static_cast<s32>(Now - *LastStrike);
		return Elapsed > 0 && static_cast<u32>(Elapsed) > Delay;
	}

	[[nodiscard]] bool Active() const noexcept { return Held.has_value(); }
	[[nodiscard]] std::optional<u16> Target() const noexcept { return Held; }
	// The psy attack animation that plays now.
	[[nodiscard]] u8 Stage() const noexcept { return Index; }

	void Start(u16 Id) noexcept
	{
		Held = Id;
		Index = 0;
		Blocked = false;
	}

	// The animation of the current stage ended. The tube moves to the next one, and after the last it finishes.
	[[nodiscard]] ControllerTubeStep AnimationEnd() noexcept
	{
		if (!Held || Index >= LastStage)
		{
			return ControllerTubeStep::Finish;
		}
		++Index;
		return Index == 1 ? ControllerTubeStep::Glide : Index == 2 ? ControllerTubeStep::Hit : ControllerTubeStep::Strike;
	}

	// The glide hid the target's weapon.
	void Block() noexcept { Blocked = Held.has_value(); }

	void Strike(u32 Now) noexcept { LastStrike = Now; }

	// Ends the tube and tells whether the target's weapon must come back.
	[[nodiscard]] bool Finish() noexcept
	{
		const bool Unblock = Held && Blocked;
		Held.reset();
		Index = 0;
		Blocked = false;
		return Unblock;
	}

private:
	static constexpr u8 LastStage = 3;

	std::optional<u16> Held;
	std::optional<u32> LastStrike;
	u8 Index = 0;
	bool Blocked = false;
};

// One controller at a time holds a player in its tube. A holder that no longer runs a tube on that player has let go.
[[nodiscard]] constexpr bool ControllerTubeTargetFree(std::optional<u16> Holder, u16 Self, bool HolderHolds) noexcept
{
	return !Holder || *Holder == Self || !HolderHolds;
}
} // namespace Multiplayer
