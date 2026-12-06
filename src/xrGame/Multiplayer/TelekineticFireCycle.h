#pragma once

#include "../../xrCore/ScalarTypes.h"

#include <algorithm>

namespace Multiplayer
{
enum class TelekineticFireCommand : u8
{
	Hold,
	Start,
	Stop,
};

struct TelekineticFireStep
{
	// Monster time in milliseconds.
	u32 Now = 0;
	// The weapon is loaded and traces the enemy.
	bool CanShoot = false;
	// The weapon is firing.
	bool Working = false;
	u32 ShotInterval = 0;
	u32 MagazineSize = 0;
};

// Bursts and pauses last up to a third of the magazine, and never fewer than one shot.
[[nodiscard]] constexpr u32 TelekineticBurstLimit(u32 MagazineSize) noexcept
{
	return std::max(2u, MagazineSize / 3);
}

// Alternates the bursts and pauses of a weapon that telekinesis holds. The owner runs it once per update and sends the
// command to the weapon.
class TelekineticFireCycle
{
public:
	// Draw receives the burst limit and returns a shot count below it.
	template <class Draw>
	[[nodiscard]] TelekineticFireCommand Advance(const TelekineticFireStep& Step, Draw&& DrawShots)
	{
		if (!Step.CanShoot)
		{
			Begin(Step.Now, 0);
			return TelekineticFireCommand::Stop;
		}
		if (Step.Now < Next)
		{
			return TelekineticFireCommand::Hold;
		}

		const u32 Shots = std::max(1u, static_cast<u32>(DrawShots(TelekineticBurstLimit(Step.MagazineSize))));
		Begin(Step.Now, Step.Now + Step.ShotInterval * Shots);
		return Step.Working ? TelekineticFireCommand::Stop : TelekineticFireCommand::Start;
	}

	[[nodiscard]] u32 PhaseStart() const noexcept { return Start; }
	[[nodiscard]] u32 NextPhase() const noexcept { return Next; }

private:
	void Begin(u32 Now, u32 Due) noexcept
	{
		Start = Now;
		Next = Due;
	}

	u32 Start = 0;
	u32 Next = 0;
};
} // namespace Multiplayer
