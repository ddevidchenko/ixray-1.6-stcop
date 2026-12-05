#pragma once

#include "../xrSound/SoundEventDispatchPass.h"

[[nodiscard]] constexpr bool CanDispatchSoundEvents(bool Ready, bool WorkerOwnsDispatch, SoundEventDispatchPass Pass) noexcept
{
	const SoundEventDispatchPass OwnedPass = WorkerOwnsDispatch ? SoundEventDispatchPass::FixedTick : SoundEventDispatchPass::Frame;
	return Ready && Pass == OwnedPass;
}

