#include "SerialSequence.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace WorkerCombatTests
{
bool Run();
}

namespace WorkerLocalEventTests
{
bool Run();
}

namespace SurvivorSatietyTests
{
bool Run();
}

namespace CoopReserveAmmoTests
{
bool Run();
}

namespace WorkerSurvivorSnapshotTests
{
bool Run();
}

namespace WorkerObjectPlanTests
{
bool Run();
}

namespace LiveObjectLifecycleTests
{
bool Run();
}

namespace AuthoritativeMapTests
{
bool Run();
}

namespace CoopWorkerIpcTests
{
bool Run();
}

namespace CoopLanAdmissionTests
{
bool Run();
}

namespace CoopTransferJournalTests
{
bool Run();
}

namespace CoopMapTransferTests
{
bool RunWorker();
bool RunTransfer();
}

namespace MapSyncWaitTests
{
bool Run();
}

namespace LegacyMultipacketTests
{
bool Run();
}

namespace CoopRenderedSessionTests { bool Run(); }

namespace CoopActorControlsTests
{
bool Run();
}

namespace ClientMapLifecycleTests
{
bool Run();
}

namespace LegacyStartupTests
{
bool Run();
}

namespace LegacyClockSyncTests
{
bool Run();
}

namespace WeaponSpreadTests
{
bool Run();
}

namespace ScriptedTransportTests
{
bool Run();
}

namespace WireEnvelopeTests
{
bool Run();
}

namespace WirePayloadTests
{
bool Run();
}

namespace PlayerInputTests
{
bool Run();
}

namespace ClientHelloTests
{
bool Run();
}

namespace ServerWelcomeTests
{
bool Run();
}

namespace AdmissionRejectTests
{
bool Run();
}

namespace PendingAdmissionTests
{
bool Run();
}

namespace AdmissionCompletionTests
{
bool Run();
}

namespace PendingAdmissionLimitTests
{
bool Run();
}

namespace PeerJoinTests
{
bool Run();
}

namespace ClientJoinTests
{
bool Run();
}

namespace BaselineTransferTests
{
bool Run();
}

namespace BaselineStagingTests
{
bool Run();
}

namespace BaselineRecordsTests
{
bool Run();
}

namespace BaselineStagingBudgetTests
{
bool Run();
}

namespace BaselineRebaseTests
{
bool Run();
}

namespace PeerRebaseTests
{
bool Run();
}

namespace CatchUpEventQueueTests
{
bool Run();
}

namespace ClientCatchUpTests
{
bool Run();
}

namespace DedicatedArenaNavigationTests
{
bool Run();
}

namespace ArenaNavigationPackageTests
{
bool Run();
}

namespace ArenaMovementTests { bool Run(); }
namespace ArenaStalkerPoseTests { bool Run(); }
namespace LocalBotMatchTests { bool Run(); }
namespace ArenaLadderBakeTests { bool Run(); }
namespace ArenaCFormTests { bool Run(); }
namespace ArchiveSelectionTests { bool Run(); }
namespace ArenaCoverBakeTests { bool Run(); }
namespace ArenaWalkGridTests { bool Run(); }
namespace ArenaWalkGridGeneratorTests { bool Run(); }
namespace ArenaAnnotationTests { bool Run(); }
namespace ArenaNativeGridWriterTests { bool Run(); }
namespace ArenaLadderTests
{
bool Run();
}

namespace WorkerProjectileLifecycleTests
{
bool Run();
}
namespace WorkerGrenadeFuseTests
{
bool Run();
}

namespace WorkerTargetHistoryTests
{
bool Run();
}

namespace AnimationTrackClockTests
{
bool Run();
}

namespace WorkerSoundPlaybackTests
{
bool Run();
}

namespace WorkerFootstepsTests
{
bool Run();
}

namespace WorkerStalkerSightTests
{
bool Run();
}

namespace WorkerMonsterTicksTests
{
bool Run();
}


namespace TelekineticImpactTests
{
bool Run();
}

namespace TelekineticFireCycleTests
{
bool Run();
}

namespace PoltergeistDetectionTests
{
bool Run();
}

namespace PoltergeistFlamesTests
{
bool Run();
}

namespace GraviWaveTravelTests
{
bool Run();
}

namespace AntiAimTests
{
bool Run();
}

namespace PseudogiantStompTests
{
bool Run();
}

namespace MonsterHitRecoilTests
{
bool Run();
}

