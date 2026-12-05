#pragma once

#include "SoundEventDispatchPass.h"

#include <utility>
#include <vector>

template <class Storage>
class SoundEventQueue
{
	using Event = typename Storage::value_type;

public:
	void Reset(SoundEventDispatchPass Pass)
	{
		Pending.clear();
		RegistrationPass = Pass;
	}

	void Push(const Event& Pulse)
	{
		Pending.push_back(Pulse);
	}

	template <class Source>
	void CancelSource(const Source& RemovedSource)
	{
		std::erase_if(Pending, [&](const Event& Pulse) { return Pulse.Source == RemovedSource; });
	}

	[[nodiscard]] bool Owns(SoundEventDispatchPass Pass) const noexcept { return Pass == RegistrationPass; }

	template <class Consume>
	void Drain(SoundEventDispatchPass Pass, Consume ConsumeBatch)
	{
		if (Owns(Pass))
		{
			ConsumeBatch(std::as_const(Pending));
			Pending.clear();
		}
	}

private:
	Storage Pending;
	SoundEventDispatchPass RegistrationPass = SoundEventDispatchPass::Frame;
};

