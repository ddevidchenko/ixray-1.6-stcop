#pragma once

#include "../xrCore/ScalarTypes.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

namespace WorkerWeather
{
inline constexpr u64 DayMilliseconds = 86400000;

template <class Key>
struct Keyframe
{
	u64 Time = 0;
	Key Value{};
};

template <class Key, class TrackId>
struct Track
{
	TrackId Name{};
	std::vector<Keyframe<Key>> Frames;
};

template <class Key>
struct Blend
{
	Keyframe<Key> Previous;
	Keyframe<Key> Next;
	f32 Weight = 0.f;
};

template <class Key, class TrackId>
struct Sample
{
	TrackId Name{};
	Blend<Key> Cycle;
	std::optional<Blend<Key>> Effect;
	f32 EffectWeight = 0.f;
	u64 Remaining = 0;
};

struct Atmosphere
{
	f32 FogDensity;
	f32 FogDistance;
	f32 FarPlane;
	f32 RainDensity;
};

inline Atmosphere BlendAtmosphere(const Atmosphere& Previous, const Atmosphere& Next, f32 Weight)
{
	constexpr f32 DryDensity = .01f;
	constexpr f32 RainOffset = .4f;
	f32 RainWeight = Weight;
	if (Previous.RainDensity <= DryDensity)
	{
		RainWeight = std::clamp((Weight - RainOffset) / (1.f - RainOffset), 0.f, 1.f);
	}
	else if (Next.RainDensity <= DryDensity)
	{
		RainWeight = std::min(Weight / (1.f - RainOffset), 1.f);
	}
	return {
		std::lerp(Previous.FogDensity, Next.FogDensity, Weight),
		std::lerp(Previous.FogDistance, Next.FogDistance, Weight),
		std::lerp(Previous.FarPlane, Next.FarPlane, Weight),
		std::lerp(Previous.RainDensity, Next.RainDensity, RainWeight)
	};
}

template <class Key, class TrackId, class ReadAtmosphere>
Atmosphere SampleAtmosphere(const Sample<Key, TrackId>& State, ReadAtmosphere Read)
{
	const auto Mix = [&](const Blend<Key>& Keys)
	{
		return BlendAtmosphere(Read(Keys.Previous.Value), Read(Keys.Next.Value), Keys.Weight);
	};
	const auto Cycle = Mix(State.Cycle);
	if (State.Effect)
	{
		return BlendAtmosphere(Cycle, Mix(*State.Effect), State.EffectWeight);
	}
	return Cycle;
}

template <class Key, class TrackId>
class Timeline
{
	using WeatherTrack = Track<Key, TrackId>;

	struct CycleChange
	{
		WeatherTrack Cycle;
		u64 Remaining;
	};

	struct EffectPlayback
	{
		WeatherTrack Weather;
		u64 Fade;
		u64 Duration;
		u64 Elapsed;
	};

public:
	[[nodiscard]] static std::optional<Timeline> Start(u64 Time, WeatherTrack InitialCycle)
	{
		if (!SortCycle(InitialCycle))
		{
			return std::nullopt;
		}
		return Timeline(Time, std::move(InitialCycle));
	}

	void Advance(u64 Time)
	{
		const u64 Elapsed = Time >= Now ? Time - Now : 0;
		if (Pending && Time < Now)
		{
			Pending->Remaining = UntilNextKeyframe(Time);
		}
		Now = Time;
		if (Pending)
		{
			if (Elapsed >= Pending->Remaining)
			{
				Cycle = std::move(Pending->Cycle);
				Pending.reset();
			}
			else
			{
				Pending->Remaining -= Elapsed;
			}
		}
		if (Effect)
		{
			if (Elapsed >= Effect->Duration - Effect->Elapsed)
			{
				StopEffect();
			}
			else
			{
				Effect->Elapsed += Elapsed;
			}
		}
	}

	[[nodiscard]] bool SetCycle(WeatherTrack Requested, bool Forced)
	{
		if (!SortCycle(Requested))
		{
			return false;
		}
		if (Forced)
		{
			StopEffect();
		}
		if (Forced || Effect)
		{
			Cycle = std::move(Requested);
			Pending.reset();
		}
		else
		{
			Pending = CycleChange{std::move(Requested), UntilNextKeyframe(Now)};
		}
		return true;
	}

	[[nodiscard]] bool StartEffect(WeatherTrack Requested, u64 Fade, std::optional<u64> Remaining = {})
	{
		if (Effect || Requested.Frames.empty() || Remaining == 0)
		{
			return false;
		}
		SortFrames(Requested);
		const u64 Last = Requested.Frames.back().Time;
		if (Fade > ((std::numeric_limits<u64>::max)() - Last) / 2)
		{
			return false;
		}
		const u64 Duration = Last + 2 * Fade;
		if (!Duration)
		{
			return false;
		}
		Effect = EffectPlayback{std::move(Requested), Fade, Duration, Remaining ? Duration - std::min(Duration, *Remaining) : 0};
		if (++EffectId == 0)
		{
			++EffectId;
		}
		return true;
	}

