#pragma once

#include "../../xrCore/ScalarTypes.h"

#include <algorithm>
#include <cmath>

namespace Multiplayer
{
// How a bloodsucker holds the player its vampire attack bites.
enum class VampireHold : u8
{
	// CControlledActor takes the player's input and turns its camera.
	InputHandler,
	// The player's SurvivorRestraint takes its movement, weapons and view on worker ticks.
	Restraint,
};

// What the level that runs a bloodsucker's vampire attack does besides the simulation.
struct VampireRoles
{
	VampireHold Hold = VampireHold::InputHandler;
	// The level presents the grasp and the release to its own player: HUD, weapon and inventory block.
	bool PresentHere = false;
	// The level tells the target's client to present the grasp and the release.
	bool Broadcast = false;

	bool operator==(const VampireRoles&) const = default;
};

// A single-player level holds its own player and presents the grasp there. A legacy multiplayer server holds its client's
// actor and sends the start and stop events, and the client presents the grasp. A worker restrains the survivor it
// simulates; it has no player of its own, and no co-op client presents the grasp yet.
[[nodiscard]] constexpr VampireRoles ResolveVampireRoles(bool SinglePlayer, bool Worker) noexcept
{
	if (SinglePlayer)
	{
		return {VampireHold::InputHandler, true, false};
	}
	if (Worker)
	{
		return {VampireHold::Restraint, false, false};
	}
	return {VampireHold::InputHandler, false, true};
}

// A bloodsucker's want to feed, which grows by its authored speed per second of its updates.
class VampireHunger
{
public:
	[[nodiscard]] float Value() const noexcept { return Level; }

	// Full within the native epsilon, so a sum that falls a rounding error short still wants.
	[[nodiscard]] bool Wants() const noexcept { return std::fabs(Level - 1.f) < Epsilon; }

	void Grow(float Speed, float Seconds) noexcept { Level = std::clamp(Level + Speed * std::max(Seconds, 0.f), 0.f, 1.f); }

	void Satisfy() noexcept { Level = 0.f; }

private:
	static constexpr float Epsilon = 0.00001f;

	float Level = 0.f;
};
}
