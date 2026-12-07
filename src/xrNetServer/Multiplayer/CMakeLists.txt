add_library(xrNetServerMultiplayer OBJECT
    SerialSequence.cpp SerialSequence.h
    WireEndian.h
    WireEnvelope.cpp WireEnvelope.h
    ReliableSendQueue.h
    ActionResult.cpp ActionResult.h ActionResultSend.h
    ViewCueMessage.cpp ViewCueMessage.h ViewCueSend.h
    CoopHealthMessage.cpp CoopHealthMessage.h
    CoopConditionMessage.cpp CoopConditionMessage.h SurvivorConditions.h
    CoopEquipmentMessage.cpp
    CoopOwnerInventory.cpp CoopEquipmentMessage.h SurvivorEquipment.h
    OutgoingTraffic.cpp OutgoingTraffic.h
    WirePayload.cpp WirePayload.h
    CompatibilityId.h
    ClientHello.cpp ClientHello.h
    ServerWelcome.cpp ServerWelcome.h
    AdmissionReject.cpp AdmissionReject.h
    PendingAdmission.cpp PendingAdmission.h
    JoinTypes.cpp JoinTypes.h
    CombatantIdentity.h
    CoopMapTransfer.cpp CoopMapTransfer.h
    CoopCoordinatorTransfer.cpp CoopCoordinatorTransfer.h
    CoopLanAdmission.cpp CoopLanAdmission.h
    CoopMapMessages.cpp CoopMapMessages.h
    CoopTransferJournal.cpp CoopTransferJournal.h
    Platform/CoopTransferJournalFile.cpp Platform/CoopTransferJournalFile.h
    CoopWorkerIpc.cpp CoopWorkerIpc.h CoopWorkerEndpoint.h
    CoopWorkerGameplay.cpp CoopWorkerGameplay.h CoopWorkerInputState.h
    CoopWorkerMapGameplay.cpp CoopWorkerMapGameplay.h
    PlayerInput.cpp PlayerInput.h
    CommandReceiveWindow.cpp CommandReceiveWindow.h
    PeerJoin.cpp PeerJoin.h
    BoundMessage.cpp BoundMessage.h
    ClientJoin.cpp ClientJoin.h JoinBarrierFields.h
    BaselineTransfer.cpp BaselineTransfer.h
    BaselineSend.cpp BaselineSend.h
    BaselineStaging.cpp BaselineStaging.h
    BaselineStagingBudget.cpp BaselineStagingBudget.h
    BaselineRecords.cpp BaselineRecords.h
    CatchUpEvent.h
    CatchUpDespawn.cpp CatchUpDespawn.h
    SnapshotBatch.cpp SnapshotBatch.h
    SnapshotSendQueue.cpp SnapshotSendQueue.h
    CombatantSnapshot.cpp CombatantSnapshot.h
    CombatantBaseline.cpp CombatantBaseline.h
    CombatantBarrier.cpp CombatantBarrier.h
    CatchUpEventQueue.cpp CatchUpEventQueue.h
    ClientCatchUp.cpp ClientCatchUp.h
)
target_include_directories(xrNetServerMultiplayer PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
set_target_properties(xrNetServerMultiplayer PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    POSITION_INDEPENDENT_CODE ON
)

