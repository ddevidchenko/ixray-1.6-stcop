#pragma once

#include "../../Include/xrRender/KinematicsAnimated.h"
#include "../../Include/xrRender/animation_blend.h"

namespace Multiplayer
{
// The skeleton owns and reuses blend slots. Check both ownership and the play that acquired the slot.
class WorkerAnimationPlayback
{
public:
	WorkerAnimationPlayback() = default;

	WorkerAnimationPlayback(const IKinematicsAnimated& Skeleton, const CBlend* Blend) noexcept : Owner(&Skeleton), Track(Blend)
	{
		if (Track)
		{
			Generation = Track->GetPlaybackGeneration();
			Motion = Track->motionID;
		}
	}

	[[nodiscard]] const CBlend* Resolve(IKinematicsAnimated& Skeleton) const noexcept
	{
		if (Owner != &Skeleton || !Track)
		{
			return nullptr;
		}
		for (u16 Part = 0; Part < MAX_PARTS; ++Part)
		{
			const auto Count = Skeleton.LL_PartBlendsCount(Part);
			for (u32 Index = 0; Index < Count; ++Index)
			{
				const auto* Active = Skeleton.LL_PartBlend(Part, Index);
				if (Active == Track && Active->motionID == Motion && Active->GetPlaybackGeneration() == Generation)
				{
					return Active;
				}
			}
		}
		return nullptr;
	}

private:
	const IKinematicsAnimated* Owner = nullptr;
	const CBlend* Track = nullptr;
	MotionID Motion{};
	u32 Generation = 0;
};
}
