#include "../../../xrGame/Multiplayer/FixedTickPlayerInput.h"
#include "../../../xrGame/Multiplayer/WorkerFixedTickDriver.h"
#include "../../../xrGame/Multiplayer/WorkerPlayerFirearm.h"

#include <cstdio>
#include <vector>

namespace WorkerPlayerFirearmTests
{
namespace
{
using namespace Multiplayer;
using namespace Multiplayer::Coop;
using namespace std::chrono_literals;

constexpr WorkerFixedTickDriver::TimePoint Start{};
constexpr Ipc::MapActor Actor{19, 3, {2, 6, 1}};
constexpr u32 Epoch = 7;
constexpr WorkerFirearmBinding FirstWeapon{Actor.Body, 8, 24};
constexpr WorkerFirearmBinding Replacement{Actor.Body, 8, 25};
constexpr u32 Lifetime = 4;
constexpr u16 Fire = static_cast<u16>(HeldButton::Fire);

bool Expect(const char* What, bool Result)
{
	if (!Result)
	{
		std::fprintf(stderr, "Worker player firearm: %s\n", What);
	}
	return Result;
}

class Magazine final : public IWorkerFirearmExecutor
{
public:
	Magazine(WorkerFirearmBinding Binding, s8 QueueSize) : Firearm(Binding), QueueSize(QueueSize) {}

	ActionDecision Advance(const WorkerFirearmStep& Step) noexcept override
	{
		Intents.push_back(Step.Intent);
		return Firearm.Advance(Step, {QueueSize, 20ms}, false,
			[this](const WorkerFirearmPose& Pose, WorkerCartridgeSource, u32) noexcept {
				Shots.push_back(Pose);
				return ActionDecision{true, 0, Pose.Tick + 100};
			});
	}

	std::vector<WorkerFireIntent> Intents;
	std::vector<WorkerFirearmPose> Shots;

private:
	WorkerMagazineFirearm Firearm;
	s8 QueueSize;
};

class Fixture
{
public:
	std::optional<FixedStepClock::Update> Advance(WorkerFixedTickDriver::TimePoint Now, bool Paused = false)
	{
		return Driver.Advance(Now, Paused, [](u64) { return true; }, [](u64) { return true; }, [&](u64) {
			Movement.PrepareMovement([&](const std::optional<UserCommand>&) { return CanApplyMovement; });
			return true;
		}, [&](u64, u32) {
			++SolvedX;
			return true;
		}, [&](u64 Tick) {
			++Captures;
			Captured &= Player.BindWeapon(SampleBinding, *Backend);
			if (Capture)
			{
				Captured &= Player.CapturePose({Tick, SampleBinding, {SolvedX, 2.f, 3.f}, {0.f, 0.f, 2.f}});
			}
			return true;
		}, [&](u64) {
			const auto Head = Player.PeekSubmission(Epoch);
			Player.RunWeapons(Current, Movement.AppliedThisTick());
			Player.RunWeapons(Current, Movement.AppliedThisTick());
			HiddenUntilCommit &= Player.PeekSubmission(Epoch) == Head;
			return true;
		}, [](u64) { return true; }, [&](u64) { Published = Player.PeekSubmission(Epoch); });
	}

