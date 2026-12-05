#pragma once

#include "../../xrCore/_stl_extensions_nonalloc.h"
#include "AuthoritativeMap.h"
#include "WorkerCombatScores.h"

#include <algorithm>
#include <bit>
#include <limits>
#include <optional>
#include <unordered_map>

namespace Multiplayer
{
using WorkerTargetPosition = xr_array<f32, 3>;

// One map-local pair per observed character, captured once after the solver.
class WorkerTargetHistory
{
public:
	template <class Collect>
	[[nodiscard]] bool Capture(const AuthoritativeMap& Authority, u64 Tick, Collect ReadPositions) noexcept
	{
		const auto Phase = Authority.ActiveTickPhase();
		if (!Phase || Phase->Phase != TickPhase::PoseHistory || Phase->Tick != Tick || Tick <= CapturedTick || Capturing)
		{
			return false;
		}

		Capturing = true;
		ReadPositions([&](WorkerCombatant Life, const WorkerTargetPosition& Position, u32 PositionRevision) {
			return Record(Tick, Life, Position, PositionRevision);
		});
		std::erase_if(Samples, [Tick](const auto& Entry) { return Entry.second.Tick != Tick; });
		CapturedTick = Tick;
		Capturing = false;
		return true;
	}

	[[nodiscard]] std::optional<WorkerTargetPosition> Lead(const AuthoritativeMap& Authority, WorkerCombatant Life,
		u32 PositionRevision) const noexcept
	{
		const auto Phase = Authority.ActiveTickPhase();
		if (!Phase || Phase->Phase != TickPhase::PoseHistory || Phase->Tick != CapturedTick)
		{
			return {};
		}

		const auto Entry = Samples.find(Life.Id);
		if (Entry == Samples.end() || Entry->second.Birth != Life.Birth ||
			Entry->second.PositionRevision != PositionRevision || !Entry->second.Previous)
		{
			return {};
		}

		const auto& [X, Y, Z] = Entry->second.Position;
		const auto& [OldX, OldY, OldZ] = *Entry->second.Previous;
		const f64 Dx = static_cast<f64>(X) - OldX;
		const f64 Dy = static_cast<f64>(Y) - OldY;
		const f64 Dz = static_cast<f64>(Z) - OldZ;
		// Treat jumps over a metre per tick as discontinuities. The latest pose stays as the new baseline.
		constexpr f64 MaxTravel = 1.0;
		if (Dx * Dx + Dy * Dy + Dz * Dz > MaxTravel * MaxTravel)
		{
			return {};
		}
		return WorkerTargetPosition{static_cast<f32>(Dx), 0.f, static_cast<f32>(Dz)};
	}

private:
	struct TargetSample
	{
		u64 Tick = 0;
		u64 Birth = 0;
		u32 PositionRevision = 0;
		WorkerTargetPosition Position{};
		std::optional<WorkerTargetPosition> Previous;
	};

	[[nodiscard]] bool Record(u64 Tick, WorkerCombatant Life, const WorkerTargetPosition& Position, u32 PositionRevision)
	{
		const auto Finite = [](f32 Value) {
			static_assert(std::numeric_limits<f32>::is_iec559);
			const volatile u32 Bits = std::bit_cast<u32>(Value);
			return (Bits & 0x7f800000u) != 0x7f800000u;
		};
		if (!Life.Birth || Life.Id == u16(-1) || !std::ranges::all_of(Position, Finite))
		{
			return false;
		}

		auto& Sample = Samples[Life.Id];
		if (Sample.Tick == Tick)
		{
			return false;
		}
		const auto Previous = Sample.Birth == Life.Birth && Tick - Sample.Tick == 1 && Sample.PositionRevision == PositionRevision
			? std::optional{Sample.Position} : std::nullopt;
		Sample = {Tick, Life.Birth, PositionRevision, Position, Previous};
		return true;
	}

	std::unordered_map<u16, TargetSample> Samples;
	u64 CapturedTick = 0;
	bool Capturing = false;
};
}

