#include "../../../xrGame/Multiplayer/WorkerEmissionImpact.h"
#include "../../../xrGame/Multiplayer/WorkerFixedTickDriver.h"
#include "../../../xrGame/Multiplayer/WorkerLocalEvents.h"

#include <bit>
#include <cstdio>
#include <limits>

namespace
{
using namespace Multiplayer;
using namespace std::chrono_literals;

constexpr u16 NoObject = u16(-1);
constexpr WorkerFixedTickDriver::TimePoint Start{};

struct Point
{
	float x;
	float y = 0;
	float z = 0;
};

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

xr_array<u8, 40> EnvironmentalHit(u16 Target)
{
	xr_array<u8, 40> Packet{};
	const auto WriteWord = [&](std::size_t Offset, u16 Value) {
		Packet[Offset] = u8(Value);
		Packet[Offset + 1] = u8(Value >> 8);
	};
	const u32 Power = std::bit_cast<u32>(WorkerEmissionImpactPower);
	WriteWord(0, M_EVENT);
	WriteWord(6, GE_HIT);
	WriteWord(8, Target);
	WriteWord(10, NoObject);
	WriteWord(12, NoObject);
	WriteWord(16, u16(Power));
	WriteWord(18, u16(Power >> 16));
	WriteWord(20, NoObject);
	WriteWord(38, ALife::eHitTypeTelepatic);
	return Packet;
}

bool CheckImpactTick()
{
	const auto Run = [](bool CatchUp, bool Paused, bool RejectImpact) {
		WorkerFixedTickDriver Driver(Start);
		auto Scheduler = WorkerEmissionScheduler::Start(0, {1, 1}, {1, 1}, {1, 2, 1}, 7).value();
		std::vector<u64> ImpactTicks;
		std::vector<u64> Published;
		bool DuplicateImpact = false;
		const auto Advance = [&](std::chrono::milliseconds Time, bool Pause = false) {
			return Driver.Advance(Start + Time, Pause, [&](u64 Tick) {
				if (RejectImpact && Tick == 2)
				{
					return false;
				}
				Scheduler.Advance(Tick, Tick * 1000, 0, [] { return 7; });
				return true;
			}, [](u64) { return true; }, [](u64) { return true; }, [](u64, u32) { return true; },
				[](u64) { return true; }, [](u64) { return true; }, [&](u64 Tick) {
					if (TakeWorkerEmissionImpact(&Scheduler, Tick, true))
					{
						ImpactTicks.push_back(Tick);
					}
					DuplicateImpact |= TakeWorkerEmissionImpact(&Scheduler, Tick, true);
					return true;
				}, [&](u64 Tick) { Published.push_back(Tick); });
		};
		if (Paused)
		{
			if (!Advance(20ms) || !Advance(1s, true) || !Advance(2s) || !ImpactTicks.empty() || Published.size() != 1)
			{
				return false;
			}
			(void)Advance(2080ms);
			(void)Advance(2120ms);
		}
		else if (CatchUp)
		{
			(void)Advance(80ms);
			(void)Advance(140ms);
		}
		else
		{
			for (auto Time = 20ms; Time <= 140ms && Driver.IsReady(); Time += 20ms)
			{
				(void)Advance(Time);
			}
		}
		return !DuplicateImpact && (RejectImpact ? ImpactTicks.empty() && Published == std::vector<u64>{1} :
			ImpactTicks == std::vector<u64>{2, 7} && Published == std::vector<u64>{1, 2, 3, 4, 5, 6, 7});
	};
	bool Passed = Expect("each emission pulses once on the first impact tick", Run(false, false, false));
	Passed &= Expect("catch-up preserves exact impact ticks and phase order", Run(true, false, false));
	Passed &= Expect("pauses contribute no impact time or queued damage", Run(false, true, false));
	Passed &= Expect("a rejected impact boundary queues and publishes no damage", Run(false, false, true));

	auto Scheduler = WorkerEmissionScheduler::Start(0, {1, 1}, {1, 1}, {1, 2, 1}, 7).value();
	Scheduler.Advance(1, 1000, 0, [] { return 7; });
	Scheduler.Advance(2, 1000, 7, [] { return 0; });
	Passed &= Expect("a stale resolve tick cannot consume the current impact", !TakeWorkerEmissionImpact(&Scheduler, 1, true));
	Passed &= Expect("an unavailable shelter catalog suppresses the pulse without allowing replay",
		!TakeWorkerEmissionImpact(&Scheduler, 2, false) && !TakeWorkerEmissionImpact(&Scheduler, 2, true));
	Passed &= Expect("a map without a scheduler produces no impact", !TakeWorkerEmissionImpact(nullptr, 2, true));

	auto Missed = WorkerEmissionScheduler::Start(0, {1, 1}, {1, 1}, {1, 2, 1}, 7).value();
	Missed.Advance(1, 1000, 0, [] { return 7; });
	Missed.Advance(2, 1000, 7, [] { return 0; });
	Missed.Advance(3, 1000, 7, [] { return 0; });
	Passed &= Expect("later impact ticks do not replay an unclaimed pulse", !TakeWorkerEmissionImpact(&Missed, 3, true));
	return Passed;
}

bool CheckExposure()
{
	WorkerLocalEvents Events;
	WorkerCombatScores Scores;
	const WorkerCombatant Exposed{1, Events.Register(1)};
	const WorkerCombatant Sheltered{2, Events.Register(2)};
	const WorkerCombatant Dead{3, Events.Register(3)};
	const WorkerCombatant Invalid{4, Events.Register(4)};
	const WorkerCombatant PriorAttacker{5, Events.Register(5)};
	const WorkerCombatant AlsoExposed{6, Events.Register(6)};
	Scores.Register(Exposed, true);
	Scores.Register(PriorAttacker, true);
	Scores.NoteDamage(Exposed, PriorAttacker);
	const xr_array Residents{Exposed, Sheltered, Dead, Invalid, AlsoExposed};
	Point ShelteredPosition{1};
	const auto Sample = [&](WorkerCombatant Life) -> std::optional<Point> {
		if (Life == Dead)
		{
			return std::nullopt;
		}
		if (Life == Sheltered)
		{
			return ShelteredPosition;
		}
		return Point{Life == Invalid ? std::numeric_limits<float>::quiet_NaN() : 1.f};
	};
	std::vector<float> ShelterSamples;
	const auto InShelter = [&](const Point& Position) {
		ShelterSamples.push_back(Position.x);
		return Position.x < 0;
	};
	WorkerFixedTickDriver Driver(Start);
	auto Scheduler = WorkerEmissionScheduler::Start(0, {1, 1}, {1, 1}, {1, 2, 1}, 7).value();
	std::vector<WorkerLocalEvent> Damage;
	std::vector<u32> PublishedDeaths;
	const auto Update = Driver.Advance(Start + 60ms, false, [&](u64 Tick) {
		Scheduler.Advance(Tick, Tick * 1000, 0, [] { return 7; });
		return true;
	}, [](u64) { return true; }, [](u64) { return true; }, [](u64, u32) { return true; }, [&](u64 Tick) {
		ShelteredPosition = {Tick == 2 ? -1.f : 1.f};
		return true;
	}, [](u64) { return true; }, [&](u64 Tick) {
		if (TakeWorkerEmissionImpact(&Scheduler, Tick, true) &&
			!QueueWorkerEmissionDamage(Residents, Sample, InShelter, [&](WorkerCombatant Life) {
				return Events.Push(EnvironmentalHit(Life.Id), Life.Birth).has_value();
			}))
		{
			return false;
		}
		const auto Batch = Events.TakeBatch(WorkerLocalEventLane::Combat);
		if (!Batch)
		{
			return false;
		}
		for (const auto& Hit : *Batch)
		{
			Damage.push_back(Hit);
			if (Hit.Command.Target == Exposed.Id && Events.IsCurrent(Exposed.Id, Hit.RegistryWatermark))
			{
				Scores.RecordDeath(Exposed, Scores.DeathSource(Exposed, Hit.Command.Item, {}));
			}
		}
		return true;
	}, [&](u64) { PublishedDeaths.push_back(Scores.Score(Exposed)->Deaths); });
	const auto World = Events.TakeBatch(WorkerLocalEventLane::World);
	bool Passed = Expect("only live residents with finite solved positions are tested for shelter",
		Update && ShelterSamples == std::vector<float>{1.f, -1.f, 1.f});
	Passed &= Expect("each exposed resident gets one source-less hit in the combat batch",
		World && World->empty() && Damage.size() == 2 &&
		Damage[0].Command.Action == WorkerLocalAction::Hit && Damage[0].Command.Item == NoObject && Damage[0].Command.Target == Exposed.Id &&
		Damage[1].Command.Action == WorkerLocalAction::Hit && Damage[1].Command.Item == NoObject && Damage[1].Command.Target == AlsoExposed.Id);
	Passed &= Expect("a lethal environmental hit awards no kill or suicide after prior player damage",
		Scores.Score(Exposed) == WorkerCombatScore{0, 1, 0} && Scores.Score(PriorAttacker) == WorkerCombatScore{});
	Passed &= Expect("the commit publishes the damage only after the impact has resolved", PublishedDeaths == std::vector<u32>{0, 1, 1});
	return Passed;
}

bool CheckQueueIdentityAndBudget()
{
	WorkerLocalEvents Events(1);
	const auto Retired = Events.Register(6);
	Events.Retire(6);
	const auto Current = Events.Register(6);
	const auto BeforeQueue = Events.Push(EnvironmentalHit(6), Retired);
	const auto MissingBirth = Events.Push(EnvironmentalHit(7), 0);
	const auto Valid = Events.Push(EnvironmentalHit(6), Current);
	Events.Retire(6);
	Events.Register(6);
	const auto Batch = Events.TakeBatch(WorkerLocalEventLane::Combat);
	bool Passed = Expect("a retired candidate spends no capacity and a queued hit cannot affect a later birth",
		BeforeQueue && MissingBirth && Valid && Batch && Batch->size() == 1 && !Events.IsCurrent(6, Batch->front().RegistryWatermark));

	WorkerLocalEvents Limited(1);
	const xr_array Residents{WorkerCombatant{1, Limited.Register(1)}, WorkerCombatant{2, Limited.Register(2)}};
	const bool Queued = QueueWorkerEmissionDamage(Residents, [](WorkerCombatant) {
		return std::optional(Point{0});
	}, [](const auto&) { return false; }, [&](WorkerCombatant Life) {
		return Limited.Push(EnvironmentalHit(Life.Id), Life.Birth).has_value();
	});
	Passed &= Expect("a pulse that exceeds the shared budget fails before any combat batch can apply",
		!Queued && Limited.TakeBatch(WorkerLocalEventLane::Combat) == std::unexpected(WorkerLocalError::Overflow));
	return Passed;
}
}

int main()
{
	bool Passed = CheckImpactTick();
	Passed &= CheckExposure();
	Passed &= CheckQueueIdentityAndBudget();
	return Passed ? 0 : 1;
}