	void StopEffect()
	{
		Effect.reset();
	}

	[[nodiscard]] u64 ActiveEffectId() const { return Effect ? EffectId : 0; }

	const TrackId& CycleName() const { return Cycle.Name; }

	[[nodiscard]] Sample<Key, TrackId> Read() const
	{
		const u64 DayTime = Now % DayMilliseconds;
		Sample<Key, TrackId> State{Cycle.Name, SampleCycle(DayTime)};
		if (Effect)
		{
			const auto& Playback = *Effect;
			State.Name = Playback.Weather.Name;
			State.Remaining = Playback.Duration - Playback.Elapsed;
			State.Effect = SampleEffect(Playback, DayTime);
			const u64 EntryDuration = Playback.Fade + Playback.Weather.Frames.front().Time;
			State.EffectWeight = Ratio(Playback.Elapsed, EntryDuration) * Ratio(State.Remaining, Playback.Fade);
		}
		return State;
	}

private:
	Timeline(u64 Time, WeatherTrack InitialCycle) : Cycle(std::move(InitialCycle)), Now(Time)
	{
	}

	static auto NextFrame(const WeatherTrack& Weather, u64 Time)
	{
		return std::upper_bound(Weather.Frames.begin(), Weather.Frames.end(), Time, [](u64 At, const Keyframe<Key>& Frame)
								{ return At < Frame.Time; });
	}

	static void SortFrames(WeatherTrack& Weather)
	{
		auto& Frames = Weather.Frames;
		std::stable_sort(Frames.begin(), Frames.end(), [](const Keyframe<Key>& Left, const Keyframe<Key>& Right)
						 { return Left.Time < Right.Time; });
		Frames.erase(std::unique(Frames.begin(), Frames.end(), [](const Keyframe<Key>& Left, const Keyframe<Key>& Right)
								 { return Left.Time == Right.Time; }),
					 Frames.end());
	}

	static bool SortCycle(WeatherTrack& Weather)
	{
		SortFrames(Weather);
		auto& Frames = Weather.Frames;
		if (Frames.empty() || Frames.back().Time > DayMilliseconds)
		{
			return false;
		}
		if (Frames.back().Time == DayMilliseconds)
		{
			if (Frames.front().Time != 0)
			{
				Frames.insert(Frames.begin(), {0, Frames.back().Value});
			}
			Frames.pop_back();
		}
		return true;
	}

	static f32 Ratio(u64 Part, u64 Total)
	{
		if (Part >= Total)
		{
			return 1.f;
		}
		return static_cast<f32>(static_cast<f64>(Part) / static_cast<f64>(Total));
	}

	u64 UntilNextKeyframe(u64 Time) const
	{
		const u64 DayTime = Time % DayMilliseconds;
		const auto Next = NextFrame(Cycle, DayTime);
		return Next == Cycle.Frames.end() ? DayMilliseconds - DayTime + Cycle.Frames.front().Time : Next->Time - DayTime;
	}

	Blend<Key> SampleCycle(u64 DayTime) const
	{
		const auto& Frames = Cycle.Frames;
		if (Frames.size() == 1)
		{
			return {Frames.front(), Frames.front(), 0.f};
		}
		const auto Next = NextFrame(Cycle, DayTime);
		const auto& From = Next == Frames.begin() ? Frames.back() : *(Next - 1);
		const auto& To = Next == Frames.end() ? Frames.front() : *Next;
		const u64 Elapsed = (DayMilliseconds + DayTime - From.Time) % DayMilliseconds;
		const u64 Duration = (DayMilliseconds + To.Time - From.Time) % DayMilliseconds;
		return {From, To, Ratio(Elapsed, Duration)};
	}

	static Blend<Key> SampleEffect(const EffectPlayback& Playback, u64 DayTime)
	{
		const u64 Offset = Playback.Elapsed - std::min(Playback.Elapsed, Playback.Fade);
		const auto& Frames = Playback.Weather.Frames;
		const auto Next = NextFrame(Playback.Weather, Offset);
		const auto& From = Next == Frames.begin() ? Frames.front() : *(Next - 1);
		const auto& To = Next == Frames.end() ? Frames.back() : *Next;
		const f32 Weight = From.Time == To.Time ? 0.f : Ratio(Offset - From.Time, To.Time - From.Time);
		const u64 Start = DayMilliseconds + DayTime - Playback.Elapsed % DayMilliseconds;
		const auto Project = [&](const Keyframe<Key>& Frame)
		{
			return Keyframe<Key>{(Start + Playback.Fade % DayMilliseconds + Frame.Time % DayMilliseconds) % DayMilliseconds, Frame.Value};
		};
		return {Project(From), Project(To), Weight};
	}

	WeatherTrack Cycle;
	u64 Now;
	std::optional<CycleChange> Pending;
	std::optional<EffectPlayback> Effect;
	u64 EffectId = 0;
};
} // namespace WorkerWeather