namespace PsyDogPhantomsTests
{
bool Run();
}

namespace InfluenceDamageTests
{
bool Run();
}

namespace ControllerTubeTests
{
bool Run();
}

namespace ControllerAuraTests
{
bool Run();
}

namespace SurvivorRestraintTests
{
bool Run();
}

namespace BloodsuckerVampireTests
{
bool Run();
}

namespace BloodsuckerCloakTests
{
bool Run();
}
namespace PoltergeistFlightTests
{
bool Run();
}
namespace CoopViewCueTests
{
bool Run();
}
namespace CoopViewCueDeliveryTests
{
bool Run();
}

namespace WorkerCreatureSteeringTests
{
bool Run();
}

namespace WorkerStalkerFirearmTests
{
bool Run();
}

namespace StalkerFiringCycleTests
{
bool Run();
}

namespace StalkerPrerequisitesTests
{
bool RunNavigation();
bool RunAuthority();
bool RunW1Option();
}

namespace CombatantRegistryTests
{
bool Run();
}

namespace ParticipantConnectionTests
{
bool Run();
}

namespace CatchUpDespawnTests
{
bool Run();
}

namespace CombatantReplicasTests
{
bool Run();
}

namespace ReplicaSnapshotTests
{
bool Run();
}

namespace SnapshotBatchTests
{
bool Run();
}

namespace CombatantSnapshotTests
{
bool Run();
bool RunBaseline();
}

namespace ReplicaSnapshotDispatchTests
{
bool Run();
bool RunQueue();
}

namespace CombatantBaselineImportTests
{
bool Run();
}

namespace CombatantBarrierTests
{
bool Run();
}

namespace CombatantBarrierApplyTests
{
bool Run();
}

namespace TransportInboxTests
{
bool Run();
bool RunRouter();
}

namespace ReliableSendQueueTests
{
bool Run();
}

namespace SnapshotSendQueueTests
{
bool Run();
}

namespace OutgoingTrafficTests
{
bool Run();
}

namespace BaselineSendTests
{
bool Run();
}

namespace SerialSequenceTests
{
struct SequenceCase
{
	const char* Name;
	u32 Candidate;
	u32 Reference;
	bool Expected;
};

constexpr SequenceCase Cases[] = {
	{"ordinary successor", 42u, 41u, true},
	{"ordinary predecessor", 41u, 42u, false},
	{"duplicate", 42u, 42u, false},
	{"first sequence after wrap", 0u, 0xffffffffu, true},
	{"multi-step advance across wrap", 1u, 0xfffffffeu, true},
	{"stale sequence before wrap", 0xffffffffu, 0u, false},
	{"advance across the sign bit", 0x80000000u, 0x7fffffffu, true},
	{"largest allowed forward distance across wrap", 0x7ffffffdu, 0xfffffffeu, true},
	{"half range clockwise", 0x90000000u, 0x10000000u, false},
	{"half range counterclockwise", 0x10000000u, 0x90000000u, false},
	{"one farther than half range", 0x80000001u, 0u, false},
};

static bool CheckIsNewer(const SequenceCase& Case)
{
	const bool Actual = Multiplayer::IsSequenceNewer(Case.Candidate, Case.Reference);
	if (Actual != Case.Expected)
	{
		std::fprintf(stderr, "%s: expected IsSequenceNewer to return %s\n", Case.Name, Case.Expected ? "true" : "false");
		return false;
	}
	return true;
}
}

