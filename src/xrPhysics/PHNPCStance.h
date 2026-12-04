#pragma once

#include "../xrCore/ScalarTypes.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace NPCStance
{
// Full extents in world units. The character uses the narrower horizontal extent.
struct Dimensions
{
	f32 Width;
	f32 Height;
	f32 Depth;
};

struct Shape
{
	f32 WheelRadius;
	f32 CylinderHeight;

	f32 UpperRadius() const { return WheelRadius / ShellScale; }
	f32 ShellLength() const { return CylinderHeight + ShellOverlap(); }
	f32 ShellOffset() const { return CylinderHeight / 2.f - ShellOverlap(); }

	// The wheel and the top sphere bound the solid body vertically.
	f32 ClearanceHeight() const { return std::max(2.f * WheelRadius, WheelRadius + CylinderHeight + UpperRadius()); }

	bool operator==(const Shape&) const = default;

private:
	static constexpr f32 ShellScale = 1.20f;

	f32 ShellOverlap() const
	{
		return WheelRadius * std::sqrt(1.f - 1.f / ShellScale / ShellScale) / 2.f;
	}
};

struct BodyProfile
{
	Dimensions Standing;
	Dimensions Crouching;
	Shape Current;
};

inline Shape CharacterShape(Dimensions Size)
{
	const f32 WheelRadius = std::min(Size.Width, Size.Depth) / 2.f;
	const f32 CylinderHeight = Size.Height - 2.f * WheelRadius;
	return {WheelRadius, CylinderHeight < 0.f ? .01f : CylinderHeight};
}

inline bool ValidDimensions(Dimensions Size, const Shape& Body)
{
	return std::isfinite(Size.Width) && std::isfinite(Size.Height) && std::isfinite(Size.Depth) &&
		   Body.UpperRadius() > 0.f && Size.Height >= std::min(Size.Width, Size.Depth) &&
		   std::isfinite(Size.Height + 2.f * Body.WheelRadius);
}

inline f32 WheelCenterY(f32 FeetY, const Shape& Body)
{
	return FeetY + Body.WheelRadius;
}

inline bool BlocksStaticMaterial(bool Passable, bool ActorObstacle)
{
	return !Passable || ActorObstacle;
}

inline bool BlocksContact(f32 Depth, f32 NormalY, f32 HeightFromFeet)
{
	constexpr f32 SupportSlop = .01f;
	if (!std::isfinite(Depth) || !std::isfinite(NormalY) || !std::isfinite(HeightFromFeet))
	{
		return true;
	}
	return Depth > 0.f && !(Depth <= SupportSlop && NormalY >= .5f && std::abs(HeightFromFeet) <= SupportSlop);
}

enum class Result
{
	Applied,
	Blocked,
	Deferred,
	InvalidDimensions,
	Unsupported
};

struct StepSample
{
	u64 WorldStep;
	u64 CompletedFixedStep;
	u64 CreatedAt;
	bool Ready;
	bool Grounded;
};

// Admits one collision probe per completed step for this body.
class Transition
{
	std::optional<u64> LastAttempt;

public:
	template <class Probe, class Apply>
	Result TryChange(const StepSample& Sample, Dimensions Target, const Shape& Current, Probe Overlaps, Apply Commit)
	{
		const Shape Proposed = CharacterShape(Target);
		if (!ValidDimensions(Target, Proposed))
		{
			return Result::InvalidDimensions;
		}
		if (!Sample.Ready || !Sample.Grounded || Sample.WorldStep != Sample.CompletedFixedStep ||
			Sample.WorldStep <= Sample.CreatedAt)
		{
			return Result::Deferred;
		}
		if (Proposed == Current)
		{
			return Result::Applied;
		}
		if (LastAttempt && Sample.WorldStep <= *LastAttempt)
		{
			return Result::Deferred;
		}
		LastAttempt = Sample.WorldStep;
		if (Overlaps(Proposed))
		{
			return Result::Blocked;
		}
		Commit(Proposed);
		return Result::Applied;
	}
};
} // namespace NPCStance

