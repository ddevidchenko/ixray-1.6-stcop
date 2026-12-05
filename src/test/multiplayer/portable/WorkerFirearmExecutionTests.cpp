#include "../../../xrGame/Multiplayer/WorkerFirearmExecution.h"
#include "../../../xrGame/Multiplayer/FixedTickPlayerActions.h"

#include <cstdio>
#include <limits>
#include <utility>
#include <vector>

namespace WorkerFirearmExecutionTests
{
namespace
{
using namespace Multiplayer;
using namespace Multiplayer::Coop;
using namespace std::chrono_literals;

constexpr WorkerFirearmBinding Binding{{12, 8, 3}, 15, 47};

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

WorkerFirearmPose Pose(u64 Tick, f32 X = 0.f)
{
	return {Tick, Binding, {X, 1.f, 2.f}, {0.f, 0.f, 2.f}};
}

class Recorder final : public IWorkerFirearmExecutor
{
public:
	ActionDecision Advance(const WorkerFirearmStep& Step) noexcept override
	{
		Calls.push_back(Step);
		if (auto* Nested = std::exchange(Reenter, nullptr))
		{
			const auto Result = Nested->Execute(Step.Intent);
			ReentryRejected = Result == std::unexpected(WorkerFirearmError::AlreadyExecuted);
		}
		return Step.Intent.TriggerHeld || Step.Intent.PressId ? Decision : ActionDecision{true};
	}

