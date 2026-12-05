#include "../../../xrGame/Multiplayer/WorkerMagazineFirearm.h"

#include <cstdio>
#include <limits>
#include <vector>

namespace WorkerMagazineFirearmTests
{
namespace
{
using namespace Multiplayer;
using namespace Multiplayer::Coop;
using namespace std::chrono_literals;

constexpr WorkerFirearmBinding Binding{{2, 6, 1}, 8, 24};

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

WorkerFirearmStep Step(u64 Tick, bool Held, std::optional<u32> Press = {})
{
	return {20ms, {Tick, Binding, Held, Press}, {Tick, Binding, {static_cast<f32>(Tick), 2.f, 3.f}, {0.f, 0.f, 1.f}}};
}

struct Shot
{
	WorkerCartridgeSource Source;
	u64 Tick;
	u32 Round;
	xr_array<f32, 3> Origin;
	xr_array<f32, 3> Direction;

	bool operator==(const Shot&) const = default;
};

class Fixture
{
public:
	explicit Fixture(FixedStepClock::Duration Remaining = {}) : Firearm(Binding, Remaining) {}

	ActionDecision Advance(const WorkerFirearmStep& Step, WorkerMagazineTiming Timing, bool UsesChamber = false)
	{
		return Firearm.Advance(Step, Timing, UsesChamber, [this](const WorkerFirearmPose& Pose, WorkerCartridgeSource Source, u32 Round) noexcept {
			auto& Ammo = Source == WorkerCartridgeSource::Chamber ? Chamber : Magazine;
			if (Blocked)
			{
				return RejectMagazineFire(WorkerMagazineFireError::Blocked);
			}
			if (!Ammo)
			{
				return RejectMagazineFire(WorkerMagazineFireError::Empty);
			}
			--Ammo;
			Shots.push_back({Source, Pose.Tick, Round, Pose.Origin, Pose.Direction});
			return ActionDecision{true};
		});
	}

