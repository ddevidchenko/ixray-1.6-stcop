#include "CoopWorkerIpc.h"
#include "CoopWorkerEndpoint.h"
#include "SerialSequence.h"
#include "WireEndian.h"

#include <algorithm>
#include <limits>

namespace Multiplayer::Coop::Ipc
{
namespace
{
using Wire::Detail::ReadLittleEndian;
using Wire::Detail::WriteLittleEndian;

constexpr xr_array<u8, 4> Signature{'C', 'M', 'W', 2};
constexpr u8 CommandKind = 1;
constexpr u8 ReplyKind = 2;
constexpr u8 BodyDetail = 1;

u8 OperationCode(WorkerOperation Operation) noexcept
{
	switch (Operation)
	{
	case WorkerOperation::Prepare: return 1;
	case WorkerOperation::Fence: return 2;
	case WorkerOperation::Activate: return 3;
	}
	return 0;
}

std::optional<WorkerOperation> ReadOperation(u8 Code) noexcept
{
	switch (Code)
	{
	case 1: return WorkerOperation::Prepare;
	case 2: return WorkerOperation::Fence;
	case 3: return WorkerOperation::Activate;
	default: return {};
	}
}

bool ValidCommand(const WorkerCommand& Command) noexcept
{
	if (!Command.Subject.IsBound() || !Command.Lease.Worker.Incarnation || !Command.Lease.Generation)
	{
		return false;
	}
	switch (Command.Operation)
	{
	case WorkerOperation::Prepare: return Command.Transfer && Command.Arrival && !Command.Snapshot;
	case WorkerOperation::Fence: return Command.Transfer && !Command.Arrival && !Command.Snapshot;
	case WorkerOperation::Activate: return Command.Snapshot && (Command.Transfer || !Command.Arrival);
	}
	return false;
}

Frame Encode(const WorkerCommand& Command, u8 Kind, bool Accepted, u64 FrozenSnapshot, u16 PayloadSize) noexcept
{
	Frame Bytes{Signature[0], Signature[1], Signature[2], Signature[3], Kind, OperationCode(Command.Operation), u8(Accepted)};
	const auto Packet = xr_span(Bytes);
	WriteLittleEndian(Packet.subspan<8, 8>(), Command.Subject.World.ServerSession);
	WriteLittleEndian(Packet.subspan<16, 4>(), Command.Subject.World.WorldEpoch);
	WriteLittleEndian(Packet.subspan<20, 8>(), Command.Subject.Profile);
	WriteLittleEndian(Packet.subspan<28, 4>(), Command.Subject.Life);
	WriteLittleEndian(Packet.subspan<32, 8>(), Command.Transfer);
	WriteLittleEndian(Packet.subspan<40, 4>(), Command.Lease.Worker.Map);
	WriteLittleEndian(Packet.subspan<44, 8>(), Command.Lease.Worker.Incarnation);
	WriteLittleEndian(Packet.subspan<52, 8>(), Command.Lease.Generation);
	WriteLittleEndian(Packet.subspan<60, 4>(), Command.Arrival);
	WriteLittleEndian(Packet.subspan<64, 8>(), Command.Snapshot);
	WriteLittleEndian(Packet.subspan<72, 8>(), FrozenSnapshot);
	WriteLittleEndian(Packet.subspan<80, 2>(), PayloadSize);
	return Bytes;
}

std::optional<WorkerReply> Decode(xr_span<const u8> Bytes, u8 Kind) noexcept
{
	if (Bytes.size() != FrameSize || Bytes[0] != Signature[0] || Bytes[1] != Signature[1] ||
		Bytes[2] != Signature[2] || Bytes[3] != Signature[3] || Bytes[4] != Kind || Bytes[6] > 1 || Bytes[7] > BodyDetail)
	{
		return {};
	}
	const auto Operation = ReadOperation(Bytes[5]);
	if (!Operation)
	{
		return {};
	}
	const WorkerCommand Command{
		{{ReadLittleEndian<u64>(Bytes.subspan<8, 8>()), ReadLittleEndian<u32>(Bytes.subspan<16, 4>())},
			ReadLittleEndian<u64>(Bytes.subspan<20, 8>()), ReadLittleEndian<u32>(Bytes.subspan<28, 4>())},
		ReadLittleEndian<u64>(Bytes.subspan<32, 8>()), *Operation,
		{{ReadLittleEndian<u32>(Bytes.subspan<40, 4>()), ReadLittleEndian<u64>(Bytes.subspan<44, 8>())},
			ReadLittleEndian<u64>(Bytes.subspan<52, 8>())},
		ReadLittleEndian<u32>(Bytes.subspan<60, 4>()), ReadLittleEndian<u64>(Bytes.subspan<64, 8>())
	};
	const auto Size = ReadLittleEndian<u16>(Bytes.subspan<80, 2>());
	const auto PayloadOperation = Kind == CommandKind ? WorkerOperation::Activate : WorkerOperation::Fence;
	if (!ValidCommand(Command) || Size > MaxSnapshotPayload || (Size && *Operation != PayloadOperation))
	{
		return {};
	}
	const auto Detail = ReadLittleEndian<u64>(Bytes.subspan<72, 8>());
	if (!Bytes[7])
	{
		return WorkerReply{Command, Bytes[6] != 0, Detail};
	}
	const EntityRef Body{static_cast<u16>(Detail), static_cast<u32>(Detail >> 16), Command.Subject.Life};
	if (Kind != ReplyKind || *Operation != WorkerOperation::Activate || !Bytes[6] || (Detail >> 48) || !Body.IsAssigned())
	{
		return {};
	}
	return WorkerReply{Command, true, 0, Body};
}
}

Frame EncodeCommand(const WorkerCommand& Command, u16 PayloadSize) noexcept
{
	return Encode(Command, CommandKind, false, 0, PayloadSize);
}

Frame EncodeReply(const WorkerReply& Reply, u16 PayloadSize) noexcept
{
	if (!Reply.Body)
	{
		return Encode(Reply.Command, ReplyKind, Reply.Accepted, Reply.FrozenSnapshot, PayloadSize);
	}
	if (Reply.Body->LifeId != Reply.Command.Subject.Life || Reply.FrozenSnapshot)
	{
		return {};
	}
	const u64 Detail = static_cast<u64>(Reply.Body->Generation) << 16 | Reply.Body->ObjectId;
	auto Bytes = Encode(Reply.Command, ReplyKind, Reply.Accepted, Detail, PayloadSize);
	Bytes[7] = BodyDetail;
	return Bytes;
}

u16 SnapshotSize(const Frame& Packet) noexcept
{
	return ReadLittleEndian<u16>(xr_span(Packet).subspan<80, 2>());
}

std::optional<WorkerCommand> DecodeCommand(xr_span<const u8> Bytes) noexcept
{
	const auto Packet = Decode(Bytes, CommandKind);
	if (!Packet || Packet->Accepted || Packet->FrozenSnapshot)
	{
		return {};
	}
	return Packet->Command;
}

std::optional<WorkerReply> DecodeReply(xr_span<const u8> Bytes) noexcept
{
	const auto Packet = Decode(Bytes, ReplyKind);
	if (!Packet)
	{
		return {};
	}
	if (Packet->Command.Operation == WorkerOperation::Fence)
	{
		const bool Framed = Packet->Accepted ? Packet->FrozenSnapshot != 0 :
			!Packet->FrozenSnapshot && !ReadLittleEndian<u16>(Bytes.subspan<80, 2>());
		return Framed ? Packet : std::nullopt;
	}
	if (Packet->FrozenSnapshot || (!Packet->Accepted && Packet->Command.Operation != WorkerOperation::Prepare))
	{
		return {};
	}
	return Packet;
}

bool ReceiveReply(MapTransfer& Transfer, MapWorker Worker, xr_span<const u8> Bytes) noexcept
{
	const auto Reply = DecodeReply(Bytes);
	// A header-only receipt cannot acknowledge a fence that still has bytes in flight.
	return Reply && ReadLittleEndian<u16>(Bytes.subspan<80, 2>()) == 0 &&
		Reply->Command.Lease.Worker == Worker && Transfer.AcceptReply(*Reply);
}

std::optional<WorkerEndpoint::Response> WorkerEndpoint::Apply(const WorkerCommand& Command, u32 ArrivalNodes,
	xr_span<const u8> Payload, IWorkerSurvivors* Backend) noexcept
{
	const bool NeedsPayload = Backend && Command.Operation == WorkerOperation::Activate;
	if (Command.Lease.Worker != Identity || (World && *World != Command.Subject.World) || NeedsPayload != !Payload.empty())
	{
		return {};
	}

	const auto Reject = [&]() -> std::optional<Response> {
		if (Command.Operation == WorkerOperation::Prepare)
		{
			return Response{{Command, false, 0}, {}};
		}
		return {};
	};
	if (Command.Arrival > ArrivalNodes)
	{
		return Reject();
	}

	std::optional<Resident>* Free = nullptr;
	Resident* Current = nullptr;
	for (auto& Slot : Residents)
	{
		if (Slot && Slot->Subject == Command.Subject)
		{
			Current = &*Slot;
			break;
		}
		if (!Slot && !Free)
		{
			Free = &Slot;
		}
	}
	const bool New = !Current;
	if (New)
	{
		if (!Free || Command.Operation == WorkerOperation::Fence)
		{
			return Reject();
		}
		Current = &Free->emplace(Command.Subject, Identity);
	}

	u64 Frozen = 0;
	if (Command.Operation == WorkerOperation::Fence)
	{
		Frozen = Backend
			? (Current->Checkpoint < std::numeric_limits<u64>::max() ? Current->Checkpoint + 1 : 0)
			: Current->Checkpoint;
	}
	const auto Planned = Current->Authority.Preview(Command, Frozen);
	if (!Planned)
	{
		if (New)
		{
			Free->reset();
		}
		return Reject();
	}

	if (Backend && Command.Operation == WorkerOperation::Activate)
	{
		if (Planned->LeaseChanged)
		{
			if (!Backend->Restore(Command, Payload))
			{
				return {};
			}
			Current->Activation.assign(Payload.begin(), Payload.end());
			Current->Body = Backend->BodyFor(Command);
		}
		else if (!std::ranges::equal(Current->Activation, Payload))
		{
			return {};
		}
	}
	if (Backend && Command.Operation == WorkerOperation::Fence && Planned->LeaseChanged)
	{
		if (!Backend->CanFence(Command))
		{
			return Response{{Command, false, 0}, {}};
		}
		auto Bytes = Backend->CaptureAndRemove(Command);
		if (!Bytes || Bytes->empty() || Bytes->size() > MaxSnapshotPayload)
		{
			return {};
		}
		Current->Frozen = std::move(*Bytes);
		Current->Activation.clear();
		Current->Body.reset();
	}

	auto Applied = Current->Authority.Apply(Command, Frozen);
	if (!Applied)
	{
		return {};
	}
	World = Command.Subject.World;
	if (Applied->LeaseChanged)
	{
		Current->InputEpoch = 0;
	}
	if (Applied->LeaseChanged && Command.Operation == WorkerOperation::Activate)
	{
		Current->Checkpoint = Command.Snapshot;
	}
	if (Command.Operation == WorkerOperation::Activate)
	{
		Applied->Reply.Body = Current->Body;
	}
	return Response{Applied->Reply, Command.Operation == WorkerOperation::Fence ? xr_span<const u8>(Current->Frozen) : xr_span<const u8>{}};
}

GameplayReply WorkerEndpoint::ApplyGameplay(const GameplayRequest& Request, IWorkerSurvivors* Backend) noexcept
{
	const auto& Address = Request.Address;
	GameplayReply Reply{Address};
	if (Backend && World == Address.Subject.World && Address.Lease.Worker == Identity)
	{
		for (auto& Slot : Residents)
		{
			if (Slot && Slot->Subject == Address.Subject && Slot->Body == Address.Body && Slot->Authority.CanSimulate(Address.Lease))
			{
				const bool Binding = Address.Operation == GameplayOperation::BindInput;
				const bool InventoryRead = Address.Operation == GameplayOperation::ReadInventory;
				if ((!Binding || Address.ConnectionEpoch >= Slot->InputEpoch) &&
					(!InventoryRead || Address.ConnectionEpoch == Slot->InputEpoch))
				{
					Reply.Accepted = Backend->ApplyGameplay(Request, Reply);
					if (Binding && Reply.Accepted)
					{
						Slot->InputEpoch = Address.ConnectionEpoch;
					}
				}
				break;
			}
		}
	}
	return Reply;
}

void WorkerEndpoint::ApplyMapActions(MapGameplayKey Key, MapActionBatch Batch, IWorkerSurvivors& Backend) noexcept
{
	const auto IsBound = [&](const MapActor& Actor, u32 Epoch) {
		const TransferSubject Subject{Key.World, Actor.Profile, Actor.Body.LifeId};
		const MapLease Lease{Key.Worker, Actor.LeaseGeneration};
		return std::ranges::any_of(Residents, [&](const auto& Slot) {
			return Slot && Slot->Subject == Subject && Slot->Body == Actor.Body && Slot->InputEpoch == Epoch &&
				Slot->Authority.CanSimulate(Lease);
		});
	};
	// A receipt can clear a demand before a retry in the same exchange re-arms it.
	for (const auto& Receipt : Batch.Receipts)
	{
		if (IsBound(Receipt.Actor, Receipt.ConnectionEpoch))
		{
			const auto Head = Backend.PeekActionResult(Receipt.Actor, Receipt.ConnectionEpoch);
			if (Head && Head->Body == Receipt.Actor.Body && Head->ConnectionEpoch == Receipt.ConnectionEpoch &&
				Head->DemandId == Receipt.DemandId)
			{
				Backend.ConfirmActionResult(Receipt.Actor, *Head);
			}
		}
	}
	for (const auto& Input : Batch.Inputs)
	{
		if (IsBound(Input.Actor, Input.ConnectionEpoch))
		{
			Backend.StageAction(Input);
		}
	}
}

u16 WorkerEndpoint::StageMapInputs(MapGameplayKey Key, xr_span<const MapGameplayInput> Inputs, IWorkerSurvivors& Backend) noexcept
{
	u16 Staged = 0;
	for (std::size_t Index = 0; Index < Inputs.size(); ++Index)
	{
		const auto& [Actor, ConnectionEpoch, Command] = Inputs[Index];
		const GameplayAddress Address{
			{Key.World, Actor.Profile, Actor.Body.LifeId}, {Key.Worker, Actor.LeaseGeneration},
			Actor.Body, ConnectionEpoch, Key.RequestId, GameplayOperation::SubmitInput
		};
		if (ApplyGameplay({Address, Command}, &Backend).Accepted)
		{
			Staged |= static_cast<u16>(1u << Index);
		}
	}
	return Staged;
}

std::optional<MapGameplayReply> WorkerEndpoint::CaptureMap(const PendingMapCapture& Pending, u32 Tick, IWorkerSurvivors& Backend) noexcept
{
	if (!IsSequenceNewer(Tick, Pending.StagedAt))
	{
		return {};
	}
	MapGameplayReply Reply{Pending.Key, MapGameplayCapture{Tick, Pending.StagedInputs}};
	const auto Stalkers = Backend.ReadPublicStalkers(Tick);
	const auto Mutants = Backend.ReadPublicMutants(Tick);
	if (!FitsWorkerNpcRoster(Stalkers.size(), Mutants.size()))
	{
		return {};
	}
	std::ranges::copy(Stalkers, Reply.Capture->PublicStalkers.begin());
	Reply.Capture->StalkerCount = static_cast<u8>(Stalkers.size());
	std::ranges::copy(Mutants, Reply.Capture->PublicMutants.begin());
	Reply.Capture->MutantCount = static_cast<u8>(Mutants.size());
	for (const auto& Slot : Residents)
	{
		if (!Slot || !Slot->Body)
		{
			continue;
		}
		const auto Lease = Slot->Authority.ActiveLease();
		if (!Lease)
		{
			return {};
		}
		const GameplayAddress Address{Slot->Subject, *Lease, *Slot->Body, 0, Pending.Key.RequestId, GameplayOperation::ReadActor};
		GameplayReply Sample{Address};
		if (!Backend.ApplyGameplay({Address}, Sample) || !Sample.Snapshot || Sample.Snapshot->Tick != Tick)
		{
			return {};
		}
		const auto Portal = Sample.Snapshot->Alive ? Backend.TakePortalEntry(Address) : std::nullopt;
		const MapActor Actor{Slot->Subject.Profile, Lease->Generation, *Slot->Body};
		auto Head = Slot->InputEpoch ? Backend.PeekActionResult(Actor, Slot->InputEpoch) : std::nullopt;
		if (Head && (Head->Body != Actor.Body || Head->ConnectionEpoch != Slot->InputEpoch))
		{
			Head.reset();
		}
		Reply.Capture->Roster[Reply.Capture->Count++] = {Actor, *Sample.Snapshot, Portal, Head, Backend.TakeViewCues(Address)};
	}
	return Reply;
}

}

