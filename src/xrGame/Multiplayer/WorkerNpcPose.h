#pragma once

#include "../../xrNetServer/Multiplayer/CombatantSnapshot.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <numbers>

namespace Multiplayer::Coop
{
struct WorkerNpcProfile
{
	u32 Body = 0;
	u32 Animation = 0;

	bool operator==(const WorkerNpcProfile&) const = default;
};

struct WorkerNpcMotion
{
	u16 Semantic = 0;
	f32 Phase = 0.f;
	const void* Playback = nullptr;
	u32 PlaybackGeneration = 0;
};

[[nodiscard]] inline std::optional<u32> ParseCoopNpcProfileId(xr_string_view Text) noexcept
{
	if (Text.empty() || Text.front() < '1' || Text.front() > '9')
	{
		return {};
	}
	u32 Number = 0;
	const auto* End = Text.data() + Text.size();
	const auto Parsed = std::from_chars(Text.data(), End, Number);
	return Parsed.ec == std::errc{} && Parsed.ptr == End ? std::optional(Number) : std::nullopt;
}

[[nodiscard]] inline bool CoopNpcModelMatches(xr_string_view First, xr_string_view Second) noexcept
{
	const auto Fold = [](char Ch) {
		if (Ch == '\\')
		{
			return '/';
		}
		return Ch >= 'A' && Ch <= 'Z' ? static_cast<char>(Ch + ('a' - 'A')) : Ch;
	};
	const auto Equal = [&](char Left, char Right) { return Fold(Left) == Fold(Right); };
	const auto StripOgf = [&](xr_string_view Path) {
		constexpr xr_string_view Extension = ".ogf";
		if (Path.size() >= Extension.size() &&
			std::ranges::equal(Path.substr(Path.size() - Extension.size()), Extension, Equal))
		{
			Path.remove_suffix(Extension.size());
		}
		return Path;
	};
	First = StripOgf(First);
	Second = StripOgf(Second);
	return !First.empty() && std::ranges::equal(First, Second, Equal);
}

namespace WorkerNpcPose
{
struct PlaybackKey
{
	const void* Token = nullptr;
	u32 Generation = 0;

	bool operator==(const PlaybackKey&) const = default;
};

struct Channels
{
	PlaybackKey Locomotion;
	PlaybackKey Action;
};

inline constexpr f32 FullTurn = 2.f * std::numbers::pi_v<f32>;
inline constexpr f32 AngleUnits = 65536.f / FullTurn;

[[nodiscard]] inline u16 EncodeYaw(f32 Yaw) noexcept
{
	return static_cast<u16>(std::lround(std::fmod(Yaw, FullTurn) * AngleUnits));
}

[[nodiscard]] inline s16 EncodePitch(f32 Pitch) noexcept
{
	return static_cast<s16>(std::lround(std::clamp(Pitch, -.25f * FullTurn, .25f * FullTurn) * AngleUnits));
}

[[nodiscard]] inline Wire::SnapshotAnimationChannel PackMotion(const WorkerNpcMotion& Sample, u64 Tick,
	Wire::SnapshotAnimationChannel Before, PlaybackKey Previous, PlaybackKey& Current) noexcept
{
	if (!Sample.Semantic || !Sample.Playback || !std::isfinite(Sample.Phase))
	{
		return {};
	}
	Current = {Sample.Playback, Sample.PlaybackGeneration};
	const u32 Start = Before.SemanticId == Sample.Semantic && Previous == Current ? Before.StartTick : static_cast<u32>(Tick);
	const auto Phase = static_cast<u16>(std::lround(std::clamp(Sample.Phase, 0.f, 1.f) * 65535.f));
	return {Sample.Semantic, Phase, Start};
}
}
}