	WorkerMagazineFirearm Firearm;
	std::vector<Shot> Shots;
	u32 Magazine = 12;
	u32 Chamber = 1;
	bool Blocked = false;
};

bool CheckSinglePressAndSources()
{
	Fixture Gun;
	constexpr WorkerMagazineTiming Timing{1, 60ms, 40ms};
	const auto First = Gun.Advance(Step(1, true, 0), Timing, true);
	const auto Held = Gun.Advance(Step(4, true), Timing, true);
	bool Passed = Expect("a press plus held trigger emits one chamber round and held alone cannot repeat a single shot",
		First.Accepted && Held.Accepted && Gun.Shots == std::vector<Shot>{
			{WorkerCartridgeSource::Chamber, 1, 1, {1.f, 2.f, 3.f}, {0.f, 0.f, 1.f}}} &&
		Gun.Chamber == 0 && Gun.Magazine == 12);
	const auto EmptyChamber = Gun.Advance(Step(5, false, 1), Timing, true);
	Passed &= Expect("an empty chamber does not fall back to the magazine",
		!EmptyChamber.Accepted && EmptyChamber.Reason == static_cast<u16>(WorkerMagazineFireError::Empty) &&
		Gun.Magazine == 12 && Gun.Shots.size() == 1);

	Fixture MagazineGun;
	const auto Tap = MagazineGun.Advance(Step(1, false, 2), Timing);
	const auto Cooling = MagazineGun.Advance(Step(2, false, 3), Timing);
	const auto Ready = MagazineGun.Advance(Step(3, false, 4), Timing);
	Passed &= Expect("a tap fires from the magazine and uses the configured single-shot interval",
		Tap.Accepted && !Cooling.Accepted && Cooling.Reason == static_cast<u16>(WorkerMagazineFireError::Cooldown) &&
		Ready.Accepted && MagazineGun.Magazine == 10 && MagazineGun.Chamber == 1 && MagazineGun.Shots.size() == 2 &&
		MagazineGun.Shots.back().Tick == 3 && MagazineGun.Shots.back().Origin[0] == 3.f);
	return Passed;
}

bool CheckAutomaticAndBurst()
{
	Fixture Automatic;
	constexpr WorkerMagazineTiming AutoTiming{-1, 50ms};
	for (u64 Tick = 1; Tick <= 9; ++Tick)
	{
		(void)Automatic.Advance(Step(Tick, true), AutoTiming);
	}
	const auto Count = Automatic.Shots.size();
	(void)Automatic.Advance(Step(20, false), AutoTiming);
	bool Passed = Expect("automatic spacing carries sub-tick remainder and release does not keep firing",
		Count == 4 && Automatic.Shots.size() == Count &&
		Automatic.Shots[0].Tick == 1 && Automatic.Shots[1].Tick == 4 &&
		Automatic.Shots[2].Tick == 6 && Automatic.Shots[3].Tick == 9);

	Fixture Burst;
	constexpr WorkerMagazineTiming BurstTiming{3, 60ms, {}, 20ms, {}, 2};
	(void)Burst.Advance(Step(1, true, 0), BurstTiming);
	for (u64 Tick = 2; Tick < 8; ++Tick)
	{
		(void)Burst.Advance(Step(Tick, true), BurstTiming);
	}
	Passed &= Expect("a burst uses its opening intervals and stops at the configured round count",
		Burst.Shots.size() == 3 && Burst.Shots[0].Tick == 1 && Burst.Shots[1].Tick == 2 && Burst.Shots[2].Tick == 3 &&
		Burst.Shots[0].Round == 1 && Burst.Shots[1].Round == 2 && Burst.Shots[2].Round == 3);
	return Passed;
}

bool CheckRejectionAndTime()
{
	Fixture Gun(50ms);
	constexpr WorkerMagazineTiming Timing{-1, 40ms, {}, {}, 100ms};
	auto Foreign = Step(1, true, 0);
	++Foreign.Pose.Binding.WeaponBirth;
	const auto WrongBinding = Gun.Advance(Foreign, Timing);
	const auto StillCooling = Gun.Advance(Step(1, true, 0), Timing);
	(void)Gun.Advance(Step(2, true), Timing);
	Gun.Blocked = true;
	const auto Blocked = Gun.Advance(Step(3, true, 1), Timing);
	Gun.Blocked = false;
	const auto RetryOnSameTick = Gun.Advance(Step(3, true, 2), Timing);
	const auto FirstShot = Gun.Advance(Step(4, true), Timing);
	const auto Recharge = Gun.Advance(Step(6, false, 3), Timing);
	const auto Ready = Gun.Advance(Step(9, false, 4), Timing);
	return Expect("invalid or duplicate passes and native refusal spend neither cartridges nor cadence",
		!WrongBinding.Accepted && WrongBinding.Reason == static_cast<u16>(WorkerMagazineFireError::InvalidStep) &&
		!StillCooling.Accepted && StillCooling.Reason == static_cast<u16>(WorkerMagazineFireError::Cooldown) &&
		!Blocked.Accepted && Blocked.Reason == static_cast<u16>(WorkerMagazineFireError::Blocked) &&
		!RetryOnSameTick.Accepted && RetryOnSameTick.Reason == static_cast<u16>(WorkerMagazineFireError::InvalidStep) &&
		FirstShot.Accepted && !Recharge.Accepted && Recharge.Reason == static_cast<u16>(WorkerMagazineFireError::Cooldown) &&
		Ready.Accepted && Gun.Shots.size() == 2 && Gun.Shots[0].Tick == 4 && Gun.Shots[1].Tick == 9 && Gun.Magazine == 10);
}
bool CheckPhaseInterfaceAndBurstRelease()
{
	class Backend final : public IWorkerFirearmExecutor
	{
	public:
		ActionDecision Advance(const WorkerFirearmStep& Request) noexcept override
		{
			return Gun.Advance(Request, {3, 20ms});
		}

		Fixture Gun;
	} Backend;
	AuthoritativeMap Map(AuthoritativeMap::TickMode::FixedStep);
	if (!Map.Initialize([] { return true; }))
	{
		return false;
	}
	WorkerFirearmExecution Execution(Map, Binding, Backend);
	const auto Run = [&](TickPhaseContext Phase) {
		const auto Request = Step(Phase.Tick, Phase.Tick == 2, Phase.Tick == 1 ? std::optional<u32>(0) : std::nullopt);
		if (Phase.Phase == TickPhase::PoseHistory)
		{
			return Execution.CapturePose(Request.Pose);
		}
		if (Phase.Phase == TickPhase::Weapons)
		{
			const auto Result = Execution.Execute(Request.Intent);
			return Result && Result->Accepted;
		}
		return true;
	};
	const auto Result = Map.TickFixedPhases(60ms, Run, [](u64) {});
	return Expect("the phase interface delivers a tap from its captured muzzle and a later hold cannot resume the released burst",
		Result == FixedStepClock::Update{3, 3, 0ns, 0ns} && Backend.Gun.Shots == std::vector<Shot>{
			{WorkerCartridgeSource::Magazine, 1, 1, {1.f, 2.f, 3.f}, {0.f, 0.f, 1.f}}} &&
		Backend.Gun.Magazine == 11);
}

bool CheckTimingConversionAndHandoff()
{
	bool Passed = Expect("native intervals round to clock durations and invalid values are refused",
		WorkerMagazineDuration(0.06f) == 60ms && WorkerMagazineDuration(0.f) == 0ms &&
		!WorkerMagazineDuration(-1.f) && !WorkerMagazineDuration(std::numeric_limits<f32>::infinity()) &&
		!WorkerMagazineDuration(std::numeric_limits<f32>::max()));
	Fixture Gun;
	constexpr WorkerMagazineTiming Timing{-1, 60ms};
	(void)Gun.Advance(Step(1, true), Timing);
	(void)Gun.Advance(Step(2, false), Timing);
	Passed &= Expect("releasing ownership can carry the remaining simulation cooldown back to the weapon",
		Gun.Firearm.RemainingCooldown() == 40ms);
	(void)Gun.Advance(Step(std::numeric_limits<u64>::max() - 1, true), Timing);
	Passed &= Expect("a wide tick gap ages the cooldown without accumulating multiple shots",
		Gun.Firearm.RemainingCooldown() == 60ms && Gun.Shots.size() == 2);
	return Passed;
}

}

bool Run()
{
	const bool Sources = CheckSinglePressAndSources();
	const bool Cadence = CheckAutomaticAndBurst();
	const bool Timing = CheckRejectionAndTime();
	const bool Phases = CheckPhaseInterfaceAndBurstRelease();
	return CheckTimingConversionAndHandoff() && Sources && Cadence && Timing && Phases;
}
}

