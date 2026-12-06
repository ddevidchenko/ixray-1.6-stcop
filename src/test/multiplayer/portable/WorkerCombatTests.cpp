#include "../../../xrGame/Multiplayer/WorkerCombatScores.h"
#include "../../../xrGame/Multiplayer/WorkerFixedTickDriver.h"
#include "../../../xrGame/Multiplayer/WorkerLocalEvents.h"
#include "../../../xrGame/Multiplayer/WorkerMonsterTicks.h"
#include "../../../xrEngine/AI/HitType.h"

#include <bit>
#include <cstdio>
#include <limits>

namespace WorkerCombatTests
{
namespace
{
using namespace Multiplayer;
using namespace std::chrono_literals;

constexpr WorkerFixedTickDriver::TimePoint Start{};
constexpr u16 VictimId = 3;
constexpr u16 AttackerId = 5;

bool Expect(const char* Description, bool Condition)
{
	if (!Condition)
	{
		std::fprintf(stderr, "%s\n", Description);
	}
	return Condition;
}

std::vector<u8> HitPacket(u16 Message, u16 Type, float Power = .25f, u16 Target = VictimId, u16 Source = AttackerId)
{
	std::vector<u8> Packet(40, 0);
	Packet[0] = u8(M_EVENT);
	Packet[6] = u8(Message);
	Packet[8] = u8(Target);
	Packet[9] = u8(Target >> 8);
	Packet[10] = u8(Source);
	Packet[11] = u8(Source >> 8);
	Packet[12] = 7;
	const auto Bits = std::bit_cast<u32>(Power);
	for (u32 Byte = 0; Byte < sizeof(float); ++Byte)
	{
		Packet[16 + Byte] = u8(Bits >> (8 * Byte));
	}
	Packet[38] = u8(Type);
	if (Type == ALife::eHitTypeFireWound)
	{
		Packet.resize(Packet.size() + 4);
	}
	if (Message == GE_HIT_STATISTIC)
	{
		Packet.resize(Packet.size() + 8);
	}
	return Packet;
}

std::vector<u8> DeathPacket(u16 Target = VictimId, u16 Source = AttackerId)
{
	return {u8(M_EVENT), 0, 0, 0, 0, 0, u8(GE_DIE), 0, u8(Target), u8(Target >> 8),
		u8(Source), u8(Source >> 8), 0, 0, 0, 0};
}

constexpr u8 WorldEvent[]{u8(M_EVENT), 0, 0, 0, 0, 0, u8(GE_WPN_STATE_CHANGE), 0, 7, 0, 1};

bool CheckPackets()
{
	auto Hit = HitPacket(GE_HIT, ALife::eHitTypeStrike);
	const auto Command = DecodeWorkerLocalEvent(Hit);
	auto Fire = HitPacket(GE_HIT_STATISTIC, ALife::eHitTypeFireWound);
	auto Death = DeathPacket();
	const auto Died = DecodeWorkerLocalEvent(Death);
	bool Passed = Expect("decode a worker hit and a native death without using a peer ID",
		Command && Command->Action == WorkerLocalAction::Hit && Command->Target == 3 && Command->Item == 5 &&
		Died && Died->Action == WorkerLocalAction::Death && Died->Target == 3 && Died->Item == 5);
	Passed &= Expect("accept both hit payload shapes while ignoring the client statistic suffix",
		DecodeWorkerLocalEvent(Fire).has_value());
	Fire.pop_back();
	Death.pop_back();
	Passed &= Expect("reject truncated combat payloads, unsupported types and non-finite damage",
		DecodeWorkerLocalEvent(Fire) == std::unexpected(WorkerLocalError::Malformed) &&
		DecodeWorkerLocalEvent(Death) == std::unexpected(WorkerLocalError::Malformed) &&
		DecodeWorkerLocalEvent(HitPacket(GE_HIT, ALife::eHitTypeMax)) == std::unexpected(WorkerLocalError::Malformed) &&
		DecodeWorkerLocalEvent(HitPacket(GE_HIT, ALife::eHitTypeStrike, -1)) == std::unexpected(WorkerLocalError::Malformed) &&
		DecodeWorkerLocalEvent(HitPacket(GE_HIT, ALife::eHitTypeStrike, std::numeric_limits<float>::quiet_NaN())) ==
			std::unexpected(WorkerLocalError::Malformed));

	WorkerLocalEvents Queue;
	const auto Submitted = Queue.Push(Hit);
	Hit.clear();
	const auto Batch = Queue.TakeBatch(WorkerLocalEventLane::Combat);
	Passed &= Expect("the tick owns the accepted hit bytes", Submitted && Batch && Batch->size() == 1 &&
		Batch->front().PacketBytes == HitPacket(GE_HIT, ALife::eHitTypeStrike));
	WorkerLocalEvents TargetQueue;
	TargetQueue.Register(3);
	TargetQueue.Push(HitPacket(GE_HIT, ALife::eHitTypeStrike));
	TargetQueue.Retire(3);
	TargetQueue.Register(3);
	const auto Pending = TargetQueue.TakeBatch(WorkerLocalEventLane::Combat);
	Passed &= Expect("a queued hit cannot be applied to a replacement target",
		Pending && Pending->size() == 1 && !TargetQueue.IsCurrent(3, Pending->front().RegistryWatermark));
	return Passed;
}

bool CheckScoring()
{
	WorkerCombatScores Scores;
	const WorkerCombatant Victor{4, 1};
	const WorkerCombatant Victim{6, 2};
	const WorkerCombatant Corpse{8, 3};
	Scores.Register(Victor, true);
	Scores.Register(Victim, true);
	Scores.Register(Corpse, false);
	bool Passed = Expect("the first death credits a kill and a death once",
		Scores.RecordDeath(Victim, Victor) && !Scores.RecordDeath(Victim, Victor) &&
		Scores.Score(Victor) == WorkerCombatScore{1, 0, 0} && Scores.Score(Victim) == WorkerCombatScore{0, 1, 0});
	Passed &= Expect("refuse a death for an already dead entity imported from the registry",
		!Scores.RecordDeath(Corpse, Victor) && Scores.Score(Corpse) == WorkerCombatScore{});
	Passed &= Expect("a self death counts as a death and a suicide, with no kill credit",
		Scores.RecordDeath(Victor, Victor) && Scores.Score(Victor) == WorkerCombatScore{1, 1, 1} &&
		Scores.Score(Victor)->Frags() == 0);

	Scores.Retire(Victim.Id);
	const WorkerCombatant Replacement{Victim.Id, 4};
	Scores.Register(Replacement, true);
	Passed &= Expect("an old-life death cannot affect the replacement, and an unattributed death only counts on the victim",
		!Scores.Score(Victim) && !Scores.RecordDeath(Victim, Victor) &&
		Scores.RecordDeath(Replacement, {}) && Scores.Score(Replacement) == WorkerCombatScore{0, 1, 0});
	const WorkerCombatant Next{9, 5};
	Scores.Register(Next, true);
	Passed &= Expect("an already launched shot can give posthumous credit to a current attacker",
		Scores.RecordDeath(Next, Victor) && Scores.Score(Victor) == WorkerCombatScore{2, 1, 1} &&
		Scores.Score(Victor)->Frags() == 1);
	return Passed;
}

bool CheckAttribution()
{
	WorkerCombatScores Scores;
	const WorkerCombatant Attacker{7, 1};
	const WorkerCombatant Victim{8, 2};
	Scores.Register(Attacker, true);
	Scores.Register(Victim, true);
	Scores.NoteDamage(Victim, Attacker);
	Scores.Retire(Attacker.Id);
	const WorkerCombatant Replacement{Attacker.Id, 3};
	Scores.Register(Replacement, true);
	const auto Source = Scores.DeathSource(Victim, Attacker.Id, Replacement);
	bool Passed = Expect("a delayed death keeps the damaging attacker's registry lifetime even after ID reuse",
		Source == Attacker && Scores.RecordDeath(Victim, Source) && Scores.Score(Replacement) == WorkerCombatScore{});
	Passed &= Expect("a death naming another attacker uses that attacker's current identity",
		Scores.DeathSource(Victim, 6, WorkerCombatant{6, 4}) == WorkerCombatant{6, 4});
	return Passed;
}
bool CheckSharedBudget()
{
	const auto Hit = HitPacket(GE_HIT, ALife::eHitTypeStrike);
	WorkerLocalEvents Retained(3, Hit.size());
	const bool Queued = Retained.Push(WorldEvent) && Retained.Push(Hit);
	const auto World = Retained.TakeBatch(WorkerLocalEventLane::World);
	bool Passed = Expect("taking world events leaves the pending hit charged to the shared byte budget",
		Queued && World && World->size() == 1 && World->front().Command.Action == WorkerLocalAction::WeaponState &&
		Retained.Push(Hit) == std::unexpected(WorkerLocalError::Overflow) &&
		Retained.TakeBatch(WorkerLocalEventLane::Combat) == std::unexpected(WorkerLocalError::Overflow));

	WorkerLocalEvents Released(3, Hit.size());
	const bool InitiallyQueued = Released.Push(Hit) && Released.Push(WorldEvent);
	const auto Combat = Released.TakeBatch(WorkerLocalEventLane::Combat);
	const auto Remaining = Released.TakeBatch(WorkerLocalEventLane::World);
	Passed &= Expect("taking combat releases only combat bytes and leaves world events available",
		InitiallyQueued && Combat && Combat->size() == 1 && Combat->front().PacketBytes == Hit &&
		Remaining && Remaining->size() == 1 && Remaining->front().Command.Action == WorkerLocalAction::WeaponState &&
		Released.Push(Hit));
	return Passed;
}

struct Capture
{
	u64 Tick;
	float VictimHealth;
	float AttackerHealth;
	WorkerCombatScore Victim;
	WorkerCombatScore Attacker;

