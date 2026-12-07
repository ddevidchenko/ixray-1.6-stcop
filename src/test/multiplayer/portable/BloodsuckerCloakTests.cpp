#include "../../../xrGame/Multiplayer/BloodsuckerCloak.h"

#include <cstdio>
#include <limits>
#include <optional>

namespace BloodsuckerCloakTests
{
namespace
{
using namespace Multiplayer;
using Visibility = BloodsuckerVisibility;
using Cues = BloodsuckerCloakCues;

constexpr u32 Delay = 1000;
constexpr BloodsuckerVisibilityRules Rules{4.f, 7.f, Delay};
constexpr Cues Quiet{};
constexpr Cues Sound{true, std::nullopt};
constexpr Cues ShowPredator{true, true};
constexpr Cues ShowDefault{true, false};

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

Visibility Select(bool Alive, u32 Now, std::optional<u32> Runaway, std::optional<float> Distance)
{
	return SelectBloodsuckerVisibility(Alive, Now, Runaway, Distance, Rules.FullRadius, Rules.PartialRadius);
}

bool CheckSelection()
{
	// The enemy's distance picks the level, edges included; no enemy and a corpse stay in full view.
	bool Correct = Select(true, 5000, std::nullopt, 4.f) == Visibility::Full;
	Correct &= Select(true, 5000, std::nullopt, 4.01f) == Visibility::Partial;
	Correct &= Select(true, 5000, std::nullopt, 7.f) == Visibility::Partial;
	Correct &= Select(true, 5000, std::nullopt, 7.01f) == Visibility::None;
	Correct &= Select(true, 5000, std::nullopt, std::nullopt) == Visibility::Full;
	Correct &= Select(false, 5000, 5000, 100.f) == Visibility::Full;
	return Expect("the enemy's distance picks full, partial or no visibility with the radii included, and no enemy or death means full", Correct);
}

bool CheckRunaway()
{
	// A runaway shows partially for 500 ms and then hides until 3 s have passed, whatever the enemy's distance.
	bool Correct = Select(true, 2000, 2000, 1.f) == Visibility::Partial;
	Correct &= Select(true, 2499, 2000, 1.f) == Visibility::Partial;
	Correct &= Select(true, 2500, 2000, 1.f) == Visibility::None;
	Correct &= Select(true, 4999, 2000, 1.f) == Visibility::None;
	Correct &= Select(true, 5000, 2000, 1.f) == Visibility::Full;
	// No runaway yet does not hide a bloodsucker during the first seconds of level time.
	Correct &= Select(true, 100, std::nullopt, 1.f) == Visibility::Full;
	// An earlier clock is past the runaway, and the windows cross the 32-bit wrap.
	Correct &= Select(true, 1000, 2000, 1.f) == Visibility::Full;
	constexpr u32 Late = std::numeric_limits<u32>::max() - 100;
	Correct &= Select(true, Late + 400, Late, 1.f) == Visibility::Partial && Select(true, Late + 2000, Late, 1.f) == Visibility::None;
	return Expect("a runaway shows partially for 500 ms and hides until 3 s, after an earlier clock and across the wrap", Correct);
}

bool CheckRequests()
{
	BloodsuckerCloak Cloak;
	bool Correct = Cloak.Level() == Visibility::Unset && !Cloak.SeenByAI() && Cloak.Rendered() && !Cloak.Cloaked() && !Cloak.Predator();

	// The change delay counts from level time zero, edge included.
	Correct &= Cloak.Request(Visibility::Full, 999, Delay) == Quiet && Cloak.Level() == Visibility::Unset;
	Correct &= Cloak.Request(Visibility::Full, 1000, Delay) == Quiet && Cloak.Level() == Visibility::Full && Cloak.SeenByAI();

	// Partial visibility cloaks the bloodsucker and shows the predator; AI no longer sees it.
	Correct &= Cloak.Request(Visibility::Partial, 1999, Delay) == Quiet && Cloak.Level() == Visibility::Full;
	Correct &= Cloak.Request(Visibility::Partial, 2000, Delay) == ShowPredator;
	Correct &= Cloak.Level() == Visibility::Partial && Cloak.Cloaked() && Cloak.Predator() && !Cloak.SeenByAI() && Cloak.Rendered();

	// Asking for the current level changes nothing and does not restart the delay.
	Correct &= Cloak.Request(Visibility::Partial, 2500, Delay) == Quiet;
	Correct &= Cloak.Request(Visibility::None, 3000, Delay) == Sound;
	Correct &= Cloak.Level() == Visibility::None && !Cloak.Rendered() && Cloak.Cloaked() && Cloak.Predator();

	// Full visibility leaves the cloak and shows the default model.
	Correct &= Cloak.Request(Visibility::Full, 4000, Delay) == ShowDefault;
	Correct &= Cloak.SeenByAI() && Cloak.Rendered() && !Cloak.Cloaked() && !Cloak.Predator();

	// An unset level is not a request.
	Correct &= Cloak.Request(Visibility::Unset, 9000, Delay) == Quiet && Cloak.Level() == Visibility::Full;
	return Expect("requests wait for the change delay, partial cloaks, none hides with a sound, full uncloaks, and repeats change nothing", Correct);
}

bool CheckClock()
{
	BloodsuckerCloak Cloak;
	bool Correct = Cloak.Request(Visibility::Full, 5000, Delay) == Quiet;
	// An earlier clock has passed the delay.
	Correct &= Cloak.Request(Visibility::None, 100, Delay) == Sound && Cloak.Level() == Visibility::None;

	// The delay runs across the 32-bit wrap.
	BloodsuckerCloak Wrapped;
	constexpr u32 Late = std::numeric_limits<u32>::max() - 200;
	Correct &= Wrapped.Request(Visibility::Full, Late, Delay) == Quiet;
	Correct &= Wrapped.Request(Visibility::None, Late + 999, Delay) == Quiet && Wrapped.Level() == Visibility::Full;
	Correct &= Wrapped.Request(Visibility::None, Late + 1000, Delay) == Sound;
	return Expect("the change delay reads a wrapping clock, and an earlier clock may change at once", Correct);
}

bool CheckForce()
{
	BloodsuckerCloak Cloak;
	// A forced level replaces every request until it is released.
	bool Correct = Cloak.Force(Visibility::None, 1000, Delay) == Sound && Cloak.Level() == Visibility::None;
	Correct &= Cloak.Request(Visibility::Full, 5000, Delay) == Quiet && Cloak.Level() == Visibility::None;

	// A forced level reports at once even while the delay holds the current level.
	BloodsuckerCloak Held;
	Correct &= Held.Request(Visibility::Full, 1000, Delay) == Quiet;
	Correct &= Held.Force(Visibility::Partial, 1500, Delay) == Quiet;
	Correct &= Held.Level() == Visibility::Partial && Held.CurrentLevel() == Visibility::Full && !Held.SeenByAI() && Held.Rendered();
	// The delay passes and the forced level takes hold.
	Correct &= Held.Request(Visibility::Full, 2000, Delay) == ShowPredator && Held.CurrentLevel() == Visibility::Partial;

	// Releasing the force lets requests through again.
	Correct &= Held.Force(Visibility::Unset, 2100, Delay) == Quiet && Held.Level() == Visibility::Partial;
	Correct &= Held.Request(Visibility::Full, 3000, Delay) == ShowDefault && Held.Level() == Visibility::Full;
	return Expect("a forced level replaces requests, reports while the delay holds, and its release lets requests through", Correct);
}

bool CheckPredator()
{
	BloodsuckerCloak Cloak;
	// The predator states show the predator without cloaking, once.
	bool Correct = Cloak.StartPredator() == ShowPredator && Cloak.Predator() && !Cloak.Cloaked();
	Correct &= Cloak.StartPredator() == Quiet;
	Correct &= Cloak.StopPredator() == ShowDefault && !Cloak.Predator();
	Correct &= Cloak.StopPredator() == Quiet;

	// Entering the cloak twice shows the predator once; leaving it shows the default model once.
	Correct &= Cloak.EnterCloak() == ShowPredator && Cloak.Cloaked();
	Correct &= Cloak.EnterCloak() == Quiet && Cloak.Cloaked();
	Correct &= Cloak.LeaveCloak() == ShowDefault && !Cloak.Cloaked();
	Correct &= Cloak.LeaveCloak() == Quiet;
	return Expect("the predator shows and leaves once, and entering and leaving the cloak change the model once", Correct);
}

bool CheckPins()
{
	// The drag jump pins the predator: it shows the predator again even when it is shown, and keeps it shown.
	BloodsuckerCloak Invisible;
	bool Correct = Invisible.StartPredator() == ShowPredator;
	Correct &= Invisible.PinPredator(true) == ShowPredator && Invisible.Predator();
	Correct &= Invisible.StopPredator() == Quiet && Invisible.LeaveCloak() == Quiet && Invisible.Predator();
	Correct &= Invisible.StartPredator() == ShowPredator;

	// Pinning the default model shows it again even when it is shown, and keeps it shown.
	BloodsuckerCloak Visible;
	Correct &= Visible.PinPredator(false) == ShowDefault && !Visible.Predator();
	Correct &= Visible.StartPredator() == Quiet && Visible.EnterCloak() == Quiet;
	Correct &= Visible.Cloaked() && !Visible.Predator();
	Correct &= Visible.StopPredator() == ShowDefault;
	return Expect("a pinned model shows again, stays shown, and leaves the cloak state alone", Correct);
}

bool CheckConcealment()
{
	BloodsuckerCloak Cloak;
	// Scripts and the alien mode conceal the bloodsucker without the predator.
	Cloak.Conceal();
	bool Correct = Cloak.Concealed() && Cloak.Cloaked() && !Cloak.Predator();
	Cloak.Reveal();
	Correct &= !Cloak.Concealed() && !Cloak.Cloaked();
	return Expect("concealment cloaks without the predator and revealing ends both", Correct);
}

bool CheckInvulnerability()
{
	// The predator, no visibility, or a concealed cloak protect; a cloak alone does not.
	BloodsuckerCloak Predator;
	(void)Predator.StartPredator();
	BloodsuckerCloak Hidden;
	(void)Hidden.Request(Visibility::None, 1000, Delay);
	BloodsuckerCloak Concealed;
	Concealed.Conceal();
	BloodsuckerCloak CloakOnly;
	(void)CloakOnly.PinPredator(false);
	(void)CloakOnly.EnterCloak();
	BloodsuckerCloak Plain;
	(void)Plain.Request(Visibility::Partial, 1000, Delay);
	(void)Plain.Request(Visibility::Full, 2000, Delay);
	return Expect("the predator, no visibility and a concealed cloak are invulnerable, and a bare cloak or full view are not",
		Predator.Invulnerable() && Hidden.Invulnerable() && Concealed.Invulnerable() && !CloakOnly.Invulnerable() && !Plain.Invulnerable());
}

bool CheckCorpse()
{
	BloodsuckerCloak Cloak;
	(void)Cloak.Request(Visibility::Partial, 1000, Delay);
	Cloak.Conceal();
	// A corpse is revealed and leaves its cloak once.
	bool Correct = Cloak.ReleaseCorpse() == ShowDefault && !Cloak.Cloaked() && !Cloak.Concealed() && !Cloak.Predator();
	Correct &= Cloak.ReleaseCorpse() == Quiet;

	// An uncloaked corpse keeps the predator states' model as it is.
	BloodsuckerCloak Predator;
	(void)Predator.StartPredator();
	Correct &= Predator.ReleaseCorpse() == Quiet && Predator.Predator();
	return Expect("a corpse is revealed and leaves its cloak once", Correct);
}

bool CheckSync()
{
	BloodsuckerCloak Client;
	// A legacy client follows the server's level without the delay or the forced level.
	bool Correct = Client.Sync(Visibility::Partial, 0) == ShowPredator && Client.Cloaked();
	Correct &= Client.Sync(Visibility::Partial, 10) == Quiet;
	Correct &= Client.Sync(Visibility::None, 20) == Sound && !Client.Rendered();
	Correct &= Client.Sync(Visibility::Full, 30) == ShowDefault && !Client.Cloaked();
	// Its own requests then wait for the delay from the last synced change.
	Correct &= Client.Request(Visibility::None, 1029, Delay) == Quiet && Client.Request(Visibility::None, 1030, Delay) == Sound;
	return Expect("a legacy client follows the synced level at once and restarts its delay", Correct);
}

bool CheckReset()
{
	BloodsuckerCloak Cloak;
	(void)Cloak.Request(Visibility::Partial, 1000, Delay);
	(void)Cloak.Force(Visibility::None, 2000, Delay);
	(void)Cloak.PinPredator(true);
	Cloak.Conceal();
	Cloak.StartRunaway(2000);
	Cloak.Reset();
	// A new life drops the cloak, the predator, the force, the pin, concealment and the runaway.
	bool Correct = !Cloak.Cloaked() && !Cloak.Predator() && !Cloak.Concealed() && Cloak.Level() == Visibility::None;
	Correct &= Cloak.StartPredator() == ShowPredator;
	Correct &= Cloak.Update(true, 1.f, 2100, Rules) == Quiet;
	Correct &= Cloak.Update(true, 1.f, 3000, Rules) == ShowDefault;
	return Expect("a new life keeps the level and its delay and drops the cloak, predator, force, pin, concealment and runaway", Correct);
}

bool CheckUpdates()
{
	BloodsuckerCloak Cloak;
	// The enemy closes in from far away; each update requests the level for its distance.
	bool Correct = Cloak.Update(true, 20.f, 1000, Rules) == Sound && Cloak.Level() == Visibility::None;
	Correct &= Cloak.Update(true, 6.f, 1500, Rules) == Quiet;
	Correct &= Cloak.Update(true, 6.f, 2000, Rules) == ShowPredator;
	Correct &= Cloak.Update(true, 3.f, 3000, Rules) == ShowDefault && Cloak.SeenByAI();

	// A hit starts a runaway that hides it beside its enemy, and clearing it brings it back into view.
	Cloak.StartRunaway(4000);
	Correct &= Cloak.Update(true, 1.f, 4000, Rules) == ShowPredator;
	Correct &= Cloak.Update(true, 1.f, 5000, Rules) == Sound && Cloak.Level() == Visibility::None;
	Cloak.ClearRunaway();
	Correct &= Cloak.Update(true, 1.f, 6000, Rules) == ShowDefault;

	// A corpse returns to full view.
	(void)Cloak.Update(true, 20.f, 7000, Rules);
	Correct &= Cloak.Update(false, 20.f, 8000, Rules) == Quiet && Cloak.Level() == Visibility::Full;
	return Expect("updates request the level for the enemy's distance, a runaway hides beside the enemy, and a corpse returns to view", Correct);
}

bool CheckTicks()
{
	// On 20 ms worker ticks and on 16 ms frames the level changes on the first update once the delay has passed.
	BloodsuckerCloak Ticks;
	(void)Ticks.Request(Visibility::Full, 1000, Delay);
	u32 TickChange = 0;
	for (u32 Now = 1000; Now <= 3000 && !TickChange; Now += 20)
	{
		TickChange = Ticks.Update(true, 6.f, Now, Rules) == ShowPredator ? Now : 0;
	}
	BloodsuckerCloak Frames;
	(void)Frames.Request(Visibility::Full, 1000, Delay);
	u32 FrameChange = 0;
	for (u32 Now = 1000; Now <= 3000 && !FrameChange; Now += 16)
	{
		FrameChange = Frames.Update(true, 6.f, Now, Rules) == ShowPredator ? Now : 0;
	}
	return Expect("ticks and frames change the level on the first update after the delay", TickChange == 2000 && FrameChange == 2008);
}
}

bool Run()
{
	bool Passed = CheckSelection();
	Passed &= CheckRunaway();
	Passed &= CheckRequests();
	Passed &= CheckClock();
	Passed &= CheckForce();
	Passed &= CheckPredator();
	Passed &= CheckPins();
	Passed &= CheckConcealment();
	Passed &= CheckInvulnerability();
	Passed &= CheckCorpse();
	Passed &= CheckSync();
	Passed &= CheckReset();
	Passed &= CheckUpdates();
	Passed &= CheckTicks();
	if (Passed)
	{
		std::puts("Bloodsucker cloak checks passed");
	}
	return Passed;
}
}
