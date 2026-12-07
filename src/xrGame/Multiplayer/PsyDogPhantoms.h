#pragma once

#include "../../xrCore/ScalarTypes.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <vector>

namespace Multiplayer
{
// One psy dog's phantom slots. Each slot keeps at most one phantom in the world, which the dog requests from the
// server and which arrives later. A slot whose phantom went may request another once the respawn delay has passed.
class PsyDogPhantomSlots
{
public:
	// Every slot may request a phantom at once.
	void Reset(u8 Count)
	{
		Slots.assign(Count, Slot{});
	}

	// The first slot that may request a phantom now: one that never had a phantom, or whose phantom went more than
	// Delay milliseconds before Now.
	[[nodiscard]] std::optional<u8> Due(u32 Now, u32 Delay) const
	{
		for (std::size_t Index = 0; Index < Slots.size(); ++Index)
		{
			const Slot& Candidate = Slots[Index];
			if (Candidate.State == SlotState::Ready && (!Candidate.Since || (Now >= *Candidate.Since && Now - *Candidate.Since > Delay)))
			{
				return u8(Index);
			}
		}
		return std::nullopt;
	}

	// The slot requested its phantom.
	void Request(u8 Index)
	{
		if (Index < Slots.size() && Slots[Index].State == SlotState::Ready)
		{
			Slots[Index].State = SlotState::Requested;
		}
	}

	// A spawned phantom takes a slot that waits for one. A phantom that no slot waits for must go.
	[[nodiscard]] bool Admit()
	{
		Slot* Waiting = Find(SlotState::Requested);
		if (!Waiting)
		{
			return false;
		}
		Waiting->State = SlotState::Alive;
		return true;
	}

	// A phantom in the world went. Its slot waits for the delay from Now.
	void Release(u32 Now)
	{
		if (Slot* Freed = Find(SlotState::Alive))
		{
			*Freed = {SlotState::Ready, Now};
		}
	}

	// The dog lost its enemy or its life. Every phantom goes, including those still on their way, and their slots
	// wait for the delay from Now.
	void Dismiss(u32 Now)
	{
		for (Slot& Dismissed : Slots)
		{
			if (Dismissed.State != SlotState::Ready)
			{
				Dismissed = {SlotState::Ready, Now};
			}
		}
	}

	// Phantoms in the world.
	[[nodiscard]] u8 Alive() const
	{
		return u8(std::ranges::count(Slots, SlotState::Alive, &Slot::State));
	}

	// Phantoms in the world or on their way.
	[[nodiscard]] bool Active() const
	{
		return std::ranges::any_of(Slots, [](const Slot& Candidate) { return Candidate.State != SlotState::Ready; });
	}

private:
	enum class SlotState : u8
	{
		Ready,
		Requested,
		Alive,
	};

	struct Slot
	{
		SlotState State = SlotState::Ready;
		// When the slot's last phantom went; none while the slot never had one.
		std::optional<u32> Since;
	};

	[[nodiscard]] Slot* Find(SlotState State)
	{
		const auto Found = std::ranges::find(Slots, State, &Slot::State);
		return Found != Slots.end() ? &*Found : nullptr;
	}

	std::vector<Slot> Slots;
};
} // namespace Multiplayer
