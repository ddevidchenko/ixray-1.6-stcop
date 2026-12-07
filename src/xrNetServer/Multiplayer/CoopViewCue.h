#pragma once

#include "CoopConfigName.h"
#include "../../xrCore/ScalarTypes.h"

#include <algorithm>
#include <cmath>

namespace Multiplayer::Coop
{
inline constexpr char EffectorSectionCharset[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-";

// A config section that describes a monster's view effector: a camera shake and a screen post-process.
using EffectorSection = ConfigName<EffectorSectionCharset>;

// A monster view effector that a survivor felt on a worker tick. The survivor's client rebuilds the effector from its
// own config and presents it.
struct ViewEffectorCue
{
	EffectorSection Effector;
	// The effector's strength, such as a pseudogiant stomp that weakens with distance.
	f32 Scale = 1.f;

	[[nodiscard]] bool Valid() const noexcept { return std::isfinite(Scale) && Scale > 0.f && Scale <= 1.f; }
	bool operator==(const ViewEffectorCue&) const = default;
};

inline constexpr u8 MaxViewCues = 4;

// The view cues a survivor felt since the last map capture, in the order monsters recorded them. The first cues win: a
// burst of simultaneous shakes looks the same to the survivor once a few of them play.
class ViewCues
{
public:
	bool Record(const ViewEffectorCue& Cue) noexcept
	{
		if (!Cue.Valid() || Count == MaxViewCues)
		{
			return false;
		}
		Items[Count++] = Cue;
		return true;
	}

	[[nodiscard]] xr_span<const ViewEffectorCue> View() const noexcept { return xr_span(Items).first(Count); }
	bool operator==(const ViewCues& Other) const noexcept { return std::ranges::equal(View(), Other.View()); }

private:
	xr_array<ViewEffectorCue, MaxViewCues> Items{};
	u8 Count = 0;
};
}
