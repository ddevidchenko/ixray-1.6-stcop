#include "CoopRenderedSession.h"
#include "../../xrNetServer/Multiplayer/CatchUpDespawn.h"
#include "../../xrNetServer/Multiplayer/SerialSequence.h"
#include "../../xrNetServer/Multiplayer/ViewCueMessage.h"

#include <algorithm>
#include <charconv>
#include <limits>

namespace Multiplayer::Coop
{
namespace
{
constexpr u32 HelloSequence = 1;
constexpr u64 AssignmentTimeoutMs = 90000;
constexpr u64 SynchronizationTimeoutMs = 30000;
constexpr u64 ControlTimeoutMs = 8000;
}

std::optional<RenderedCoopJoin> ParseRenderedCoopJoin(xr_string_view Options) noexcept
{
	if (!Options.starts_with("coop/"))
	{
		return {};
	}
	Options.remove_prefix(5);
	const auto Colon = Options.find(':');
	const auto Slash = Options.find('/');
	if (Colon == Options.npos || Slash == Options.npos || Slash <= Colon)
	{
		return {};
	}
	const auto JoinFields = Options.substr(Slash + 1);
	const auto ContentSeparator = JoinFields.find('/');
	const auto Key = JoinFields.substr(0, ContentSeparator);
	RenderedCoopJoin Join;
	const auto Read = [](xr_string_view Field, u32& Value, int Base = 10) {
		const auto Parsed = std::from_chars(Field.data(), Field.data() + Field.size(), Value, Base);
		return Parsed.ec == std::errc{} && Parsed.ptr == Field.data() + Field.size();
	};
	u32 Port = 0;
	if (Key.size() != Join.Key.size() * 2 || !Read(Options.substr(Colon + 1, Slash - Colon - 1), Port) ||
		!Port || Port > std::numeric_limits<u16>::max())
	{
		return {};
	}
	Join.Port = static_cast<u16>(Port);
	auto Address = Options.substr(0, Colon);
	for (int Octet = 0; Octet < 4; ++Octet)
	{
		const auto Dot = Address.find('.');
		const bool Last = Octet == 3;
		u32 Part = 0;
		if (Last != (Dot == Address.npos) || !Read(Address.substr(0, Dot), Part) || Part > 255)
		{
			return {};
		}
		Join.IPv4 = (Join.IPv4 << 8) | Part;
		if (!Last)
		{
			Address.remove_prefix(Dot + 1);
		}
	}
	for (std::size_t Index = 0; Index < Join.Key.size(); ++Index)
	{
		u32 Byte = 0;
		if (!Read(Key.substr(Index * 2, 2), Byte, 16))
		{
			return {};
		}
		Join.Key[Index] = static_cast<u8>(Byte);
	}
	if (ContentSeparator != JoinFields.npos)
	{
		const auto Content = Wire::ParseCompatibilityId(JoinFields.substr(ContentSeparator + 1));
		if (!Content)
		{
			return {};
		}
		Join.Content = *Content;
	}
	return Join.IPv4 && Join.Key != LanJoinKey{} ? std::optional(Join) : std::nullopt;
}

RenderedCoopSession::RenderedCoopSession(ICoopRenderedWorld& World) noexcept
	: World(World), Control(ControlSlots, Wire::MaxMessageSize, ControlTimeoutMs),
	  Budget(BaselineBytes.size() + BarrierBytes.size(), 2)
{
}

RenderedCoopSession::~RenderedCoopSession()
{
	Close();
}

bool RenderedCoopSession::Queue(xr_span<const u8> Packet, u64 Now) noexcept
{
	return Control.Enqueue(Packet, Now) == ReliableEnqueueResult::Queued;
}

bool RenderedCoopSession::Start(const LanJoinKey& Key, u64 Now, const Wire::CompatibilityId& Content) noexcept
{
	if (Phase != RenderedCoopState::Idle)
	{
		return false;
	}
	xr_array<u8, Wire::MaxMessageSize> Bytes;
	const auto Size = Wire::EncodeClientHello(
		{HelloSequence, {}, Content, LanAdmissionRulesFor(Content), "Co-op survivor", Key}, Bytes);
	if (!Size || Key == LanJoinKey{} || !Queue(xr_span(Bytes).first(*Size), Now))
	{
		return Fail();
	}
	Sequence = HelloSequence + 1;
	Phase = RenderedCoopState::AwaitingAssignment;
	Deadline = Now + AssignmentTimeoutMs;
	return true;
}

bool RenderedCoopSession::PumpOutput(ICoopClientPackets& Output, u64 Now) noexcept
{
	if (Phase == RenderedCoopState::Failed || Phase == RenderedCoopState::Closed || Phase == RenderedCoopState::Idle)
	{
		return false;
	}
	if ((Phase != RenderedCoopState::Active && Now >= Deadline) ||
		Control.SubmitNext(Now, [&](xr_span<const u8> Packet) noexcept { return Output.SendControl(Packet); }) == ReliableSendResult::CloseRequired)
	{
		return Fail();
	}
	return true;
}

bool RenderedCoopSession::Receive(xr_span<const u8> Packet, u64 Now) noexcept
{
	if (Phase == RenderedCoopState::Failed || Phase == RenderedCoopState::Closed || Phase == RenderedCoopState::Idle)
	{
		return true;
	}
	const auto Envelope = Wire::DecodeEnvelope(Packet);
	if (!Envelope)
	{
		return true;
	}
	const auto& Header = Envelope->Header;
	if (Phase == RenderedCoopState::AwaitingAssignment)
	{
		if (Header.Type == Wire::MessageType::CoopMapAssignment && !Control.Inspect(Now).PendingCount)
		{
			return StageAssignment(Packet, Now) || Fail();
		}
		const auto Reject = Wire::DecodeAdmissionReject(Packet);
		if (Reject && Reject->MessageSequence == HelloSequence)
		{
			RejectedByHost = Reject->Reason;
			return Fail();
		}
		return true;
	}
	if (HasPendingMap())
	{
		return true;
	}
	if (Phase == RenderedCoopState::Active && Header.Type == Wire::MessageType::CoopMapAssignment)
	{
		(void)StageAssignment(Packet, Now);
		return true;
	}
	const JoinIdentity Sender{Header.ServerSession, Header.WorldEpoch, Header.ConnectionEpoch};
	if (Sender != Target.Peer)
	{
		return true;
	}
	switch (Header.Type)
	{
	case Wire::MessageType::BaselineBegin:
	case Wire::MessageType::BaselineChunk:
	case Wire::MessageType::BaselineEnd:
		return Phase != RenderedCoopState::Synchronizing || Control.Inspect(Now).PendingCount ||
			HandleBaseline(Header.Type, Packet) || Fail();
	case Wire::MessageType::ServerJoinBarrier:
	case Wire::MessageType::CombatantBarrierChunk:
		return Phase != RenderedCoopState::Synchronizing || HandleBarrier(Header.Type, Packet, Now) || Fail();
	case Wire::MessageType::CatchUpStateEvent:
		return HandleEvent(Packet) || Fail();
	case Wire::MessageType::CoopControlReady:
		return Phase != RenderedCoopState::AwaitingConfirmation || Control.Inspect(Now).PendingCount ||
			HandleConfirmation(Packet) || Fail();
	case Wire::MessageType::SnapshotBatch:
		if (Phase == RenderedCoopState::Active)
		{
			if (const auto Batch = Wire::CombatantSnapshotBatch::Decode(Packet))
			{
				const auto Result = Snapshots->Receive(*Batch, *CatchUp, *Replicas, *this);
				if (Result && Result->Retry == SnapshotRetryStatus::RepairRequired)
				{
					return Fail();
				}
			}
		}
		break;
	case Wire::MessageType::ViewCues:
		if (Phase == RenderedCoopState::Active)
		{
			if (const auto Felt = Wire::DecodeViewCues(Packet); Felt && Felt->Body == Target.Body)
			{
				World.PresentViewCues(Felt->Body, Felt->Cues);
			}
		}
		break;
	case Wire::MessageType::CoopPlayerHealth:
		if (const auto Sample = Wire::DecodeCoopPlayerHealth(Packet); Sample &&
			IsCurrentOwnerSample(Sample->Body, Sample->Tick) && (!Health || IsSequenceNewer(Sample->Tick, Health->Tick)))
		{
			Health = *Sample;
		}
		break;
	case Wire::MessageType::CoopPlayerConditions:
		if (const auto Sample = Wire::DecodeCoopPlayerConditions(Packet); Sample &&
			IsCurrentOwnerSample(Sample->Body, Sample->Tick) && (!Conditions || IsSequenceNewer(Sample->Tick, Conditions->Tick)))
		{
			Conditions = *Sample;
		}
		break;
	case Wire::MessageType::CoopPlayerEquipment:
		if (const auto Sample = Wire::DecodeCoopPlayerEquipment(Packet); Sample &&
			IsCurrentOwnerSample(Sample->Body, Sample->Tick) && (!Equipment || IsSequenceNewer(Sample->Tick, Equipment->Tick)))
		{
			Equipment = *Sample;
		}
		break;
	case Wire::MessageType::CoopOwnerInventory:
		if (OwnBodyIsCurrent())
		{
			if (const auto Page = Wire::DecodeOwnerInventoryPage(Packet); Page && Page->Body == Target.Body)
			{
				Inventory.Receive(*Page);
			}
		}
		break;
	default:
		break;
	}
	return true;
}

bool RenderedCoopSession::OwnBodyIsCurrent() const noexcept
{
	return Phase == RenderedCoopState::Active &&
		Replicas->Classify(Replicas->GetWorldIdentity(), LocalParticipant, Target.Body) == ReplicaBodyState::Current;
}

bool RenderedCoopSession::IsCurrentOwnerSample(EntityRef Body, u32 Tick) const noexcept
{
	return Body == Target.Body && OwnBodyIsCurrent() && IsSequenceCurrentOrNewer(Tick, SelectedBarrier->SnapshotTick);
}

std::optional<f32> RenderedCoopSession::OwnHealth() const noexcept
{
	return Health && OwnBodyIsCurrent() ? std::optional(Health->Value) : std::nullopt;
}

std::optional<SurvivorConditions> RenderedCoopSession::OwnConditions() const noexcept
{
	return Conditions && OwnBodyIsCurrent() ? std::optional(Conditions->Value) : std::nullopt;
}

std::optional<SurvivorEquipment> RenderedCoopSession::OwnEquipment() const noexcept
{
	return Equipment && OwnBodyIsCurrent() ? std::optional(Equipment->Value) : std::nullopt;
}

const OwnerInventoryRevision* RenderedCoopSession::OwnInventory() const noexcept
{
	return OwnBodyIsCurrent() ? Inventory.Current() : nullptr;
}

bool RenderedCoopSession::StageAssignment(xr_span<const u8> Packet, u64 Now) noexcept
{
	const auto Admission = DecodeLanMapAssignment(Packet);
	if (!Admission || !IsCoopSurvivorProfile(Admission->Grant.Survivor.Profile))
	{
		return false;
	}
	const auto& Grant = Admission->Grant;
	if (Phase == RenderedCoopState::AwaitingAssignment
		? Grant.MessageSequence != HelloSequence
		: Grant.Survivor != Survivor || !IsSequenceNewer(Grant.ConnectionEpoch, Target.Peer.ConnectionEpoch) ||
			Grant.Lease.Generation <= Target.Lease.Generation)
	{
		return false;
	}
	std::ranges::copy(Packet, PendingMapBytes.begin());
	PendingMapSize = Packet.size();
	Phase = RenderedCoopState::LoadingMap;
	Deadline = Now + SynchronizationTimeoutMs;
	return true;
}

bool RenderedCoopSession::LoadPendingMap(u64 Now) noexcept
{
	if (!HasPendingMap())
	{
		return false;
	}
	if (Now >= Deadline)
	{
		return Fail();
	}
	const auto Admission = DecodeLanMapAssignment(xr_span(PendingMapBytes).first(PendingMapSize));
	if (!Admission)
	{
		return Fail();
	}
	PendingMapSize = 0;
	ReleaseMap();
	try
	{
		Retirement = std::make_unique<RetiredCombatantGenerations>();
	}
	catch (...)
	{
		return Fail();
	}
	Survivor = Admission->Grant.Survivor;
	Target = {Admission->Peer(), Admission->Grant.Lease, Admission->Body};
	LocalParticipant = {static_cast<u32>(Survivor.Profile)};
	Replicas.emplace(Survivor.World, *Retirement);
	Snapshots.emplace();
	MapOpen = World.OpenMap(*Admission);
	if (!MapOpen)
	{
		return Fail();
	}
	xr_array<u8, Wire::MaxMessageSize> Bytes;
	const auto Size = Wire::EncodeClientMapLoaded({Target.Peer, Sequence++}, Bytes);
	Phase = RenderedCoopState::Synchronizing;
	Deadline = Now + SynchronizationTimeoutMs;
	return (Size && Queue(xr_span(Bytes).first(*Size), Now)) || Fail();
}

bool RenderedCoopSession::HandleBaseline(Wire::MessageType Type, xr_span<const u8> Packet) noexcept
{
	if (CatchUp)
	{
		return true;
	}
	if (Type == Wire::MessageType::BaselineBegin)
	{
		const auto Begin = Wire::DecodeBaselineBegin(Packet);
		if (!Begin || !Begin->Manifest.BaselineId)
		{
			return false;
		}
		if (!BaselineStage)
		{
			auto Reserve = Budget.TryReserve(BaselineBytes.size());
			if (!Reserve)
			{
				return false;
			}
			BaselineStage.emplace(Target.Peer, BaselineBytes, std::move(*Reserve));
		}
		if (!BaselineStage->Begin(*Begin))
		{
			return false;
		}
		Boundary = Begin->Manifest.GetBoundary();
		return true;
	}
	if (!BaselineStage || !Boundary)
	{
		return false;
	}
	if (Type == Wire::MessageType::BaselineChunk)
	{
		const auto Chunk = Wire::DecodeBaselineChunk(Packet);
		return Chunk && BaselineStage->AddChunk(*Chunk).has_value();
	}
	const auto End = Wire::DecodeBaselineEnd(Packet);
	if (!End)
	{
		return false;
	}
	const auto Staged = BaselineStage->Finish(*End);
	if (!Staged)
	{
		return false;
	}
	const auto Baseline = CombatantBaseline::Decode(*Staged, Target.Peer, *Boundary);
	if (!Baseline)
	{
		return false;
	}
	CatchUp.emplace(Target.Peer, *Boundary);
	const bool Imported = ImportCombatantBaseline(*Baseline, *CatchUp, *Replicas, *this).has_value();
	BaselineStage.reset();
	return Imported;
}

bool RenderedCoopSession::HandleBarrier(Wire::MessageType Type, xr_span<const u8> Packet, u64 Now) noexcept
{
	if (!CatchUp)
	{
		return false;
	}
	if (Type == Wire::MessageType::ServerJoinBarrier)
	{
		const auto Barrier = Wire::DecodeServerJoinBarrier(Packet);
		if (!Barrier || !Barrier->Barrier.BarrierId || !CatchUp->DeclareBarrier(Barrier->Identity, Barrier->Barrier))
		{
			return false;
		}
		if (!BarrierStage)
		{
			auto Reserve = Budget.TryReserve(BarrierBytes.size());
			if (!Reserve)
			{
				return false;
			}
			BarrierStage.emplace(Target.Peer, Barrier->Barrier, BarrierBytes, std::move(*Reserve));
		}
		SelectedBarrier = Barrier->Barrier;
		return true;
	}
	const auto Chunk = Wire::DecodeCombatantBarrierChunk(Packet);
	if (!BarrierStage || !Chunk || !BarrierStage->AddChunk(*Chunk))
	{
		return false;
	}
	const auto Captured = BarrierStage->Finish();
	if (!Captured)
	{
		const auto* Error = std::get_if<BaselineStagingError>(&Captured.error());
		return Error && *Error == BaselineStagingError::Incomplete;
	}
	const auto Ack = ApplyCombatantBarrier(*Captured, Sequence++, *CatchUp, *Replicas, *this);
	BarrierStage.reset();
	if (!Ack)
	{
		return false;
	}
	xr_array<u8, Wire::MaxMessageSize> Bytes;
	const auto Size = Wire::EncodeReadyAcknowledgement(*Ack, Bytes);
	Phase = RenderedCoopState::AwaitingConfirmation;
	return Size && Queue(xr_span(Bytes).first(*Size), Now);
}

bool RenderedCoopSession::HandleEvent(xr_span<const u8> Packet) noexcept
{
	if (!CatchUp || !Boundary)
	{
		return false;
	}
	CatchUpEvent Event;
	if (const auto Combatant = DecodeCatchUpCombatant(Packet))
	{
		Event = {Combatant->Identity, Combatant->BaselineId, Combatant->StateEventSequence, Packet};
	}
	else if (const auto Retire = Wire::DecodeCatchUpRemoval(Packet))
	{
		Event = Retire->AsEvent();
	}
	else
	{
		return false;
	}
	const auto Watermark = CatchUp->GetAppliedWatermark();
	if (Event.BaselineId != Boundary->BaselineId || (Watermark && IsSequenceCurrentOrNewer(*Watermark, Event.Sequence)))
	{
		return true;
	}
	return CatchUp->ApplyEvent(Event, *this) &&
		Snapshots->RetryPending(*CatchUp, *Replicas, *this) != SnapshotRetryStatus::RepairRequired;
}

bool RenderedCoopSession::HandleConfirmation(xr_span<const u8> Packet) noexcept
{
	const auto Ready = DecodeCoopControlReady(Packet);
	if (!Ready || Ready->Barrier != SelectedBarrier || Ready->Barrier != CatchUp->GetAppliedBarrier())
	{
		return true;
	}
	if (!World.EnableControls(Target, Ready->Barrier, *CatchUp))
	{
		return false;
	}
	Phase = RenderedCoopState::Active;
	return true;
}

bool RenderedCoopSession::SendInput(ICoopClientPackets& Output, const CapturedActorInput& Input) noexcept
{
	if (Input.Assignment != Target || !OwnBodyIsCurrent())
	{
		return true;
	}
	xr_array<u8, Wire::MaxMessageSize> Bytes;
	const auto Size = Wire::EncodePlayerInput({Target.Peer, Sequence++, Target.Body}, xr_span(&Input.Command, 1), {}, Bytes);
	if (!Size || Output.SendCommand(xr_span(Bytes).first(*Size)) == ReliableSendAttempt::Failed)
	{
		return Fail();
	}
	return true;
}

bool RenderedCoopSession::HasControlledActor(xr_span<const Wire::CombatantSnapshot> Records) const noexcept
{
	return std::ranges::any_of(Records, [&](const Wire::CombatantSnapshot& Record) {
		const auto* Human = std::get_if<Wire::HumanCombatantSnapshot>(&Record);
		return Human && Human->State.Body == Target.Body && Human->State.Participant == LocalParticipant;
	});
}

bool RenderedCoopSession::ApplyBaseline(const CombatantBaseline& Baseline) noexcept
{
	return HasControlledActor(Baseline.GetRecords()) && World.ApplyRoster(Baseline.GetRecords(), true);
}

bool RenderedCoopSession::ApplyBarrier(const CombatantBarrierSnapshot& Snapshot) noexcept
{
	return HasControlledActor(Snapshot.GetRecords()) && World.ApplyRoster(Snapshot.GetRecords(), false);
}

bool RenderedCoopSession::ApplyEvent(const CatchUpEvent& Event) noexcept
{
	const auto Identity = Replicas->GetWorldIdentity();
	if (const auto Combatant = DecodeCatchUpCombatant(Event.Bytes))
	{
		const auto& State = Wire::GetPublicCombatantState(Combatant->Snapshot);
		if (Combatant->Change != CatchUpCombatantChange::Spawn)
		{
			const auto PreviousEvent = Event.Sequence - 1;
			const Wire::SnapshotBatchHeader Header{Combatant->Identity, Combatant->MessageSequence, Combatant->ServerTick,
				Combatant->ServerTick, 0, PreviousEvent};
			return State.Participant == CoopNpcParticipant(State.Body.ObjectId) &&
				Replicas->ApplyLiveSnapshot(Target.Peer, CatchUp->GetAppliedWatermark(),
					{Combatant->Identity, State.Participant, State.Body, Combatant->ServerTick, PreviousEvent},
					[&]() noexcept { return World.ApplyPose(Header, Combatant->Snapshot); }).has_value();
		}
		if (Replicas->Classify(Identity, State.Participant, State.Body) != ReplicaBodyState::Unknown || !World.Spawn(Combatant->Snapshot))
		{
			return false;
		}
		if (!Replicas->RegisterBody(Identity, State.Participant, State.Body, Combatant->ServerTick))
		{
			(void)World.Retire(State.Body);
			return false;
		}
		return true;
	}
	const auto EventRecord = Wire::DecodeCatchUpRemoval(Event.Bytes);
	if (!EventRecord)
	{
		return false;
	}
	const auto& Retire = EventRecord->GetMessage();
	if ((Retire.VisibilityOnly && Retire.Participant != CoopNpcParticipant(Retire.Body.ObjectId)) ||
		Replicas->Classify(Identity, Retire.Participant, Retire.Body) != ReplicaBodyState::Current || !World.Retire(Retire.Body))
	{
		return false;
	}
	return Retire.VisibilityOnly ? Replicas->Hide(Identity, Retire.Participant, Retire.Body) :
		Replicas->Despawn(Identity, Retire.Participant, Retire.Body);
}

bool RenderedCoopSession::ApplySnapshot(const Wire::SnapshotBatchHeader& Header, const Wire::HumanCombatantSnapshot& Snapshot) noexcept
{
	return World.ApplyPose(Header, Snapshot);
}

bool RenderedCoopSession::ApplySnapshot(const Wire::SnapshotBatchHeader& Header, const Wire::StalkerCombatantSnapshot& Snapshot) noexcept
{
	return World.ApplyPose(Header, Snapshot);
}

bool RenderedCoopSession::ApplySnapshot(const Wire::SnapshotBatchHeader& Header, const Wire::MutantCombatantSnapshot& Snapshot) noexcept
{
	return World.ApplyPose(Header, Snapshot);
}

void RenderedCoopSession::ReleaseMap() noexcept
{
	if (MapOpen)
	{
		MapOpen = false;
		World.CloseMap();
	}
	BaselineStage.reset();
	BarrierStage.reset();
	CatchUp.reset();
	Snapshots.reset();
	Replicas.reset();
	Retirement.reset();
	Boundary.reset();
	SelectedBarrier.reset();
	Health.reset();
	Conditions.reset();
	Equipment.reset();
	Inventory.Reset();
}

void RenderedCoopSession::Close() noexcept
{
	PendingMapSize = 0;
	ReleaseMap();
	Phase = RenderedCoopState::Closed;
}

bool RenderedCoopSession::Fail() noexcept
{
	// The owner releases the map outside the packet callback.
	Phase = RenderedCoopState::Failed;
	return false;
}
}
