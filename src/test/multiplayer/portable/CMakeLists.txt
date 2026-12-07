cmake_minimum_required(VERSION 3.26)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(MultiplayerPortableTests LANGUAGES C CXX)
    enable_testing()
    add_subdirectory("../../../xrNetServer/Multiplayer" xrNetServerMultiplayer)
endif()

find_program(IXRAY_LUA_TEST_EXECUTABLE NAMES luajit)
if(IXRAY_LUA_TEST_EXECUTABLE)
    foreach(asset_variant IN ITEMS gamedata gamedata_cs gamedata_coc)
        cmake_path(SET logic_script NORMALIZE "${CMAKE_CURRENT_SOURCE_DIR}/../../../../${asset_variant}/scripts/xr_logic.script")
        add_test(NAME Multiplayer.WorkerDoorScriptTiming.${asset_variant}
            COMMAND "${IXRAY_LUA_TEST_EXECUTABLE}" -joff
                "${CMAKE_CURRENT_SOURCE_DIR}/WorkerDoorScriptTimingTests.lua"
                "${logic_script}"
                "${asset_variant}")
        set_tests_properties(Multiplayer.WorkerDoorScriptTiming.${asset_variant} PROPERTIES LABELS multiplayer)
    endforeach()
    foreach(asset_variant IN ITEMS gamedata gamedata_coc)
        cmake_path(SET anomaly_script NORMALIZE "${CMAKE_CURRENT_SOURCE_DIR}/../../../../${asset_variant}/scripts/bind_anomaly_zone.script")
        add_test(NAME Multiplayer.WorkerAnomalyBinder.${asset_variant}
            COMMAND "${IXRAY_LUA_TEST_EXECUTABLE}" -joff
                "${CMAKE_CURRENT_SOURCE_DIR}/WorkerAnomalyBinderTests.lua"
                "${anomaly_script}")
        set_tests_properties(Multiplayer.WorkerAnomalyBinder.${asset_variant} PROPERTIES LABELS multiplayer)
    endforeach()
    foreach(asset_variant IN ITEMS gamedata_coc gamedata_soc)
        cmake_path(SET weather_script NORMALIZE "${CMAKE_CURRENT_SOURCE_DIR}/../../../../${asset_variant}/scripts/level_weathers.script")
        add_test(NAME Multiplayer.WorkerWeatherScriptTiming.${asset_variant}
            COMMAND "${IXRAY_LUA_TEST_EXECUTABLE}" -joff
                "${CMAKE_CURRENT_SOURCE_DIR}/WorkerWeatherScriptTimingTests.lua"
                "${weather_script}"
                "${asset_variant}")
        set_tests_properties(Multiplayer.WorkerWeatherScriptTiming.${asset_variant} PROPERTIES LABELS multiplayer)
    endforeach()
    foreach(asset_variant IN ITEMS gamedata gamedata_cs gamedata_coc gamedata_soc)
        cmake_path(SET weather_script NORMALIZE "${CMAKE_CURRENT_SOURCE_DIR}/../../../../${asset_variant}/scripts/level_weathers.script")
        add_test(NAME Multiplayer.WorkerWeatherManager.${asset_variant}
            COMMAND "${IXRAY_LUA_TEST_EXECUTABLE}" -joff
                "${CMAKE_CURRENT_SOURCE_DIR}/WorkerWeatherManagerTests.lua"
                "${weather_script}"
                "${asset_variant}")
        set_tests_properties(Multiplayer.WorkerWeatherManager.${asset_variant} PROPERTIES LABELS multiplayer)
    endforeach()
endif()

