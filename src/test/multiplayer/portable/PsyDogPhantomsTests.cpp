#include "../../../xrGame/Multiplayer/PsyDogPhantoms.h"

#include <cstdio>

namespace PsyDogPhantomsTests
{
namespace
{
using namespace Multiplayer;

constexpr u32 Delay = 1000;

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

bool CheckFreshSlots()
{
	PsyDogPhantomSlots Slots;
	Slots.Reset(3);
	// A slot that never had a phantom requests one at once, whatever the clock reads.
	bool Correct = Slots.Due(0, Delay) == 0 && Slots.Due(500, Delay) == 0 && !Slots.Active() && Slots.Alive() == 0;
	// A request that could not be sent leaves the slot due.
	Correct &= Slots.Due(20, Delay) == 0;
	Slots.Request(0);
	Correct &= Slots.Due(20, Delay) == 1;
	Slots.Request(1);
	Correct &= Slots.Due(20, Delay) == 2;
	Slots.Request(2);
	// Requested slots wait for their phantoms however long they take.
	Correct &= !Slots.Due(20, Delay) && !Slots.Due(100000, Delay) && Slots.Active() && Slots.Alive() == 0;
	return Expect("fresh slots request phantoms at once in slot order, and requested slots wait for them", Correct);
}

bool CheckNoSlots()
{
	PsyDogPhantomSlots Slots;
	bool Correct = !Slots.Due(0, Delay) && !Slots.Admit();
	Slots.Reset(0);
	Slots.Request(0);
	Slots.Release(100);
	Slots.Dismiss(100);
	Correct &= !Slots.Due(5000, Delay) && !Slots.Admit() && !Slots.Active() && Slots.Alive() == 0;
	return Expect("a psy dog without slots never requests or admits a phantom", Correct);
}

bool CheckAdmission()
{
	PsyDogPhantomSlots Slots;
	Slots.Reset(2);
	// A phantom that no slot requested goes.
	bool Correct = !Slots.Admit();
	Slots.Request(0);
	Correct &= Slots.Admit() && Slots.Alive() == 1 && Slots.Active();
	// One request admits one phantom.
	Correct &= !Slots.Admit() && Slots.Alive() == 1;
	// A slot with a phantom in the world or on its way ignores another request, and so does a slot out of range.
	Slots.Request(0);
	Slots.Request(7);
	Correct &= !Slots.Admit() && Slots.Due(20, Delay) == 1;
	return Expect("a slot admits the one phantom it requested", Correct);
}

bool CheckRespawnDelay()
{
	PsyDogPhantomSlots Slots;
	Slots.Reset(1);
	Slots.Request(0);
	bool Correct = Slots.Admit();
	Slots.Release(5000);
	Correct &= Slots.Alive() == 0 && !Slots.Active();
	// The slot waits strictly longer than the delay, and an earlier clock does not make it due.
	Correct &= !Slots.Due(5000, Delay) && !Slots.Due(6000, Delay) && Slots.Due(6001, Delay) == 0 && !Slots.Due(4000, Delay);
	// The slot runs the same cycle again.
	Slots.Request(0);
	Correct &= Slots.Admit() && Slots.Alive() == 1 && !Slots.Due(100000, Delay);
	// A release without a phantom in the world changes nothing.
	PsyDogPhantomSlots Fresh;
	Fresh.Reset(1);
	Fresh.Release(5000);
	Correct &= Fresh.Due(5000, Delay) == 0;
	return Expect("a slot whose phantom went requests another strictly after the respawn delay", Correct);
}

bool CheckReleaseKeepsPending()
{
	PsyDogPhantomSlots Slots;
	Slots.Reset(2);
	Slots.Request(0);
	bool Correct = Slots.Admit();
	Slots.Request(1);
	// The phantom in the world goes, and the one on its way still arrives.
	Slots.Release(100);
	Correct &= Slots.Alive() == 0 && Slots.Active() && Slots.Admit() && Slots.Alive() == 1;
	Correct &= !Slots.Due(1100, Delay) && Slots.Due(1101, Delay) == 0;
	return Expect("a phantom that goes frees its own slot and not a slot still waiting for its phantom", Correct);
}

bool CheckSeparateSlots()
{
	PsyDogPhantomSlots Slots;
	Slots.Reset(2);
	Slots.Request(0);
	Slots.Request(1);
	bool Correct = Slots.Admit() && Slots.Admit() && Slots.Alive() == 2;
	Slots.Release(1000);
	Slots.Release(3000);
	Correct &= Slots.Alive() == 0 && Slots.Due(2001, Delay) == 0;
	Slots.Request(0);
	Correct &= !Slots.Due(3500, Delay) && Slots.Due(4001, Delay) == 1;
	return Expect("each slot counts its own respawn delay", Correct);
}

bool CheckDismiss()
{
	PsyDogPhantomSlots Slots;
	Slots.Reset(3);
	Slots.Request(0);
	bool Correct = Slots.Admit();
	Slots.Request(1);
	Slots.Dismiss(2000);
	Correct &= Slots.Alive() == 0 && !Slots.Active();
	// The phantom still on its way arrives after the dog lost its enemy or its life, and goes.
	Correct &= !Slots.Admit() && Slots.Alive() == 0;
	// A dismissed phantom that goes later does not move its slot's delay.
	Slots.Release(2500);
	// A slot that never had a phantom stays due, and the dismissed slots wait for the delay.
	Correct &= Slots.Due(2000, Delay) == 2;
	Slots.Request(2);
	Correct &= !Slots.Due(3000, Delay) && Slots.Due(3001, Delay) == 0;
	Slots.Request(0);
	Correct &= Slots.Due(3001, Delay) == 1;

	PsyDogPhantomSlots Idle;
	Idle.Reset(1);
	Idle.Dismiss(2000);
	Correct &= Idle.Due(2000, Delay) == 0;
	return Expect("dismissal sends every phantom away, including those on their way, and their slots respawn after the delay", Correct);
}

bool CheckLateArrival()
{
	PsyDogPhantomSlots Slots;
	Slots.Reset(1);
	Slots.Request(0);
	Slots.Dismiss(0);
	bool Correct = Slots.Due(1001, Delay) == 0;
	Slots.Request(0);
	// The phantom requested before the dismissal arrives first and fills the new request; the newer phantom goes.
	Correct &= Slots.Admit() && !Slots.Admit() && Slots.Alive() == 1;
	return Expect("phantoms that arrive late never outnumber the slots", Correct);
}

bool CheckReset()
{
	PsyDogPhantomSlots Slots;
	Slots.Reset(1);
	Slots.Request(0);
	bool Correct = Slots.Admit();
	Slots.Release(5000);
	Slots.Reset(2);
	Correct &= Slots.Due(5000, Delay) == 0 && !Slots.Admit() && !Slots.Active();
	Slots.Request(0);
	Correct &= Slots.Due(5000, Delay) == 1;
	return Expect("a reset makes every slot due at once", Correct);
}
} // namespace

bool Run()
{
	bool Passed = CheckFreshSlots();
	Passed &= CheckNoSlots();
	Passed &= CheckAdmission();
	Passed &= CheckRespawnDelay();
	Passed &= CheckReleaseKeepsPending();
	Passed &= CheckSeparateSlots();
	Passed &= CheckDismiss();
	Passed &= CheckLateArrival();
	Passed &= CheckReset();
	if (Passed)
	{
		std::puts("Psy dog phantom checks passed");
	}
	return Passed;
}
} // namespace PsyDogPhantomsTests