	bool operator==(const Capture&) const = default;
};

class CombatFixture
{
public:
	explicit CombatFixture(std::size_t MaxEvents = 256) : Queue(MaxEvents)
	{
		Victim = {VictimId, Queue.Register(VictimId)};
		Attacker = {AttackerId, Queue.Register(AttackerId)};
		Scores.Register(Victim, true);
		Scores.Register(Attacker, true);
	}

	std::expected<void, WorkerLocalError> DrainWorld()
	{
		return DrainWorkerLocalBatch(WorkerLocalEventLane::World, [this](auto Access) { return Access(Queue); },
			[this](xr_span<const WorkerLocalEvent> Batch) {
				for (const auto& Event : Batch)
				{
					WorldEvents.push_back(Event.Command.Action);
				}
			});
	}

	template <class Weapons>
	std::optional<FixedStepClock::Update> Advance(WorkerFixedTickDriver::TimePoint Now, bool Paused, Weapons Emit)
	{
		const auto NoOp = [](u64) { return true; };
		return Advance(Now, Paused, NoOp, NoOp, Emit);
	}

	template <class Prepare, class Poses, class Weapons>
	std::optional<FixedStepClock::Update> Advance(WorkerFixedTickDriver::TimePoint Now, bool Paused, Prepare PrepareMovement,
		Poses CapturePoses, Weapons Emit)
	{
		const auto NoOp = [](u64) { return true; };
		return Driver.Advance(Now, Paused, NoOp, NoOp, PrepareMovement, [this](u64 Tick, u32 Substep) {
			return Tick != FailPhysicsAt || Substep != 2;
		}, CapturePoses, Emit, [this](u64 Tick) {
			ResolveTicks.push_back(Tick);
			ResolvedInPhase &= Driver.Authority().ActiveTickPhase() == TickPhaseContext{TickPhase::ResolveAndCommit, Tick} &&
				Driver.CompletedTick() == Tick - 1;
			const auto Result = DrainWorkerLocalBatch(WorkerLocalEventLane::Combat, [this](auto Access) { return Access(Queue); },
				[this](xr_span<const WorkerLocalEvent> Batch) {
					for (const auto& Event : Batch)
					{
						ApplyCombat(Event);
					}
				});
			if (!Result)
			{
				Error = Result.error();
			}
			return Result.has_value();
		}, [this](u64 Tick) {
			Published.push_back({Tick, VictimHealth, AttackerHealth, *Scores.Score(Victim), *Scores.Score(Attacker)});
		});
	}