add_executable(TestCompiledMapProbeOptions CompiledMapProbeOptionsTests.cpp)
set_target_properties(TestCompiledMapProbeOptions PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
add_test(NAME Multiplayer.CompiledMapProbeOptions COMMAND TestCompiledMapProbeOptions)
set_tests_properties(Multiplayer.CompiledMapProbeOptions PROPERTIES LABELS "multiplayer")

add_executable(TestAnomalyZoneCycle AnomalyZoneCycleTests.cpp)
set_target_properties(TestAnomalyZoneCycle PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
add_test(NAME Multiplayer.AnomalyZoneCycle COMMAND TestAnomalyZoneCycle)
set_tests_properties(Multiplayer.AnomalyZoneCycle PROPERTIES LABELS multiplayer)

add_executable(TestWorkerAnomalyRecovery WorkerAnomalyRecoveryTests.cpp)
set_target_properties(TestWorkerAnomalyRecovery PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
add_test(NAME Multiplayer.WorkerAnomalyRecovery COMMAND TestWorkerAnomalyRecovery)
set_tests_properties(Multiplayer.WorkerAnomalyRecovery PROPERTIES LABELS multiplayer)

add_executable(TestWorkerAnomalyBootstrap WorkerAnomalyBootstrapTests.cpp)
set_target_properties(TestWorkerAnomalyBootstrap PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
add_test(NAME Multiplayer.WorkerAnomalyBootstrap COMMAND TestWorkerAnomalyBootstrap)
set_tests_properties(Multiplayer.WorkerAnomalyBootstrap PROPERTIES LABELS multiplayer)

add_executable(TestWorkerAnomalyState WorkerAnomalyStateTests.cpp)
set_target_properties(TestWorkerAnomalyState PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
add_test(NAME Multiplayer.WorkerAnomalyState COMMAND TestWorkerAnomalyState)
set_tests_properties(Multiplayer.WorkerAnomalyState PROPERTIES LABELS multiplayer)

add_executable(TestAuthoredAnomalyDefinition AuthoredAnomalyDefinitionTests.cpp)
set_target_properties(TestAuthoredAnomalyDefinition PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
add_test(NAME Multiplayer.AuthoredAnomalyDefinition COMMAND TestAuthoredAnomalyDefinition "${CMAKE_CURRENT_SOURCE_DIR}/../../../..")
set_tests_properties(Multiplayer.AuthoredAnomalyDefinition PROPERTIES LABELS multiplayer)

add_executable(TestWorkerEmissionImpact WorkerEmissionImpactTests.cpp)
set_target_properties(TestWorkerEmissionImpact PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
add_test(NAME Multiplayer.WorkerEmissionImpact COMMAND TestWorkerEmissionImpact)
set_tests_properties(Multiplayer.WorkerEmissionImpact PROPERTIES LABELS multiplayer)

add_executable(TestWorkerEmissionShelters WorkerEmissionShelterTests.cpp)
set_target_properties(TestWorkerEmissionShelters PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
add_test(NAME Multiplayer.WorkerEmissionShelters COMMAND TestWorkerEmissionShelters)
set_tests_properties(Multiplayer.WorkerEmissionShelters PROPERTIES LABELS multiplayer)

add_executable(TestWorkerStalkerCombatProbe WorkerStalkerCombatProbeTests.cpp)
set_target_properties(TestWorkerStalkerCombatProbe PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
add_test(NAME Multiplayer.WorkerStalkerCombatProbe COMMAND TestWorkerStalkerCombatProbe)
set_tests_properties(Multiplayer.WorkerStalkerCombatProbe PROPERTIES LABELS multiplayer)

add_executable(TestWorkerMutantMeleeProbe WorkerMutantMeleeProbeTests.cpp)
set_target_properties(TestWorkerMutantMeleeProbe PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
add_test(NAME Multiplayer.WorkerMutantMeleeProbe COMMAND TestWorkerMutantMeleeProbe)
set_tests_properties(Multiplayer.WorkerMutantMeleeProbe PROPERTIES LABELS multiplayer)

add_executable(TestWorkerGrenadeProbe WorkerGrenadeProbeTests.cpp)
set_target_properties(TestWorkerGrenadeProbe PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
add_test(NAME Multiplayer.WorkerGrenadeProbe COMMAND TestWorkerGrenadeProbe)
set_tests_properties(Multiplayer.WorkerGrenadeProbe PROPERTIES LABELS multiplayer)

add_executable(TestWorkerAnomalyDamageProbe WorkerAnomalyDamageProbeTests.cpp)
set_target_properties(TestWorkerAnomalyDamageProbe PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
add_test(NAME Multiplayer.WorkerAnomalyDamageProbe COMMAND TestWorkerAnomalyDamageProbe)
set_tests_properties(Multiplayer.WorkerAnomalyDamageProbe PROPERTIES LABELS multiplayer)

add_executable(TestWorkerEncounter WorkerEncounterTests.cpp)
set_target_properties(TestWorkerEncounter PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
add_test(NAME Multiplayer.WorkerEncounter COMMAND TestWorkerEncounter)
set_tests_properties(Multiplayer.WorkerEncounter PROPERTIES LABELS multiplayer)

add_executable(TestMultiplayerUnit
    SerialSequenceTests.cpp
    MapSyncWaitTests.cpp
    CoopMapTransferTests.cpp
    CoopTransferJournalTests.cpp
    CoopLanAdmissionTests.cpp
    AuthoritativeMapTests.cpp
    WorkerFixedTickDriverTests.cpp
    WorkerEmissionSchedulerTests.cpp
    StalkerFiringCycleTests.cpp
    WorkerStalkerFirearmTests.cpp
    WorkerCreatureSteeringTests.cpp
    WorkerStalkerSightTests.cpp
    WorkerMonsterTicksTests.cpp
    TelekineticImpactTests.cpp
    TelekineticFireCycleTests.cpp
    PoltergeistDetectionTests.cpp
    PoltergeistFlamesTests.cpp
    GraviWaveTravelTests.cpp
    AntiAimTests.cpp
    PseudogiantStompTests.cpp
    MonsterHitRecoilTests.cpp
    PsyDogPhantomsTests.cpp
    InfluenceDamageTests.cpp
    ControllerTubeTests.cpp
    ControllerAuraTests.cpp
    SurvivorRestraintTests.cpp
    BloodsuckerVampireTests.cpp
    BloodsuckerCloakTests.cpp
    PoltergeistFlightTests.cpp
    WorkerFootstepsTests.cpp
    WorkerSoundPlaybackTests.cpp
    AnimationTrackClockTests.cpp
    WorkerTargetHistoryTests.cpp
    WorkerProjectileLifecycleTests.cpp
    WorkerGrenadeFuseTests.cpp
    WorkerMovementTests.cpp
    WorkerBulletAdvanceTests.cpp
    WorkerFirearmExecutionTests.cpp
    WorkerPlayerFirearmTests.cpp
    WorkerMagazineFirearmTests.cpp
    FixedTickPlayerInputTests.cpp
    FixedTickPlayerActionTests.cpp
    ActionResultDeliveryTests.cpp
    LiveObjectLifecycleTests.cpp
    WorkerObjectPlanTests.cpp
    WorkerLocalEventTests.cpp
    WorkerCombatTests.cpp
    WorkerSurvivorSnapshotTests.cpp
    SurvivorSatietyTests.cpp
    CoopReserveAmmoTests.cpp
    ../../../xrNetServer/Multiplayer/WorkerSurvivorSnapshot.cpp
    CoopWorkerIpcTests.cpp
    CoopActionIpcTests.cpp
    CoopViewCueTests.cpp
    CoopViewCueDeliveryTests.cpp
    LegacyClockSyncTests.cpp
    LegacyStartupTests.cpp
    ClientMapLifecycleTests.cpp
    CoopActorControlsTests.cpp
    CoopRenderedSessionTests.cpp
    ../../../xrGame/Multiplayer/CoopRenderedSession.cpp
    ../../../xrGame/Multiplayer/CoopActorControls.cpp
    LegacyMultipacketTests.cpp
    WeaponSpreadTests.cpp
    ScriptedTransportTests.cpp
    TransportInboxTests.cpp
    ReliableSendQueueTests.cpp
    SnapshotSendQueueTests.cpp
    OutgoingTrafficTests.cpp
    BaselineSendTests.cpp
    WireEnvelopeTests.cpp
    WirePayloadTests.cpp
    PlayerInputTests.cpp
    ClientHelloTests.cpp
    ServerWelcomeTests.cpp
    AdmissionRejectTests.cpp
    PendingAdmissionTests.cpp
    AdmissionCompletionTests.cpp
    PendingAdmissionLimitTests.cpp
    PeerJoinTests.cpp
    ClientJoinTests.cpp
    BaselineTransferTests.cpp
    BaselineStagingTests.cpp
    BaselineRecordsTests.cpp
    BaselineStagingBudgetTests.cpp
    BaselineRebaseTests.cpp
    PeerRebaseTests.cpp
    CatchUpEventQueueTests.cpp
    ClientCatchUpTests.cpp
    StalkerPrerequisitesTests.cpp
    ArenaLadderTests.cpp
    ArenaLadderBakeTests.cpp
    ArenaCFormTests.cpp
    ArchiveSelectionTests.cpp
    ArenaCoverBakeTests.cpp
    ArenaWalkGridTests.cpp
    ArenaWalkGridGeneratorTests.cpp
    ArenaNativeGridWriterTests.cpp
    ArenaAnnotationTests.cpp
    ArenaStalkerPoseTests.cpp
    LocalBotMatchTests.cpp
    ArenaMovementTests.cpp
    ArenaNavigationPackageTests.cpp
    DedicatedArenaNavigationTests.cpp
    CombatantRegistryTests.cpp
    ParticipantConnectionTests.cpp
    CatchUpDespawnTests.cpp
    CombatantReplicasTests.cpp
    ReplicaSnapshotTests.cpp
    SnapshotBatchTests.cpp
    CombatantSnapshotTests.cpp
    CombatantBaselineImportTests.cpp
    CombatantBarrierTests.cpp
    CombatantBarrierApplyTests.cpp
    ReplicaSnapshotDispatchTests.cpp
    ../transport/ScriptedTransport.cpp
)
target_link_libraries(TestMultiplayerUnit PRIVATE xrNetServerMultiplayer)
set_target_properties(TestMultiplayerUnit PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)

add_test(NAME Multiplayer.Sequence COMMAND TestMultiplayerUnit)
add_test(NAME Multiplayer.MapSyncDeadline COMMAND TestMultiplayerUnit --map-sync)
add_test(NAME Multiplayer.CoopMapWorker COMMAND TestMultiplayerUnit --coop-map-worker)
add_test(NAME Multiplayer.CoopMapTransfer COMMAND TestMultiplayerUnit --coop-map-transfer)
add_test(NAME Multiplayer.CoopLanAdmission COMMAND TestMultiplayerUnit --coop-lan-admission)
set_tests_properties(Multiplayer.CoopLanAdmission PROPERTIES LABELS multiplayer)
add_test(NAME Multiplayer.CoopTransferJournal COMMAND TestMultiplayerUnit --coop-transfer-journal)
set_tests_properties(Multiplayer.CoopTransferJournal PROPERTIES LABELS multiplayer)
add_test(NAME Multiplayer.CoopWorkerIpc COMMAND TestMultiplayerUnit --coop-worker-ipc)
add_test(NAME Multiplayer.CoopViewCue COMMAND TestMultiplayerUnit --coop-view-cue)
add_test(NAME Multiplayer.CoopViewCueDelivery COMMAND TestMultiplayerUnit --coop-view-cue-delivery)
add_test(NAME Multiplayer.AuthoritativeMap COMMAND TestMultiplayerUnit --authoritative-map)
add_test(NAME Multiplayer.LiveObjectLifecycle COMMAND TestMultiplayerUnit --live-object-lifecycle)
add_test(NAME Multiplayer.WorkerObjectRegistry COMMAND TestMultiplayerUnit --worker-object-registry)
add_test(NAME Multiplayer.WorkerLocalEvents COMMAND TestMultiplayerUnit --worker-local-events)
add_test(NAME Multiplayer.WorkerCombat COMMAND TestMultiplayerUnit --worker-combat)
add_test(NAME Multiplayer.WorkerSurvivorSnapshot COMMAND TestMultiplayerUnit --worker-survivor-snapshot)
add_test(NAME Multiplayer.SurvivorSatiety COMMAND TestMultiplayerUnit --survivor-satiety)
set_tests_properties(Multiplayer.SurvivorSatiety PROPERTIES LABELS multiplayer)
add_test(NAME Multiplayer.CoopReserveAmmo COMMAND TestMultiplayerUnit --coop-reserve-ammo)
set_tests_properties(Multiplayer.CoopReserveAmmo PROPERTIES LABELS multiplayer)
set_tests_properties(Multiplayer.CoopMapWorker Multiplayer.CoopMapTransfer Multiplayer.CoopWorkerIpc Multiplayer.CoopViewCue Multiplayer.CoopViewCueDelivery Multiplayer.AuthoritativeMap Multiplayer.LiveObjectLifecycle Multiplayer.WorkerObjectRegistry Multiplayer.WorkerLocalEvents Multiplayer.WorkerCombat Multiplayer.WorkerSurvivorSnapshot PROPERTIES LABELS multiplayer)
add_test(NAME Multiplayer.LegacyClockSync COMMAND TestMultiplayerUnit --legacy-clock-sync)
add_test(NAME Multiplayer.CoopActorControls COMMAND TestMultiplayerUnit --coop-actor-controls)
add_test(NAME Multiplayer.CoopRenderedSession COMMAND TestMultiplayerUnit --coop-rendered-session)
set_tests_properties(Multiplayer.CoopActorControls PROPERTIES LABELS multiplayer)
add_test(NAME Multiplayer.ClientMapLifecycle COMMAND TestMultiplayerUnit --client-map-lifecycle)
set_tests_properties(Multiplayer.ClientMapLifecycle PROPERTIES LABELS multiplayer)
add_test(NAME Multiplayer.LegacyStartup COMMAND TestMultiplayerUnit --legacy-startup)
add_test(NAME Multiplayer.LegacyMultipacket COMMAND TestMultiplayerUnit --legacy-multipacket)
add_test(NAME Multiplayer.WeaponSpread COMMAND TestMultiplayerUnit --weapon-spread)
add_test(NAME Multiplayer.ScriptedTransport COMMAND TestMultiplayerUnit --scripted-transport)
add_test(NAME Multiplayer.TransportInbox COMMAND TestMultiplayerUnit --transport-inbox)
add_test(NAME Multiplayer.TransportEventRouter COMMAND TestMultiplayerUnit --transport-event-router)
set_tests_properties(Multiplayer.TransportInbox Multiplayer.TransportEventRouter PROPERTIES TIMEOUT 10)
add_test(NAME Multiplayer.ReliableSendQueue COMMAND TestMultiplayerUnit --reliable-send-queue)
add_test(NAME Multiplayer.SnapshotSendQueue COMMAND TestMultiplayerUnit --snapshot-send-queue)
add_test(NAME Multiplayer.OutgoingTraffic COMMAND TestMultiplayerUnit --outgoing-traffic)
add_test(NAME Multiplayer.BaselineSend COMMAND TestMultiplayerUnit --baseline-send)
set_tests_properties(Multiplayer.ReliableSendQueue Multiplayer.SnapshotSendQueue Multiplayer.OutgoingTraffic Multiplayer.BaselineSend PROPERTIES LABELS multiplayer)
add_test(NAME Multiplayer.WireEnvelope COMMAND TestMultiplayerUnit --wire-envelope)
add_test(NAME Multiplayer.WirePayload COMMAND TestMultiplayerUnit --wire-payload)
add_test(NAME Multiplayer.PlayerInput COMMAND TestMultiplayerUnit --player-input)
set_tests_properties(Multiplayer.PlayerInput PROPERTIES LABELS multiplayer)
add_test(NAME Multiplayer.ClientHello COMMAND TestMultiplayerUnit --client-hello)
add_test(NAME Multiplayer.ServerWelcome COMMAND TestMultiplayerUnit --server-welcome)
add_test(NAME Multiplayer.AdmissionReject COMMAND TestMultiplayerUnit --admission-reject)
add_test(NAME Multiplayer.PendingAdmission COMMAND TestMultiplayerUnit --pending-admission)
add_test(NAME Multiplayer.AdmissionCompletion COMMAND TestMultiplayerUnit --admission-completion)
add_test(NAME Multiplayer.PendingAdmissionLimit COMMAND TestMultiplayerUnit --pending-admission-limit)
add_test(NAME Multiplayer.PeerJoin COMMAND TestMultiplayerUnit --peer-join)
add_test(NAME Multiplayer.ClientJoin COMMAND TestMultiplayerUnit --client-join)
add_test(NAME Multiplayer.BaselineTransfer COMMAND TestMultiplayerUnit --baseline-transfer)
add_test(NAME Multiplayer.BaselineStaging COMMAND TestMultiplayerUnit --baseline-staging)
add_test(NAME Multiplayer.BaselineRecords COMMAND TestMultiplayerUnit --baseline-records)
add_test(NAME Multiplayer.BaselineStagingBudget COMMAND TestMultiplayerUnit --baseline-staging-budget)
add_test(NAME Multiplayer.BaselineRebase COMMAND TestMultiplayerUnit --baseline-rebase)
add_test(NAME Multiplayer.PeerRebase COMMAND TestMultiplayerUnit --peer-rebase)
add_test(NAME Multiplayer.CatchUpEventQueue COMMAND TestMultiplayerUnit --catch-up-event-queue)
add_test(NAME Multiplayer.ClientCatchUp COMMAND TestMultiplayerUnit --client-catch-up)
add_test(NAME Multiplayer.StalkerNavigation COMMAND TestMultiplayerUnit --stalker-navigation)
add_test(NAME Multiplayer.StalkerAuthority COMMAND TestMultiplayerUnit --stalker-authority)
add_test(NAME Multiplayer.StalkerFiringCycle COMMAND TestMultiplayerUnit --stalker-firing-cycle)
add_test(NAME Multiplayer.WorkerStalkerFirearm COMMAND TestMultiplayerUnit --worker-stalker-firearm)
add_test(NAME Multiplayer.WorkerCreatureSteering COMMAND TestMultiplayerUnit --worker-creature-steering)
add_test(NAME Multiplayer.WorkerStalkerSight COMMAND TestMultiplayerUnit --worker-stalker-sight)
add_test(NAME Multiplayer.WorkerMonsterTicks COMMAND TestMultiplayerUnit --worker-monster-ticks)
add_test(NAME Multiplayer.TelekineticImpact COMMAND TestMultiplayerUnit --telekinetic-impact)
add_test(NAME Multiplayer.TelekineticFireCycle COMMAND TestMultiplayerUnit --telekinetic-fire-cycle)
add_test(NAME Multiplayer.PoltergeistDetection COMMAND TestMultiplayerUnit --poltergeist-detection)
add_test(NAME Multiplayer.PoltergeistFlames COMMAND TestMultiplayerUnit --poltergeist-flames)
add_test(NAME Multiplayer.GraviWaveTravel COMMAND TestMultiplayerUnit --gravi-wave-travel)
add_test(NAME Multiplayer.AntiAim COMMAND TestMultiplayerUnit --anti-aim)
add_test(NAME Multiplayer.PseudogiantStomp COMMAND TestMultiplayerUnit --pseudogiant-stomp)
add_test(NAME Multiplayer.MonsterHitRecoil COMMAND TestMultiplayerUnit --monster-hit-recoil)
add_test(NAME Multiplayer.PsyDogPhantoms COMMAND TestMultiplayerUnit --psy-dog-phantoms)
add_test(NAME Multiplayer.InfluenceDamage COMMAND TestMultiplayerUnit --influence-damage)
add_test(NAME Multiplayer.ControllerTube COMMAND TestMultiplayerUnit --controller-tube)
add_test(NAME Multiplayer.ControllerAura COMMAND TestMultiplayerUnit --controller-aura)
add_test(NAME Multiplayer.SurvivorRestraint COMMAND TestMultiplayerUnit --survivor-restraint)
add_test(NAME Multiplayer.BloodsuckerVampire COMMAND TestMultiplayerUnit --bloodsucker-vampire)
add_test(NAME Multiplayer.BloodsuckerCloak COMMAND TestMultiplayerUnit --bloodsucker-cloak)
add_test(NAME Multiplayer.PoltergeistFlight COMMAND TestMultiplayerUnit --poltergeist-flight)
add_test(NAME Multiplayer.WorkerFootsteps COMMAND TestMultiplayerUnit --worker-footsteps)
add_test(NAME Multiplayer.WorkerSoundPlayback COMMAND TestMultiplayerUnit --worker-sound-playback)
add_test(NAME Multiplayer.AnimationTrackClock COMMAND TestMultiplayerUnit --animation-track-clock)
add_test(NAME Multiplayer.WorkerTargetHistory COMMAND TestMultiplayerUnit --worker-target-history)
add_test(NAME Multiplayer.WorkerProjectileLifecycle COMMAND TestMultiplayerUnit --worker-projectile-lifecycle)
add_test(NAME Multiplayer.WorkerGrenadeFuse COMMAND TestMultiplayerUnit --worker-grenade-fuse)
add_test(NAME Multiplayer.W1NavigationOption COMMAND TestMultiplayerUnit --w1-navigation-option)
add_test(NAME Multiplayer.CombatantRegistry COMMAND TestMultiplayerUnit --combatant-registry)
add_test(NAME Multiplayer.ParticipantConnection COMMAND TestMultiplayerUnit --participant-connection)
add_test(NAME Multiplayer.CatchUpDespawn COMMAND TestMultiplayerUnit --catch-up-despawn)
add_test(NAME Multiplayer.CombatantReplicas COMMAND TestMultiplayerUnit --combatant-replicas)
add_test(NAME Multiplayer.ReplicaSnapshot COMMAND TestMultiplayerUnit --replica-snapshot)
add_test(NAME Multiplayer.SnapshotBatch COMMAND TestMultiplayerUnit --snapshot-batch)
add_test(NAME Multiplayer.CombatantSnapshot COMMAND TestMultiplayerUnit --combatant-snapshot)
add_test(NAME Multiplayer.ReplicaSnapshotDispatch COMMAND TestMultiplayerUnit --replica-snapshot-dispatch)
add_test(NAME Multiplayer.ReplicaSnapshotQueue COMMAND TestMultiplayerUnit --replica-snapshot-queue)
add_test(NAME Multiplayer.CombatantBaseline COMMAND TestMultiplayerUnit --combatant-baseline)
add_test(NAME Multiplayer.CombatantBaselineImport COMMAND TestMultiplayerUnit --combatant-baseline-import)
add_test(NAME Multiplayer.CombatantBarrier COMMAND TestMultiplayerUnit --combatant-barrier)
add_test(NAME Multiplayer.CombatantBarrierApply COMMAND TestMultiplayerUnit --combatant-barrier-apply)
set_tests_properties(
    Multiplayer.Sequence Multiplayer.MapSyncDeadline Multiplayer.LegacyClockSync Multiplayer.LegacyStartup Multiplayer.LegacyMultipacket Multiplayer.WeaponSpread Multiplayer.ScriptedTransport Multiplayer.TransportInbox Multiplayer.TransportEventRouter Multiplayer.WireEnvelope Multiplayer.WirePayload Multiplayer.ClientHello Multiplayer.ServerWelcome Multiplayer.AdmissionReject Multiplayer.PendingAdmission Multiplayer.AdmissionCompletion Multiplayer.PendingAdmissionLimit Multiplayer.PeerJoin Multiplayer.ClientJoin Multiplayer.BaselineTransfer Multiplayer.BaselineStaging Multiplayer.BaselineRecords Multiplayer.BaselineStagingBudget Multiplayer.BaselineRebase Multiplayer.PeerRebase Multiplayer.CatchUpEventQueue Multiplayer.ClientCatchUp Multiplayer.StalkerNavigation Multiplayer.StalkerAuthority Multiplayer.StalkerFiringCycle Multiplayer.WorkerStalkerFirearm Multiplayer.WorkerCreatureSteering Multiplayer.WorkerStalkerSight Multiplayer.WorkerMonsterTicks Multiplayer.TelekineticImpact Multiplayer.TelekineticFireCycle Multiplayer.PoltergeistDetection Multiplayer.PoltergeistFlames Multiplayer.GraviWaveTravel Multiplayer.AntiAim Multiplayer.PseudogiantStomp Multiplayer.MonsterHitRecoil Multiplayer.PsyDogPhantoms Multiplayer.InfluenceDamage Multiplayer.ControllerTube Multiplayer.ControllerAura Multiplayer.SurvivorRestraint Multiplayer.BloodsuckerVampire Multiplayer.BloodsuckerCloak Multiplayer.PoltergeistFlight Multiplayer.WorkerFootsteps Multiplayer.WorkerSoundPlayback Multiplayer.AnimationTrackClock Multiplayer.WorkerTargetHistory Multiplayer.WorkerProjectileLifecycle Multiplayer.WorkerGrenadeFuse Multiplayer.W1NavigationOption Multiplayer.CombatantRegistry Multiplayer.ParticipantConnection Multiplayer.CatchUpDespawn Multiplayer.CombatantReplicas Multiplayer.ReplicaSnapshot Multiplayer.SnapshotBatch Multiplayer.CombatantSnapshot Multiplayer.ReplicaSnapshotDispatch Multiplayer.ReplicaSnapshotQueue Multiplayer.CombatantBaseline Multiplayer.CombatantBaselineImport Multiplayer.CombatantBarrier Multiplayer.CombatantBarrierApply
    PROPERTIES LABELS multiplayer
)

option(IXRAY_MULTIPLAYER_VERIFY_TEST_FAILURE "Register a deliberately failing multiplayer harness check" OFF)
if(IXRAY_MULTIPLAYER_VERIFY_TEST_FAILURE)
    add_test(NAME Multiplayer.Sequence.DeliberateFailure COMMAND TestMultiplayerUnit --verify-failure)
endif()

add_test(NAME Multiplayer.ArenaLadders COMMAND TestMultiplayerUnit --arena-ladders)
set_tests_properties(Multiplayer.ArenaLadders PROPERTIES LABELS multiplayer)

set(ArenaCryptoRoot "${CMAKE_CURRENT_SOURCE_DIR}/../../../3rd-party/crypto/openssl")
add_library(ArenaNavigationFormat STATIC
    ../../../xrGame/Multiplayer/ArenaNavigationPackage.cpp
    ../../../utils/ArenaNavPack/LadderBake.cpp
    ../../../utils/ArenaNavPack/CFormReader.cpp
    ../../../utils/ArenaNavPack/GameMaterialReader.cpp
    ../../../utils/ArenaNavPack/CoverBake.cpp
    ../../../utils/ArenaNavPack/WalkGrid.cpp
    ../../../utils/ArenaNavPack/WalkGridGenerator.cpp
    ../../../utils/ArenaNavPack/WalkSurface.cpp
    ../../../utils/ArenaNavPack/NativeGridWriter.cpp
    ../../../utils/ArenaNavPack/Annotations.cpp
    ${ArenaCryptoRoot}/src/sha256.c
    ${ArenaCryptoRoot}/src/mem_clr.c
)
target_include_directories(ArenaNavigationFormat PRIVATE "${ArenaCryptoRoot}")
target_compile_features(ArenaNavigationFormat PUBLIC cxx_std_23)
target_link_libraries(TestMultiplayerUnit PRIVATE ArenaNavigationFormat)
add_test(NAME Multiplayer.ArenaNavigationPackage COMMAND TestMultiplayerUnit --arena-nav-package)
set_tests_properties(Multiplayer.ArenaNavigationPackage PROPERTIES LABELS multiplayer)

add_executable(ArenaNavPack ../../../utils/ArenaNavPack/main.cpp)
target_link_libraries(ArenaNavPack PRIVATE ArenaNavigationFormat)

option(IXRAY_COOP_WORKER_PROBE "Build the co-op two-process map-worker checkpoint" OFF)
if(IXRAY_COOP_WORKER_PROBE)
    if(NOT TARGET SDL3::SDL3)
        find_package(SDL3 3.2 CONFIG QUIET)
    endif()
    if(NOT TARGET SDL3::SDL3)
        include(FetchContent)
        set(SDL_SHARED OFF CACHE BOOL "" FORCE)
        set(SDL_STATIC ON CACHE BOOL "" FORCE)
        set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
        FetchContent_Declare(SDL3
            URL https://github.com/libsdl-org/SDL/archive/refs/tags/release-3.2.22.tar.gz
            DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        )
        FetchContent_MakeAvailable(SDL3)
    endif()
    add_executable(CoopWorkerProbe CoopWorkerProbe.cpp ../../../xrNetServer/Multiplayer/CoopWorkerProcess.cpp
        ../../../xrNetServer/Multiplayer/WorkerSurvivorSnapshot.cpp)
    target_link_libraries(CoopWorkerProbe PRIVATE xrNetServerMultiplayer ArenaNavigationFormat SDL3::SDL3)
    target_compile_features(CoopWorkerProbe PRIVATE cxx_std_23)
    set_target_properties(CoopWorkerProbe PROPERTIES CXX_EXTENSIONS OFF)
    if(WIN32 AND TARGET SDL3::SDL3-shared)
        add_custom_command(TARGET CoopWorkerProbe POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:SDL3::SDL3-shared> $<TARGET_FILE_DIR:CoopWorkerProbe>
        )
    endif()
    add_test(NAME Multiplayer.CoopWorkerProcesses COMMAND CoopWorkerProbe --synthetic)
    add_test(NAME Multiplayer.CoopWorkerGameplayProcesses COMMAND CoopWorkerProbe --synthetic-gameplay)
    add_test(NAME Multiplayer.CoopWorkerMapGameplayProcesses COMMAND CoopWorkerProbe --synthetic-map-gameplay)
    add_test(NAME Multiplayer.CoopWorkerSnapshotProcesses COMMAND CoopWorkerProbe --synthetic-snapshots)
    add_test(NAME Multiplayer.CoopCoordinatorRestart COMMAND ${CMAKE_COMMAND} -DProbe=$<TARGET_FILE:CoopWorkerProbe>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/CoopCoordinatorRestart.cmake)
    set_tests_properties(Multiplayer.CoopCoordinatorRestart PROPERTIES LABELS multiplayer TIMEOUT 45)
    set_tests_properties(Multiplayer.CoopWorkerProcesses Multiplayer.CoopWorkerGameplayProcesses Multiplayer.CoopWorkerMapGameplayProcesses Multiplayer.CoopWorkerSnapshotProcesses PROPERTIES LABELS multiplayer TIMEOUT 30)
endif()

add_test(NAME Multiplayer.DedicatedArenaNavigation COMMAND TestMultiplayerUnit --dedicated-arena-nav)
set_tests_properties(Multiplayer.DedicatedArenaNavigation PROPERTIES LABELS multiplayer)

add_test(NAME Multiplayer.ArenaMovement COMMAND TestMultiplayerUnit --arena-movement)
set_tests_properties(Multiplayer.ArenaMovement PROPERTIES LABELS multiplayer)

add_test(NAME Multiplayer.ArenaLadderBake COMMAND TestMultiplayerUnit --arena-ladder-bake)
set_tests_properties(Multiplayer.ArenaLadderBake PROPERTIES LABELS multiplayer)

add_test(NAME Multiplayer.ArenaCoverBake COMMAND TestMultiplayerUnit --arena-cover-bake)
set_tests_properties(Multiplayer.ArenaCoverBake PROPERTIES LABELS multiplayer)

add_test(NAME Multiplayer.ArenaCForm COMMAND TestMultiplayerUnit --arena-cform)
set_tests_properties(Multiplayer.ArenaCForm PROPERTIES LABELS multiplayer)
add_test(NAME Multiplayer.ArchiveSelection COMMAND TestMultiplayerUnit --archive-selection)
set_tests_properties(Multiplayer.ArchiveSelection PROPERTIES LABELS multiplayer)

add_test(NAME Multiplayer.ArenaWalkGrid COMMAND TestMultiplayerUnit --arena-walk-grid)
set_tests_properties(Multiplayer.ArenaWalkGrid PROPERTIES LABELS multiplayer)

add_test(NAME Multiplayer.ArenaWalkGridGenerator COMMAND TestMultiplayerUnit --arena-walk-grid-generator)
set_tests_properties(Multiplayer.ArenaWalkGridGenerator PROPERTIES LABELS multiplayer)

add_test(NAME Multiplayer.ArenaNativeGridWriter COMMAND TestMultiplayerUnit --arena-native-grid-writer)
set_tests_properties(Multiplayer.ArenaNativeGridWriter PROPERTIES LABELS multiplayer)

add_test(NAME Multiplayer.ArenaAnnotations COMMAND TestMultiplayerUnit --arena-annotations)
set_tests_properties(Multiplayer.ArenaAnnotations PROPERTIES LABELS multiplayer)

add_test(NAME Multiplayer.ArenaStalkerPose COMMAND TestMultiplayerUnit --arena-stalker-pose)
set_tests_properties(Multiplayer.ArenaStalkerPose PROPERTIES LABELS multiplayer)

add_test(NAME Multiplayer.LocalBotMatch COMMAND TestMultiplayerUnit --local-bot-match)
set_tests_properties(Multiplayer.LocalBotMatch PROPERTIES LABELS multiplayer)