int main(int ArgumentCount, char** Arguments)
{
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--survivor-satiety") == 0)
	{
		return SurvivorSatietyTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--coop-reserve-ammo") == 0)
	{
		return CoopReserveAmmoTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--worker-survivor-snapshot") == 0)
	{
		return WorkerSurvivorSnapshotTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--worker-combat") == 0)
	{
		return WorkerCombatTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--worker-local-events") == 0)
	{
		return WorkerLocalEventTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--worker-object-registry") == 0)
	{
		return WorkerObjectPlanTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--live-object-lifecycle") == 0)
	{
		return LiveObjectLifecycleTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--authoritative-map") == 0)
	{
		return AuthoritativeMapTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--coop-worker-ipc") == 0)
	{
		return CoopWorkerIpcTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--coop-map-worker") == 0)
	{
		return CoopMapTransferTests::RunWorker() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--coop-map-transfer") == 0)
	{
		return CoopMapTransferTests::RunTransfer() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--coop-lan-admission") == 0)
	{
		return CoopLanAdmissionTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--coop-transfer-journal") == 0)
	{
		return CoopTransferJournalTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--verify-failure") == 0)
	{
		return SerialSequenceTests::CheckIsNewer({"deliberate failure", 42u, 41u, false}) ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--legacy-multipacket") == 0)
	{
		if (!LegacyMultipacketTests::Run())
		{
			return EXIT_FAILURE;
		}
		std::puts("Legacy multipacket checks passed");
		return EXIT_SUCCESS;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--coop-rendered-session") == 0)
	{
		return CoopRenderedSessionTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--coop-actor-controls") == 0)
	{
		return CoopActorControlsTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--client-map-lifecycle") == 0)
	{
		return ClientMapLifecycleTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--legacy-startup") == 0)
	{
		if (!LegacyStartupTests::Run())
		{
			return EXIT_FAILURE;
		}
		std::puts("Legacy startup and admission checks passed");
		return EXIT_SUCCESS;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--legacy-clock-sync") == 0)
	{
		if (!LegacyClockSyncTests::Run())
		{
			return EXIT_FAILURE;
		}
		std::puts("Legacy clock sync checks passed");
		return EXIT_SUCCESS;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--map-sync") == 0)
	{
		return MapSyncWaitTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--weapon-spread") == 0)
	{
		return WeaponSpreadTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--scripted-transport") == 0)
	{
		return ScriptedTransportTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--wire-envelope") == 0)
	{
		return WireEnvelopeTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--player-input") == 0)
	{
		return PlayerInputTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--wire-payload") == 0)
	{
		return WirePayloadTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--client-hello") == 0)
	{
		return ClientHelloTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--server-welcome") == 0)
	{
		return ServerWelcomeTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--admission-reject") == 0)
	{
		return AdmissionRejectTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--pending-admission") == 0)
	{
		return PendingAdmissionTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--admission-completion") == 0)
	{
		return AdmissionCompletionTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--pending-admission-limit") == 0)
	{
		return PendingAdmissionLimitTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--peer-join") == 0)
	{
		return PeerJoinTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--client-join") == 0)
	{
		return ClientJoinTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--baseline-transfer") == 0)
	{
		return BaselineTransferTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--baseline-staging") == 0)
	{
		return BaselineStagingTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--baseline-records") == 0)
	{
		return BaselineRecordsTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--baseline-staging-budget") == 0)
	{
		return BaselineStagingBudgetTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--baseline-rebase") == 0)
	{
		return BaselineRebaseTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--peer-rebase") == 0)
	{
		return PeerRebaseTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--catch-up-event-queue") == 0)
	{
		return CatchUpEventQueueTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--client-catch-up") == 0)
	{
		return ClientCatchUpTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--stalker-navigation") == 0)
	{
		return StalkerPrerequisitesTests::RunNavigation() ? EXIT_SUCCESS : EXIT_FAILURE;
	}

	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--dedicated-arena-nav") == 0)
	{
		return DedicatedArenaNavigationTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}

	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--arena-nav-package") == 0)
	{
		return ArenaNavigationPackageTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}

	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--arena-movement") == 0)
	{
		return ArenaMovementTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--arena-stalker-pose") == 0)
	{
		return ArenaStalkerPoseTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--local-bot-match") == 0)
	{
		return LocalBotMatchTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--arena-annotations") == 0)
	{
		return ArenaAnnotationTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--arena-native-grid-writer") == 0)
	{
		return ArenaNativeGridWriterTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--arena-walk-grid-generator") == 0)
	{
		return ArenaWalkGridGeneratorTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--arena-walk-grid") == 0)
	{
		return ArenaWalkGridTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--arena-cover-bake") == 0)
	{
		return ArenaCoverBakeTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--archive-selection") == 0)
	{
		return ArchiveSelectionTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--arena-cform") == 0)
	{
		return ArenaCFormTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--arena-ladder-bake") == 0)
	{
		return ArenaLadderBakeTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--arena-ladders") == 0)
	{
		return ArenaLadderTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--worker-projectile-lifecycle") == 0)
	{
		return WorkerProjectileLifecycleTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--worker-grenade-fuse") == 0)
	{
		return WorkerGrenadeFuseTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--worker-target-history") == 0)
	{
		return WorkerTargetHistoryTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--animation-track-clock") == 0)
	{
		return AnimationTrackClockTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--worker-sound-playback") == 0)
	{
		return WorkerSoundPlaybackTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--worker-footsteps") == 0)
	{
		return WorkerFootstepsTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--worker-stalker-sight") == 0)
	{
		return WorkerStalkerSightTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--worker-monster-ticks") == 0)
	{
		return WorkerMonsterTicksTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--telekinetic-impact") == 0)
	{
		return TelekineticImpactTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--telekinetic-fire-cycle") == 0)
	{
		return TelekineticFireCycleTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--poltergeist-detection") == 0)
	{
		return PoltergeistDetectionTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--poltergeist-flames") == 0)
	{
		return PoltergeistFlamesTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--gravi-wave-travel") == 0)
	{
		return GraviWaveTravelTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--anti-aim") == 0)
	{
		return AntiAimTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--pseudogiant-stomp") == 0)
	{
		return PseudogiantStompTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--monster-hit-recoil") == 0)
	{
		return MonsterHitRecoilTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--psy-dog-phantoms") == 0)
	{
		return PsyDogPhantomsTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--influence-damage") == 0)
	{
		return InfluenceDamageTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--controller-tube") == 0)
	{
		return ControllerTubeTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--controller-aura") == 0)
	{
		return ControllerAuraTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--survivor-restraint") == 0)
	{
		return SurvivorRestraintTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--bloodsucker-vampire") == 0)
	{
		return BloodsuckerVampireTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--bloodsucker-cloak") == 0)
	{
		return BloodsuckerCloakTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--coop-view-cue") == 0)
	{
		return CoopViewCueTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--coop-view-cue-delivery") == 0)
	{
		return CoopViewCueDeliveryTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--poltergeist-flight") == 0)
	{
		return PoltergeistFlightTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--worker-creature-steering") == 0)
	{
		return WorkerCreatureSteeringTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--worker-stalker-firearm") == 0)
	{
		return WorkerStalkerFirearmTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--stalker-firing-cycle") == 0)
	{
		return StalkerFiringCycleTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--stalker-authority") == 0)
	{
		return StalkerPrerequisitesTests::RunAuthority() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--w1-navigation-option") == 0)
	{
		return StalkerPrerequisitesTests::RunW1Option() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--combatant-registry") == 0)
	{
		return CombatantRegistryTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--participant-connection") == 0)
	{
		return ParticipantConnectionTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--catch-up-despawn") == 0)
	{
		return CatchUpDespawnTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--combatant-replicas") == 0)
	{
		return CombatantReplicasTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--replica-snapshot") == 0)
	{
		return ReplicaSnapshotTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--snapshot-batch") == 0)
	{
		return SnapshotBatchTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--combatant-snapshot") == 0)
	{
		return CombatantSnapshotTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--replica-snapshot-dispatch") == 0)
	{
		return ReplicaSnapshotDispatchTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--replica-snapshot-queue") == 0)
	{
		return ReplicaSnapshotDispatchTests::RunQueue() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--combatant-baseline") == 0)
	{
		return CombatantSnapshotTests::RunBaseline() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--combatant-baseline-import") == 0)
	{
		return CombatantBaselineImportTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--combatant-barrier") == 0)
	{
		return CombatantBarrierTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--combatant-barrier-apply") == 0)
	{
		return CombatantBarrierApplyTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--transport-event-router") == 0)
	{
		return TransportInboxTests::RunRouter() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--transport-inbox") == 0)
	{
		return TransportInboxTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--reliable-send-queue") == 0)
	{
		return ReliableSendQueueTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--snapshot-send-queue") == 0)
	{
		return SnapshotSendQueueTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--outgoing-traffic") == 0)
	{
		return OutgoingTrafficTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount == 2 && std::strcmp(Arguments[1], "--baseline-send") == 0)
	{
		return BaselineSendTests::Run() ? EXIT_SUCCESS : EXIT_FAILURE;
	}
	if (ArgumentCount != 1)
	{
		std::fputs("Unexpected multiplayer test arguments\n", stderr);
		return EXIT_FAILURE;
	}

	bool Passed = true;
	for (const auto& Case : SerialSequenceTests::Cases)
	{
		if (!SerialSequenceTests::CheckIsNewer(Case))
		{
			Passed = false;
		}
	}
	if (Passed)
	{
		std::puts("Sequence comparisons passed");
	}
	return Passed ? EXIT_SUCCESS : EXIT_FAILURE;
}

