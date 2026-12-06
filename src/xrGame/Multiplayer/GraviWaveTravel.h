#pragma once

#include "../../xrCore/ScalarTypes.h"

#include <optional>

namespace Multiplayer
{
struct GraviWaveParams
{
	// Metres per second.
	float Speed = 0.f;
	// The shortest move in metres.
	float Step = 0.f;
};

// How far a burer's gravi wave has travelled along the line from its origin to its aim point. The wave holds until the
// time since it last moved covers a step and then jumps the whole distance. It ends on the first update after it passes
// the aim point, when it strikes, or when its target leaves the level. Times are monster milliseconds.
class GraviWaveTravel
{
public:
	// Length is the distance from the origin to the aim point.
	void Launch(u32 Now, float Length, u16 Target) noexcept
	{
		Aim = Target;
		PathLength = Length;
		Distance = 0.f;
		LastMove = Now;
	}

	void Stop() noexcept { Aim.reset(); }

	// The object left the level, so a later object with its ID is safe from this wave.
	void Forget(u16 Id) noexcept
	{
		if (Aim == Id)
		{
			Stop();
		}
	}

	// Strike(float Travelled) traces from the next position and returns whether the wave reached its target there,
	// which ends the wave. Pulse(float Travelled) presents the wave and pushes objects at its new position.
	template <class StrikeFn, class PulseFn>
	void Advance(u32 Now, const GraviWaveParams& Params, StrikeFn&& Strike, PulseFn&& Pulse)
	{
		if (!Aim)
		{
			return;
		}
		if (Distance > PathLength)
		{
			Stop();
			return;
		}

		// An earlier reading is no wait at all.
		const u32 Elapsed = Now > LastMove ? Now - LastMove : 0;
		const float Move = static_cast<float>(Elapsed) * Params.Speed / 1000.f;
		if (Move < Params.Step)
		{
			return;
		}

		const float Next = Distance + Move;
		if (Strike(Next))
		{
			Stop();
			return;
		}
		Distance = Next;
		LastMove = Now;
		Pulse(Distance);
	}

	[[nodiscard]] bool Active() const noexcept { return Aim.has_value(); }
	[[nodiscard]] std::optional<u16> Target() const noexcept { return Aim; }
	[[nodiscard]] float Travelled() const noexcept { return Distance; }

private:
	std::optional<u16> Aim;
	float PathLength = 0.f;
	float Distance = 0.f;
	u32 LastMove = 0;
};
} // namespace Multiplayer
