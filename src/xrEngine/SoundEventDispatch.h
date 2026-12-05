#pragma once

enum class SoundEventDispatchPass
{
	Frame,
	FixedTick,
};

[[nodiscard]] constexpr bool CanDispatchSoundEvents(bool Ready, bool WorkerOwnsDispatch, SoundEventDispatchPass Pass) noexcept
{
	const SoundEventDispatchPass OwnedPass = WorkerOwnsDispatch ? SoundEventDispatchPass::FixedTick : SoundEventDispatchPass::Frame;
	return Ready && Pass == OwnedPass;
}