	void ReplaceVictim()
	{
		Queue.Retire(Victim.Id);
		Scores.Retire(Victim.Id);
		Victim.Birth = Queue.Register(Victim.Id);
		Scores.Register(Victim, true);
		VictimHealth = 1.f;
	}

	WorkerFixedTickDriver Driver{Start};
	WorkerLocalEvents Queue;
	WorkerCombatScores Scores;
	WorkerCombatant Victim{};
	WorkerCombatant Attacker{};
	float VictimHealth = 1.f;
	float AttackerHealth = 1.f;
	std::vector<WorkerLocalAction> WorldEvents;
	std::vector<WorkerLocalAction> CombatEvents;
	std::vector<u64> ResolveTicks;
	std::vector<Capture> Published;
	std::optional<WorkerLocalError> Error;
	u64 FailPhysicsAt = 0;
	u32 FinalizedDeaths = 0;
	bool ResolvedInPhase = true;
	bool FollowUpOnDeath = false;

private:
	void ApplyCombat(const WorkerLocalEvent& Event)
	{
		CombatEvents.push_back(Event.Command.Action);
		const bool TargetsVictim = Event.Command.Target == Victim.Id;
		const auto Target = TargetsVictim ? Victim : Attacker;
		if (Queue.Birth(Target.Id, Event.RegistryWatermark) != Target.Birth)
		{
			return;
		}
		float& Health = TargetsVictim ? VictimHealth : AttackerHealth;
		const auto Source = Event.Command.Item == Victim.Id ? Victim : Attacker;

		if (Event.Command.Action == WorkerLocalAction::Hit)
		{
			if (Health <= 0.f)
			{
				return;
			}
			Health -= WorkerLocalEventEncoding::ReadFloat(Event.PacketBytes, 16);
			Scores.NoteDamage(Target, Source);
		}
		if ((Health <= 0.f || Event.Command.Action == WorkerLocalAction::Death) && Scores.RecordDeath(Target, Source))
		{
			Health = 0.f;
			++FinalizedDeaths;
			if (FollowUpOnDeath)
			{
				(void)Queue.Push(DeathPacket(Target.Id, Source.Id));
				(void)Queue.Push(HitPacket(GE_HIT, ALife::eHitTypeStrike, .25f, Source.Id, Target.Id));
			}
		}
	}
};

bool CheckCombatPhase()
{
	CombatFixture Host;
	Host.FollowUpOnDeath = true;
	const auto Emit = [&](u64 Tick) {
		return Tick != 1 || (Host.Queue.Push(HitPacket(GE_HIT, ALife::eHitTypeStrike, .75f)) &&
			Host.Queue.Push(WorldEvent) && Host.Queue.Push(DeathPacket()));
	};
	bool Passed = Expect("the frame can drain world events without consuming staged combat",
		Host.Queue.Push(HitPacket(GE_HIT, ALife::eHitTypeStrike)) && Host.Queue.Push(WorldEvent) &&
		Host.DrainWorld() && Host.WorldEvents == std::vector{WorkerLocalAction::WeaponState} &&
		Host.Advance(Start + 19ms, false, Emit).has_value() && Host.ResolveTicks.empty() && Host.VictimHealth == 1.f);
	Passed &= Expect("preexisting damage and same-tick weapon outcomes resolve in order before publication",
		Host.Advance(Start + 20ms, false, Emit).has_value() && Host.ResolvedInPhase &&
		Host.CombatEvents == std::vector{WorkerLocalAction::Hit, WorkerLocalAction::Hit, WorkerLocalAction::Death} &&
		Host.Published == std::vector<Capture>{{1, 0.f, 1.f, {0, 1, 0}, {1, 0, 0}}} && Host.FinalizedDeaths == 1);
	Passed &= Expect("damage and duplicate death emitted by callbacks wait for the next resolve phase",
		Host.Advance(Start + 40ms, false, Emit).has_value() &&
		Host.CombatEvents == std::vector{WorkerLocalAction::Hit, WorkerLocalAction::Hit, WorkerLocalAction::Death,
			WorkerLocalAction::Death, WorkerLocalAction::Hit} &&
		Host.Published == std::vector<Capture>{{1, 0.f, 1.f, {0, 1, 0}, {1, 0, 0}}, {2, 0.f, .75f, {0, 1, 0}, {1, 0, 0}}} &&
		Host.FinalizedDeaths == 1);
	Passed &= Expect("combat does not consume world events emitted after the frame drain",
		Host.WorldEvents.size() == 1 && Host.DrainWorld() &&
		Host.WorldEvents == std::vector(2, WorkerLocalAction::WeaponState));
	return Passed;
}

bool CheckCatchUpAndRetirement()
{
	const auto RunTicks = [](CombatFixture& Host, bool Combined) {
		const auto Emit = [&](u64 Tick) {
			if (Tick != 2)
			{
				return true;
			}
			const bool BothAlive = Host.VictimHealth > 0.f && Host.AttackerHealth > 0.f;
			return BothAlive && Host.Queue.Push(HitPacket(GE_HIT, ALife::eHitTypeStrike, 1.f)) &&
				Host.Queue.Push(HitPacket(GE_HIT, ALife::eHitTypeStrike, 1.f, AttackerId, VictimId));
		};
		const bool Staged = Host.Queue.Push(DeathPacket()).has_value();
		Host.ReplaceVictim();
		if (Combined)
		{
			return Staged && Host.Advance(Start + 60ms, false, Emit).has_value();
		}
		return Staged && Host.Advance(Start + 20ms, false, Emit).has_value() &&
			Host.Advance(Start + 40ms, false, Emit).has_value() && Host.Advance(Start + 60ms, false, Emit).has_value();
	};
	CombatFixture Combined, Partitioned;
	return Expect("catch-up resolves each tick before the next, ignores a retired life and preserves both shots",
		RunTicks(Combined, true) && RunTicks(Partitioned, false) && Combined.ResolvedInPhase && Partitioned.ResolvedInPhase &&
		Combined.ResolveTicks == std::vector<u64>{1, 2, 3} &&
		Combined.Published == std::vector<Capture>{{1, 1.f, 1.f, {}, {}}, {2, 0.f, 0.f, {1, 1, 0}, {1, 1, 0}},
			{3, 0.f, 0.f, {1, 1, 0}, {1, 1, 0}}} && Combined.Published == Partitioned.Published);
}

bool CheckMonsterMelee()
{
	// The attacker is a monster whose attack animation signals a hit on every tick.
	const auto RunTicks = [](CombatFixture& Host, const std::vector<std::chrono::milliseconds>& Frames) {
		WorkerMonsterTicks Monsters;
		std::vector<WorkerCombatant> Roster;
		bool Correct = true;
		const auto Prepare = [&](u64) {
			return Monsters.Prepare(Host.Driver.Authority(), Roster, [&](auto& Lives) { Lives.push_back(Host.Attacker); },
				[](WorkerCombatant) {});
		};
		const auto Poses = [&](u64 Tick) {
			// Survivor and stalker poses are solved between the two monster stages.
			return Monsters.Publish(Host.Driver.Authority(), Tick, Roster, [](WorkerCombatant) {}) &&
				Monsters.FireEvents(Host.Driver.Authority(), Tick, Roster, [&](WorkerCombatant Life) {
					Correct &= Host.Queue.Push(HitPacket(GE_HIT, ALife::eHitTypeWound, .25f, VictimId, Life.Id)).has_value();
				});
		};
		const auto NoWeapons = [](u64) { return true; };
		for (const auto Frame : Frames)
		{
			Correct &= Host.Advance(Start + Frame, false, Prepare, Poses, NoWeapons).has_value();
		}
		return Correct;
	};

	CombatFixture Partitioned, Combined;
	const bool Ran = RunTicks(Partitioned, {20ms, 40ms, 60ms, 80ms}) && RunTicks(Combined, {80ms});
	const std::vector<Capture> Expected{{1, .75f, 1.f, {}, {}}, {2, .5f, 1.f, {}, {}}, {3, .25f, 1.f, {}, {}},
		{4, 0.f, 1.f, {0, 1, 0}, {1, 0, 0}}};
	return Expect("a melee hit from a monster's animation event resolves before the same tick publishes and credits the kill",
		Ran && Partitioned.ResolvedInPhase && Combined.ResolvedInPhase && Partitioned.Published == Expected &&
		Combined.Published == Expected && Partitioned.FinalizedDeaths == 1 && Combined.FinalizedDeaths == 1);
}

bool CheckAborts()
{
	const auto NoWeapons = [](u64) { return true; };
	CombatFixture Paused;
	Paused.FailPhysicsAt = 1;
	bool Passed = Expect("pausing and a failed physics tick leave damage unapplied and cannot publish",
		Paused.Queue.Push(DeathPacket()) && Paused.Advance(Start + 1s, true, NoWeapons).has_value() &&
		Paused.Advance(Start + 2s, false, NoWeapons).has_value() && !Paused.Advance(Start + 2020ms, false, NoWeapons) &&
		Paused.ResolveTicks.empty() && Paused.Published.empty() && Paused.VictimHealth == 1.f && !Paused.Driver.IsReady());

	CombatFixture BeforeResolve(1);
	const auto Flood = [&](u64) {
		return BeforeResolve.Queue.Push(DeathPacket()).has_value() &&
			BeforeResolve.Queue.Push(WorldEvent) == std::unexpected(WorkerLocalError::Overflow);
	};
	Passed &= Expect("queue overflow from Weapons aborts the tick before applying the batch",
		!BeforeResolve.Advance(Start + 20ms, false, Flood) && BeforeResolve.Error == WorkerLocalError::Overflow &&
		BeforeResolve.CombatEvents.empty() && BeforeResolve.Published.empty() && !BeforeResolve.Driver.IsReady());

	CombatFixture DuringResolve(1);
	DuringResolve.FollowUpOnDeath = true;
	Passed &= Expect("overflow generated by a callback stops publication and cannot replay a partially applied batch",
		DuringResolve.Queue.Push(DeathPacket()) && !DuringResolve.Advance(Start + 20ms, false, NoWeapons) &&
		DuringResolve.Error == WorkerLocalError::Overflow && DuringResolve.FinalizedDeaths == 1 &&
		DuringResolve.Published.empty() && !DuringResolve.Advance(Start + 40ms, false, NoWeapons) &&
		DuringResolve.Driver.CompletedTick() == 0 && DuringResolve.FinalizedDeaths == 1);
	return Passed;
}
}

bool Run()
{
	bool Passed = CheckPackets();
	Passed &= CheckScoring();
	Passed &= CheckAttribution();
	Passed &= CheckSharedBudget();
	Passed &= CheckCombatPhase();
	Passed &= CheckCatchUpAndRetirement();
	Passed &= CheckMonsterMelee();
	Passed &= CheckAborts();
	if (Passed)
	{
		std::puts("Worker combat checks passed");
	}
	return Passed;
}
}
