#pragma once

#include "../../xrCore/ScalarTypes.h"
#include "../../xrCore/_stl_extensions_nonalloc.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <span>
#include <vector>

namespace Multiplayer
{
using PoltergeistPoint = xr_array<f32, 3>;

struct PoltergeistDetectionParams
{
	float FarRange = 0.f;
	float NearRangeFactor = 0.f;
	float FarRangeFactor = 0.f;
	float SpeedFactor = 0.f;
	// Level lost per second.
	float LooseSpeed = 0.f;
	float MaxLevel = 0.f;
};

// One target the poltergeist watches during an update.
struct PoltergeistSighting
{
	u16 Id = 0;
	PoltergeistPoint Position{};
	float PsyImmunity = 1.f;
	// The target is seen but adds nothing, such as an actor under the ignore cheat.
	bool Ignored = false;
};

// How well a poltergeist has made out each target by its movement. A target raises its level by moving near the
// poltergeist between consecutive sightings, and every level decays over time.
class PoltergeistDetection
{
public:
	// Now is monster time in milliseconds. Self is the poltergeist's position.
	void Advance(u32 Now, const PoltergeistPoint& Self, std::span<const PoltergeistSighting> Sightings, const PoltergeistDetectionParams& Params)
	{
		if (LastUpdate == Now)
		{
			return;
		}

		const std::optional<u32> Previous = LastUpdate;
		LastUpdate = Now;
		// The first update and an earlier clock only record where the targets stand.
		const bool Measures = Previous && *Previous < Now;
		const float Seconds = Measures ? static_cast<float>(Now - *Previous) / 1000.f : 0.f;

		for (const PoltergeistSighting& Sighting : Sightings)
		{
			Record& Target = Find(Sighting.Id);
			if (Measures && Target.SeenAt == Previous && !Sighting.Ignored && Seconds < 2.f)
			{
				Target.Level += Gain(Self, Target.LastPosition, Sighting, Seconds, Params);
			}
			Target.LastPosition = Sighting.Position;
			Target.SeenAt = Now;
		}

		for (Record& Target : Records)
		{
			Target.Level = std::clamp(Target.Level - Seconds * Params.LooseSpeed, 0.f, Params.MaxLevel);
		}
		std::erase_if(Records, [Now](const Record& Target)
					  { return Target.Level == 0.f && Target.SeenAt != Now; });
	}

	[[nodiscard]] float Level(u16 Id) const
	{
		const auto Found = std::ranges::find(Records, Id, &Record::Id);
		return Found == Records.end() ? 0.f : Found->Level;
	}

	// A hit reveals the attacker at once.
	void Alarm(u16 Id, float MaxLevel)
	{
		Find(Id).Level = MaxLevel;
	}

	// The object left the level, so a later object with its ID starts unseen.
	void Forget(u16 Id)
	{
		std::erase_if(Records, [Id](const Record& Target)
					  { return Target.Id == Id; });
	}

	void Reset()
	{
		Records.clear();
		LastUpdate.reset();
	}

private:
	struct Record
	{
		u16 Id = 0;
		float Level = 0.f;
		PoltergeistPoint LastPosition{};
		// The update that last saw the target.
		std::optional<u32> SeenAt;
	};

	static float Distance(const PoltergeistPoint& From, const PoltergeistPoint& To)
	{
		const float X = To[0] - From[0];
		const float Y = To[1] - From[1];
		const float Z = To[2] - From[2];
		return std::sqrt(X * X + Y * Y + Z * Z);
	}

	static float Gain(const PoltergeistPoint& Self, const PoltergeistPoint& LastPosition, const PoltergeistSighting& Sighting, float Seconds, const PoltergeistDetectionParams& Params)
	{
		const float Range = Distance(Self, Sighting.Position);
		if (!(Range < Params.FarRange))
		{
			return 0.f;
		}

		const float Relative = Range / Params.FarRange;
		const float RangeFactor = Relative * Params.FarRangeFactor + (1.f - Relative) * Params.NearRangeFactor;
		const float RawSpeed = Distance(LastPosition, Sighting.Position) / Seconds;
		const float Speed = std::pow(1.f + RawSpeed, Params.SpeedFactor) - 1.f;
		return Seconds * 0.03f * Sighting.PsyImmunity * RangeFactor * Speed;
	}

	Record& Find(u16 Id)
	{
		const auto Found = std::ranges::find(Records, Id, &Record::Id);
		if (Found != Records.end())
		{
			return *Found;
		}
		return Records.emplace_back(Record{Id});
	}

	std::vector<Record> Records;
	std::optional<u32> LastUpdate;
};
} // namespace Multiplayer
