#include "../../../xrGame/Multiplayer/WorkerCombatScores.h"
#include "../../../xrGame/Multiplayer/WorkerLocalEvents.h"
#include "../../../xrEngine/AI/HitType.h"

#include <bit>
#include <cstdio>
#include <limits>

namespace WorkerCombatTests
{
namespace
{
using namespace Multiplayer;

bool Expect(const char* Description, bool Condition)
{
	if (!Condition)
	{
		std::fprintf(stderr, "%s\n", Description);
	}
	return Condition;
}

std::vector<u8> HitPacket(u16 Message, u16 Type, float Power = .25f)
{
	std::vector<u8> Packet(40, 0);
	Packet[0] = u8(M_EVENT);
	Packet[6] = u8(Message);
	Packet[8] = 3;
	Packet[10] = 5;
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

bool CheckPackets()
{
	auto Hit = HitPacket(GE_HIT, ALife::eHitTypeStrike);
	const auto Command = DecodeWorkerLocalEvent(Hit);
	auto Fire = HitPacket(GE_HIT_STATISTIC, ALife::eHitTypeFireWound);
	std::vector<u8> Death{u8(M_EVENT), 0, 0, 0, 0, 0, u8(GE_DIE), 0, 3, 0, 5, 0, 0, 0, 0, 0};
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
	const auto Batch = Queue.TakeBatch();
	Passed &= Expect("the tick owns the accepted hit bytes", Submitted && Batch && Batch->size() == 1 &&
		Batch->front().PacketBytes == HitPacket(GE_HIT, ALife::eHitTypeStrike));
	WorkerLocalEvents TargetQueue;
	TargetQueue.Register(3);
	TargetQueue.Push(HitPacket(GE_HIT, ALife::eHitTypeStrike));
	TargetQueue.Retire(3);
	TargetQueue.Register(3);
	const auto Pending = TargetQueue.TakeBatch();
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
}

bool Run()
{
	bool Passed = CheckPackets();
	Passed &= CheckScoring();
	Passed &= CheckAttribution();
	if (Passed)
	{
		std::puts("Worker combat checks passed");
	}
	return Passed;
}
}
