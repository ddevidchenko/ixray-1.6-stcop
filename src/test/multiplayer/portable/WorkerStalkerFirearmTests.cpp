#include "../../../xrGame/Multiplayer/WorkerFixedTickDriver.h"
#include "../../../xrGame/Multiplayer/WorkerStalkerFirearm.h"

#include <cstdio>
#include <vector>

namespace WorkerStalkerFirearmTests
{
namespace
{
using namespace Multiplayer;
using namespace Multiplayer::Coop;
using namespace std::chrono_literals;

constexpr WorkerFixedTickDriver::TimePoint Start{};
constexpr WorkerFirearmBinding Equipped{{11, 6, 6}, 21, 17};
constexpr WorkerFirearmBinding Reequipped{{11, 6, 6}, 21, 26};
constexpr WorkerFirearmBinding Respawned{{11, 18, 18}, 21, 17};

class Recorder final : public IWorkerFirearmExecutor
{
public:
	ActionDecision Advance(const WorkerFirearmStep& Step) noexcept override
	{
		Calls.push_back(Step);
		return {true};
	}

	std::vector<WorkerFirearmStep> Calls;
};

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

bool CheckCartridgeOwnership()
{
	return Expect("the fixed tick owns only standalone local stalker primary cartridges",
		UsesWorkerStalkerCartridges(true, StalkerRole::Authority, true, true) &&
		!UsesWorkerStalkerCartridges(false, StalkerRole::Authority, true, true) &&
		!UsesWorkerStalkerCartridges(true, StalkerRole::Replica, true, true) &&
		!UsesWorkerStalkerCartridges(true, StalkerRole::Inactive, true, true) &&
		!UsesWorkerStalkerCartridges(true, StalkerRole::Authority, false, true) &&
		!UsesWorkerStalkerCartridges(true, StalkerRole::Authority, true, false));
}

bool CheckPhaseOrdering()
{
	WorkerFixedTickDriver Driver(Start);
	const auto& Authority = Driver.Authority();
	WorkerStalkerFirearm Firearm;
	Recorder Weapon;
	const auto NoOp = [](u64) { return true; };
	f32 SolvedX = 0.f;
	bool Ordered = true;
	bool Working = false;
	bool FailPhysics = false;
	const auto Advance = [&](auto Now, bool Paused) {
		return Driver.Advance(Now, Paused, NoOp, [&](u64 Tick) {
			Working = Tick != 2;
			Ordered &= !Firearm.CapturePose(Authority, {Tick, Equipped, {0.f, 0.f, 0.f}, {1.f, 0.f, 0.f}}, Weapon);
			Ordered &= Firearm.RunWeapons(Authority, Equipped, Working) == std::unexpected(WorkerFirearmError::WrongPhase);
			return true;
		}, NoOp, [&](u64, u32) {
			SolvedX += 1.f;
			return !FailPhysics;
		}, [&](u64 Tick) {
			Ordered &= Firearm.CapturePose(Authority, {Tick, Equipped, {SolvedX, 2.f, 3.f}, {0.f, 0.f, 2.f}}, Weapon);
			Ordered &= !Firearm.CapturePose(Authority, {Tick, Equipped, {99.f, 0.f, 0.f}, {1.f, 0.f, 0.f}}, Weapon);
			Ordered &= !Firearm.CapturePose(Authority, {Tick - 1, Reequipped, {99.f, 0.f, 0.f}, {1.f, 0.f, 0.f}}, Weapon);
			return true;
		}, [&](u64) {
			Ordered &= Firearm.RunWeapons(Authority, Equipped, Working).has_value();
			Ordered &= Firearm.RunWeapons(Authority, Equipped, Working) == std::unexpected(WorkerFirearmError::AlreadyExecuted);
			return true;
		}, NoOp, [](u64) {});
	};

	bool Passed = Expect("a frame without a tick never calls the cartridge backend",
		Advance(Start + 19ms, false) && Weapon.Calls.empty());
	Passed &= Expect("catch-up executes exactly one pass for each fresh post-physics pose",
		Advance(Start + 60ms, false) && Ordered && Weapon.Calls.size() == 3);
	if (Weapon.Calls.size() == 3)
	{
		for (u64 Tick = 1; Tick <= 3; ++Tick)
		{
			const auto& Step = Weapon.Calls[Tick - 1];
			Passed &= Expect("the backend receives the native working state and that tick's solved muzzle",
				Step.Intent == WorkerFireIntent{Tick, Equipped, Tick != 2, {}} &&
				Step.Pose == WorkerFirearmPose{Tick, Equipped, {3.f * static_cast<f32>(Tick), 2.f, 3.f}, {0.f, 0.f, 1.f}} &&
				Step.TickDuration == 20ms);
		}
	}
	Passed &= Expect("a pause runs no cartridge passes", Advance(Start + 120ms, true) && Weapon.Calls.size() == 3);
	Passed &= Expect("resuming discards time spent paused",
		Advance(Start + 140ms, false) && Driver.CompletedTick() == 3 && Weapon.Calls.size() == 3);
	FailPhysics = true;
	Passed &= Expect("a failed solver step never reaches the cartridge backend",
		!Advance(Start + 160ms, false) && Driver.CompletedTick() == 3 && !Driver.IsReady() && Weapon.Calls.size() == 3);
	return Passed;
}

bool CheckLifetimeAndMissingPose()
{
	AuthoritativeMap Authority(AuthoritativeMap::TickMode::FixedStep);
	if (!Authority.Initialize([] { return true; }))
	{
		return false;
	}
	WorkerStalkerFirearm Firearm;
	Recorder Original, Replacement;
	bool Passed = true;
	const auto Result = Authority.TickFixedPhases(60ms, [&](TickPhaseContext Phase) {
		const auto Tick = Phase.Tick;
		if (Phase.Phase == TickPhase::PoseHistory && Tick != 2)
		{
			const bool First = Tick == 1;
			Passed &= Expect("the sampled birth can bind its own backend",
				Firearm.CapturePose(Authority, {Tick, First ? Equipped : Reequipped, {1.f, 2.f, 3.f}, {1.f, 0.f, 0.f}},
					First ? Original : Replacement));
		}
		if (Phase.Phase == TickPhase::PoseHistory && Tick == 2)
		{
			Passed &= Expect("a zero direction cannot replace the prior sample",
				!Firearm.CapturePose(Authority, {Tick, Equipped, {1.f, 2.f, 3.f}, {}}, Original));
		}
		if (Phase.Phase == TickPhase::Weapons)
		{
			if (Tick == 1)
			{
				Passed &= Expect("a replaced weapon or shooter cannot use the old pose even with recycled IDs",
					Firearm.RunWeapons(Authority, Reequipped, true) == std::unexpected(WorkerFirearmError::WrongBinding) &&
					Firearm.RunWeapons(Authority, Respawned, true) == std::unexpected(WorkerFirearmError::WrongBinding));
			}
			else if (Tick == 2)
			{
				Passed &= Expect("a tick without a sample cannot reuse the previous pose",
					Firearm.RunWeapons(Authority, Equipped, true) == std::unexpected(WorkerFirearmError::MissingPose));
			}
			else
			{
				Passed &= Expect("the replacement can run after its own sample",
					Firearm.RunWeapons(Authority, Reequipped, true).has_value());
			}
		}
		return true;
	}, [](u64) {});
	return Passed && Expect("only the replacement ran a pass", Result && Original.Calls.empty() && Replacement.Calls.size() == 1);
}

bool CheckRecharge()
{
	AuthoritativeMap Authority(AuthoritativeMap::TickMode::FixedStep);
	if (!Authority.Initialize([] { return true; }))
	{
		return false;
	}
	bool Passed = Expect("the first cycle needs no recharge", WorkerStalkerRechargeReady(Authority, {}, 40ms));
	Passed &= Expect("zero recharge permits immediate reuse",
		WorkerStalkerRechargeReady(Authority, 0, 0ms));
	const auto Result = Authority.TickFixedPhases(60ms, [&](TickPhaseContext Phase) {
		if (Phase.Phase == TickPhase::Decisions)
		{
			Passed &= Expect("recharge is due on its simulation tick during catch-up",
				WorkerStalkerRechargeReady(Authority, 1, 40ms) == (Phase.Tick == 3));
			Passed &= Expect("a fractional remainder delays recharge to the next tick",
				!WorkerStalkerRechargeReady(Authority, 1, 41ms));
		}
		return true;
	}, [](u64) {});
	return Passed && Expect("outside phases recharge uses the last completed tick",
		Result && WorkerStalkerRechargeReady(Authority, 1, 40ms) &&
		!WorkerStalkerRechargeReady(Authority, 1, 41ms));
}
}

bool Run()
{
	bool Passed = CheckCartridgeOwnership();
	Passed &= CheckPhaseOrdering();
	Passed &= CheckLifetimeAndMissingPose();
	Passed &= CheckRecharge();
	return Passed;
}
}