	std::vector<WorkerFirearmStep> Calls;
	ActionDecision Decision{true, 0, 72};
	WorkerFirearmExecution* Reenter = nullptr;
	bool ReentryRejected = false;
};

bool CheckCatchUpUsesSolvedPose()
{
	AuthoritativeMap Map(AuthoritativeMap::TickMode::FixedStep);
	if (!Map.Initialize([] { return true; }))
	{
		return false;
	}
	Recorder Backend;
	WorkerFirearmExecution Firearm(Map, Binding, Backend);
	f32 BodyX = 0.f;
	WorkerFireIntent First{1, Binding, true, 0};
	std::vector<u64> Published;
	bool Ordered = true;
	const auto Advance = [&](TickPhaseContext Phase) {
		switch (Phase.Phase)
		{
		case TickPhase::Prepare:
			BodyX += 2.f;
			break;
		case TickPhase::Physics:
			BodyX += 1.f;
			break;
		case TickPhase::PoseHistory:
			Ordered &= Firearm.CapturePose(Pose(Phase.Tick, BodyX));
			break;
		case TickPhase::Weapons:
		{
			if (Phase.Tick != First.Tick)
			{
				Ordered &= Firearm.Execute(First) == std::unexpected(WorkerFirearmError::WrongTick);
			}
			const auto Intent = Phase.Tick == First.Tick ? First : WorkerFireIntent{Phase.Tick, Binding};
			const auto Result = Firearm.Execute(Intent);
			const auto Shot = Phase.Tick == First.Tick ? std::optional<u64>(72) : std::nullopt;
			Ordered &= Result && Result->Accepted && Result->ShotId == Shot &&
				Firearm.Execute(Intent) == std::unexpected(WorkerFirearmError::AlreadyExecuted);
			break;
		}
		default: break;
		}
		return true;
	};
	const auto Publish = [&](u64 Tick) {
		Ordered &= !Map.ActiveTickPhase();
		Published.push_back(Tick);
	};
	bool Passed = Expect("an outer update with no complete tick leaves the firearm and pose unchanged",
		Map.TickFixedPhases(19ms, Advance, Publish) == FixedStepClock::Update{0, 0, 19ms, 0ns} &&
		BodyX == 0.f && Backend.Calls.empty() && Published.empty());
	const auto Result = Map.TickFixedPhases(61ms, Advance, Publish);
	Passed &= Expect("catch-up executes one firearm pass per tick, including idle trigger state",
		Result == FixedStepClock::Update{4, 4, 0ns, 0ns} && Ordered && Backend.Calls.size() == 4 &&
		Published == std::vector<u64>{1, 2, 3, 4});
	for (std::size_t Index = 0; Index < Backend.Calls.size(); ++Index)
	{
		const auto& Step = Backend.Calls[Index];
		const u64 Tick = Index + 1;
		const WorkerFireIntent Intent = Tick == First.Tick ? First : WorkerFireIntent{Tick, Binding};
		const xr_array<f32, 3> Origin{static_cast<f32>(5 * Tick), 1.f, 2.f};
		Passed &= Expect("the backend receives simulation elapsed time and the solved origin for the exact tick",
			Step.TickDuration == 20ms && Step.Intent == Intent && Step.Pose.Tick == Tick && Step.Pose.Binding == Binding &&
			Step.Pose.Origin == Origin && Step.Pose.Direction == xr_array<f32, 3>{0.f, 0.f, 1.f});
	}
	return Passed;
}

bool CheckScopeGeometryAndPhase()
{
	AuthoritativeMap Map(AuthoritativeMap::TickMode::FixedStep);
	Recorder Backend;
	WorkerFirearmExecution Firearm(Map, Binding, Backend);
	auto Unassigned = Binding;
	Unassigned.WeaponBirth = 0;
	WorkerFirearmExecution Unbound(Map, Unassigned, Backend);
	Backend.Decision = {false, 13};
	Backend.Reenter = &Firearm;
	const WorkerFireIntent Intent{1, Binding, true, 41};
	WorkerFireIntent WrongActor = Intent;
	++WrongActor.Binding.Shooter.LifeId;
	WorkerFireIntent WrongWeapon = Intent;
	++WrongWeapon.Binding.WeaponBirth;
	bool Passed = Expect("a firearm cannot capture or execute outside a phased tick",
		!Firearm.CapturePose(Pose(1)) && Firearm.Execute(Intent) == std::unexpected(WorkerFirearmError::WrongPhase) &&
		Map.Initialize([] { return true; }));
	const auto Update = Map.TickFixedPhases(40ms, [&](TickPhaseContext Phase) {
		const WorkerFireIntent Current{Phase.Tick, Binding, true, 41};
		auto Sample = Pose(Phase.Tick, 10.f);
		switch (Phase.Phase)
		{
		case TickPhase::Boundary:
		case TickPhase::Decisions:
		case TickPhase::Prepare:
		case TickPhase::Physics:
		case TickPhase::ResolveAndCommit:
			Passed &= Expect("only PoseHistory captures and only Weapons executes",
				!Firearm.CapturePose(Sample) && Firearm.Execute(Current) == std::unexpected(WorkerFirearmError::WrongPhase));
			break;
		case TickPhase::PoseHistory:
			if (Phase.Tick == 1)
			{
				auto WrongBirth = Sample;
				++WrongBirth.Binding.WeaponBirth;
				auto Nonfinite = Sample;
				Nonfinite.Origin[0] = std::numeric_limits<f32>::infinity();
				auto BadDirection = Sample;
				BadDirection.Direction[0] = std::numeric_limits<f32>::quiet_NaN();
				auto ZeroDirection = Sample;
				ZeroDirection.Direction = {};
				auto UnboundPose = Sample;
				UnboundPose.Binding = Unassigned;
				Passed &= Expect("invalid geometry, generations and pose timestamps cannot supply a firearm pose",
					!Unbound.CapturePose(UnboundPose) && !Firearm.CapturePose(WrongBirth) && !Firearm.CapturePose(Nonfinite) &&
					!Firearm.CapturePose(BadDirection) && !Firearm.CapturePose(ZeroDirection) &&
					!Firearm.CapturePose(Pose(0)) && !Firearm.CapturePose(Pose(2)));
				Passed &= Expect("the first valid post-physics pose is immutable for the tick",
					Firearm.CapturePose(Sample) && !Firearm.CapturePose(Pose(1, 20.f)) &&
					Firearm.Execute(Current) == std::unexpected(WorkerFirearmError::WrongPhase));
			}
			break;
		case TickPhase::Weapons:
			if (Phase.Tick == 1)
			{
				Passed &= Expect("future intent or another binding cannot consume the valid execution slot",
					Firearm.Execute({2, Binding, true, 41}) == std::unexpected(WorkerFirearmError::WrongTick) &&
					Unbound.Execute({Phase.Tick, Unassigned, true, 41}) == std::unexpected(WorkerFirearmError::WrongBinding) &&
					Firearm.Execute(WrongActor) == std::unexpected(WorkerFirearmError::WrongBinding) &&
					Firearm.Execute(WrongWeapon) == std::unexpected(WorkerFirearmError::WrongBinding));
				const auto Rejection = Firearm.Execute(Current);
				Passed &= Expect("a gameplay rejection consumes the tick and reports the backend reason",
					Rejection && !Rejection->Accepted && Rejection->Reason == 13 && !Rejection->ShotId &&
					Backend.ReentryRejected && Firearm.Execute(Current) == std::unexpected(WorkerFirearmError::AlreadyExecuted));
			}
			else
			{
				Passed &= Expect("an old pose cannot be reused or repaired during execution",
					!Firearm.CapturePose(Sample) && Firearm.Execute(Current) == std::unexpected(WorkerFirearmError::MissingPose));
			}
			break;
		default: break;
		}
		return true;
	}, [](u64) {});
	Passed &= Expect("only the valid pose reached the firearm backend", Update && Backend.Calls.size() == 1 &&
		Backend.Calls.front().Pose.Origin == xr_array<f32, 3>{10.f, 1.f, 2.f});
	return Passed;
}
bool CheckActionHandoff(bool Commit)
{
	AuthoritativeMap Map(AuthoritativeMap::TickMode::FixedStep);
	if (!Map.Initialize([] { return true; }))
	{
		return false;
	}
	Recorder Backend;
	WorkerFirearmExecution Firearm(Map, Binding, Backend);
	constexpr Ipc::MapActor Actor{31, 4, Binding.Shooter};
	constexpr u32 Epoch = 7;
	constexpr InputAction Press{0, 100, InputActionKind::FirePress, 0};
	constexpr PlayerActionInput Input{Actor, Epoch, Press};
	FixedTickPlayerActions Actions(Map, Actor, Epoch, 8);
	if (!Expect("the action window owns the press and coalesces the retry before execution",
		Actions.Stage(Input).Status == ActionReceiptStatus::Queued &&
		Actions.Stage(Input).Status == ActionReceiptStatus::Retry))
	{
		return false;
	}

	bool WeaponsRan = true;
	const auto Run = [&](TickPhaseContext Phase) {
		switch (Phase.Phase)
		{
		case TickPhase::PoseHistory:
			return Firearm.CapturePose(Pose(Phase.Tick));
		case TickPhase::Weapons:
		{
			const bool HasPress = Actions.RunNext([&](u64 Tick, const InputAction& Action) {
				const auto Decision = Firearm.Execute({Tick, Binding, false, Action.Id});
				WeaponsRan &= Decision.has_value() && Action == Press && !Actions.Result(Press.Id);
				return Decision.value_or(ActionDecision{false});
			});
			WeaponsRan &= HasPress == (Phase.Tick == 1);
			if (!HasPress)
			{
				WeaponsRan &= Firearm.Execute({Phase.Tick, Binding}).has_value();
			}
			break;
		}
		case TickPhase::ResolveAndCommit: return Commit;
		default: break;
		}
		return true;
	};
	const FixedTickActionResult Accepted{Press.Id, 1, ActionOutcome::Accepted, 0, 72};
	const auto Update = Map.TickFixedPhases(20ms, Run, [](u64) {});
	if (!Commit)
	{
		return Expect("an aborted tick keeps its executed press out of publication and cannot replay it",
			Update == FixedStepClock::Update{0, 0, 0ns, 0ns} && WeaponsRan && Backend.Calls.size() == 1 &&
			!Actions.Result(Press.Id) && !Actions.PeekSubmission() && !Map.TickFixedPhases(20ms, Run, [](u64) {}));
	}
	bool Passed = Expect("a committed press with the trigger released publishes the shot ID through the action window",
		Update == FixedStepClock::Update{1, 1, 0ns, 0ns} && WeaponsRan && Backend.Calls.size() == 1 &&
		Backend.Calls.front().Intent == WorkerFireIntent{1, Binding, false, Press.Id} &&
		Actions.Result(Press.Id) == Accepted && Actions.Stage(Input) == ActionReceipt{ActionReceiptStatus::Retry, Accepted});
	Passed &= Expect("the retry reuses the result and supplies only neutral intent on the next tick",
		Map.TickFixedPhases(20ms, Run, [](u64) {}) == FixedStepClock::Update{1, 2, 0ns, 0ns} &&
		WeaponsRan && Backend.Calls.size() == 2 && Backend.Calls.front().Intent.PressId == Press.Id &&
		Backend.Calls.back().Intent == WorkerFireIntent{2, Binding});
	return Passed;
}

}

bool Run()
{
	const bool Cadence = CheckCatchUpUsesSolvedPose();
	const bool Scope = CheckScopeGeometryAndPhase();
	const bool Committed = CheckActionHandoff(true);
	return CheckActionHandoff(false) && Cadence && Scope && Committed;
}
}