	WorkerFixedTickDriver Driver{Start};
	FixedTickPlayerInput Movement{Driver.Authority(), Actor, Epoch};
	WorkerPlayerFirearm Player{Driver.Authority(), Actor, Epoch, Lifetime};
	Magazine First{FirstWeapon, 1};
	Magazine Second{Replacement, -1};
	Magazine* Backend = &First;
	WorkerFirearmBinding SampleBinding = FirstWeapon;
	std::optional<WorkerFirearmBinding> Current = FirstWeapon;
	bool CanApplyMovement = true;
	f32 SolvedX = 0.f;
	u32 Captures = 0;
	bool Capture = true;
	bool Captured = true;
	bool HiddenUntilCommit = true;
	std::optional<ActionResultSubmission> Published;
};

bool CheckCatchUpAndPressRetry()
{
	Fixture Host;
	constexpr PlayerActionInput Press{Actor, Epoch, {0, 0, InputActionKind::FirePress, 0}};
	bool Passed = Expect("a released press queues once before the tick", Host.Player.StageAction(Press).Status == ActionReceiptStatus::Queued &&
		Host.Player.StageAction(Press).Status == ActionReceiptStatus::Retry && !Host.Player.PeekSubmission(Epoch));
	Passed &= Expect("a frame before the deadline does not capture or fire",
		Host.Advance(Start + 19ms).has_value() && Host.Captures == 0 && Host.First.Intents.empty());
	Passed &= Expect("catch-up refreshes the solved muzzle and advances the same weapon once per due tick",
		Host.Advance(Start + 60ms) == FixedStepClock::Update{3, 3} && Host.Captures == 3 && Host.Captured &&
		Host.First.Intents == std::vector<WorkerFireIntent>{{1, FirstWeapon, false, 0}, {2, FirstWeapon}, {3, FirstWeapon}} &&
		Host.First.Shots == std::vector<WorkerFirearmPose>{{1, FirstWeapon, {3.f, 2.f, 3.f}, {0.f, 0.f, 1.f}}});
	const auto Head = Host.Published;
	const FixedTickActionResult Accepted{0, 1, ActionOutcome::Accepted, 0, 101};
	Passed &= Expect("only the committed press result can be offered for reliable delivery",
		Host.HiddenUntilCommit && Head && Head->Result == Accepted && !Host.Player.PeekSubmission(Epoch + 1));
	if (Head)
	{
		auto Wrong = *Head;
		++Wrong.ConnectionEpoch;
		Passed &= Expect("only the exact delivery confirmation retires the demand",
			!Host.Player.ConfirmSubmission(Wrong) && Host.Player.PeekSubmission(Epoch) == Head &&
			Host.Player.ConfirmSubmission(*Head) && !Host.Player.PeekSubmission(Epoch));
		Passed &= Expect("retry reoffers the cached outcome without firing",
			Host.Player.StageAction(Press) == ActionReceipt{ActionReceiptStatus::Retry, Accepted} &&
			Host.Advance(Start + 80ms).has_value() && Host.Published && Host.Published->Result == Accepted &&
			Host.Published->DemandId != Head->DemandId && Host.First.Shots.size() == 1);
	}
	return Passed;
}

bool CheckBindingAndMissingPose()
{
	Fixture Host;
	constexpr PlayerActionInput Initial{Actor, Epoch, {0, 0, InputActionKind::FirePress, 0}};
	constexpr PlayerActionInput Late{Actor, Epoch, {1, 0, InputActionKind::FirePress, 0}};
	Host.Current = Replacement;
	bool Passed = Expect("a recycled weapon ID between pose capture and execution cannot use the old pose",
		Host.Player.StageAction(Initial).Status == ActionReceiptStatus::Queued && Host.Advance(Start + 20ms).has_value() &&
		Host.First.Intents.empty() && Host.Published &&
		Host.Published->Result == FixedTickActionResult{0, 1, ActionOutcome::Rejected,
			static_cast<u16>(WorkerMagazineFireError::Unavailable), {}});
	if (Host.Published)
	{
		Passed &= Host.Player.ConfirmSubmission(*Host.Published);
	}

	Host.Player.ForgetWeapon();
	Host.SampleBinding = Replacement;
	Host.Backend = &Host.Second;
	Passed &= Expect("a replacement can use its own fresh sample at the next tick",
		Host.Player.StageAction(Late).Status == ActionReceiptStatus::Queued && Host.Advance(Start + 40ms).has_value() &&
		Host.Player.WeaponBinding() == Replacement && Host.Second.Shots.size() == 1 &&
		Host.Second.Shots.front().Origin[0] == 6.f && Host.Second.Shots.front().Binding == Replacement);
	if (Host.Published)
	{
		Passed &= Host.Player.ConfirmSubmission(*Host.Published);
	}
	Host.Capture = false;
	auto Missing = Late;
	Missing.Action.Id = 2;
	Passed &= Expect("a valid live binding cannot reuse its prior tick pose when capture is skipped",
		Host.Player.StageAction(Missing).Status == ActionReceiptStatus::Queued && Host.Advance(Start + 60ms).has_value() &&
		Host.Second.Intents.size() == 1 && Host.Player.WeaponBinding() == Replacement && Host.Published &&
		Host.Published->Result == FixedTickActionResult{2, 3, ActionOutcome::Rejected,
			static_cast<u16>(WorkerMagazineFireError::Unavailable), {}});
	return Passed;
}

bool CheckHeldAndNonFireActions()
{
	Fixture Host;
	Host.Player.ForgetWeapon();
	Host.SampleBinding = Replacement;
	Host.Current = Replacement;
	Host.Backend = &Host.Second;
	constexpr Ipc::MapGameplayInput Held{Actor, Epoch, {0, 0, 0, 0, 0, 0, Fire}};
	constexpr PlayerActionInput Reload{Actor, Epoch, {0, 0, InputActionKind::Reload, 0}};
	auto Stale = Held;
	--Stale.ConnectionEpoch;
	auto OtherLife = Held;
	++OtherLife.Actor.Body.LifeId;
	Host.Player.RunWeapons(Replacement, Host.Movement.AppliedThisTick());
	bool Passed = Expect("only the exact held input binding can arm the weapon",
		!Host.Movement.Stage(Stale) && !Host.Movement.Stage(OtherLife) && Host.Movement.Stage(Held) &&
		Host.Player.StageAction(Reload).Status == ActionReceiptStatus::Queued &&
		!Host.Player.BindWeapon(Replacement, Host.Second) && !Host.Player.WeaponBinding());
	Passed &= Expect("old frame time cannot advance a paused weapon",
		Host.Advance(Start + 1s, true).has_value() && Host.Advance(Start + 2s).has_value() &&
		Host.Second.Intents.empty() && Host.Captures == 0);
	Passed &= Expect("an unrelated action is rejected while automatic hold still uses each solved muzzle",
		Host.Advance(Start + 2080ms).has_value() && Host.Second.Shots.size() == 4 &&
		Host.Second.Shots.front().Origin[0] == 3.f && Host.Second.Shots.back().Origin[0] == 12.f &&
		Host.Published && Host.Published->Result == FixedTickActionResult{0, 1, ActionOutcome::Rejected,
			static_cast<u16>(WorkerMagazineFireError::Unsupported), {}});
	Passed &= Expect("a duplicate command cannot renew the fixed-tick hold",
		!Host.Movement.Stage(Held) && Host.Advance(Start + 2160ms).has_value() &&
		Host.Advance(Start + 2240ms).has_value() && Host.Advance(Start + 2260ms).has_value() &&
		Host.Second.Shots.size() == 12 && Host.Second.Intents.size() == 13 && !Host.Second.Intents.back().TriggerHeld);

	auto Resume = Held;
	Resume.Command.Sequence = 1;
	auto Release = Held;
	Release.Command.Sequence = 2;
	Release.Command.HeldButtons = 0;
	Passed &= Expect("new held input can resume firing and release stops it on the next tick",
		Host.Movement.Stage(Resume) && Host.Advance(Start + 2280ms).has_value() &&
		Host.Movement.Stage(Release) && Host.Advance(Start + 2300ms).has_value() &&
		Host.Second.Shots.size() == 13 && Host.Second.Intents.size() == 15 && !Host.Second.Intents.back().TriggerHeld);

	Host.CanApplyMovement = false;
	Resume.Command.Sequence = 3;
	Passed &= Expect("a held command that movement skipped cannot fire the equipped weapon",
		Host.Movement.Stage(Resume) && Host.Advance(Start + 2320ms).has_value() &&
		Host.Second.Intents.size() == 16 && !Host.Second.Intents.back().TriggerHeld && Host.Second.Shots.size() == 13);
	constexpr PlayerActionInput Press{Actor, Epoch, {1, 3, InputActionKind::FirePress, 0}};
	Passed &= Expect("a discrete press still has its own execution path",
		Host.Player.StageAction(Press).Status == ActionReceiptStatus::Queued && Host.Advance(Start + 2340ms).has_value() &&
		Host.Second.Intents.back().PressId == 1 && Host.Second.Shots.size() == 14);
	return Passed;
}
}

bool Run()
{
	const bool CatchUp = CheckCatchUpAndPressRetry();
	const bool Binding = CheckBindingAndMissingPose();
	return CheckHeldAndNonFireActions() && Binding && CatchUp;
}
}

