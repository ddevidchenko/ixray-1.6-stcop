#pragma once

#include "CoopWorkerMapGameplay.h"

#include <algorithm>

namespace Multiplayer::Coop::Ipc
{
enum class PipeStatus { Idle, Data, Closed, Error };

struct PipeRead
{
	PipeStatus Status;
	std::size_t Count = 0;
};

enum class WorkerPoll { Waiting, Replied, Closed, Failed };

// A worker can finish its tick even if the coordinator has stopped reading.
class WorkerReplyBuffer
{
public:
	[[nodiscard]] bool HasReply() const noexcept { return Size != 0; }

	[[nodiscard]] bool Queue(const Frame& Header, xr_span<const u8> Payload) noexcept
	{
		if (HasReply() || Payload.size() > MaxSnapshotPayload)
		{
			return false;
		}
		std::ranges::copy(Header, Bytes.begin());
		std::ranges::copy(Payload, Bytes.begin() + FrameSize);
		Size = FrameSize + Payload.size();
		return true;
	}

	template <class WriteSome>
	[[nodiscard]] WorkerPoll Flush(WriteSome Write) noexcept
	{
		const auto Remaining = xr_span<const u8>(Bytes).first(Size).subspan(Sent);
		const auto Result = Write(Remaining);
		if (Result.Status == PipeStatus::Idle && !Result.Count)
		{
			return WorkerPoll::Waiting;
		}
		if (Result.Status != PipeStatus::Data || !Result.Count || Result.Count > Remaining.size())
		{
			return WorkerPoll::Failed;
		}
		Sent += Result.Count;
		if (Sent < Size)
		{
			return WorkerPoll::Waiting;
		}
		Sent = 0;
		Size = 0;
		return WorkerPoll::Replied;
	}

private:
	xr_array<u8, FrameSize + MaxSnapshotPayload> Bytes;
	std::size_t Size = 0;
	std::size_t Sent = 0;
};

class IWorkerSurvivors
{
public:
	virtual ~IWorkerSurvivors() = default;
	// Complete both operations on the map authority lane before the endpoint sends the reply.
	virtual bool Restore(const WorkerCommand& Command, xr_span<const u8> Payload) noexcept = 0;
	// A declined fence must leave the actor and its inventory untouched.
	virtual bool CanFence(const WorkerCommand&) noexcept { return true; }
	virtual std::optional<SnapshotPayload> CaptureAndRemove(const WorkerCommand& Command) noexcept = 0;
	virtual std::optional<EntityRef> BodyFor(const WorkerCommand&) noexcept { return {}; }
	virtual std::optional<u32> CompletedGameplayTick() const noexcept { return {}; }
	// Both public NPC views for this completed tick remain readable until the next worker poll.
	virtual xr_span<const Wire::StalkerCombatantSnapshot> ReadPublicStalkers(u32) const noexcept { return {}; }
	virtual xr_span<const Wire::MutantCombatantSnapshot> ReadPublicMutants(u32) const noexcept { return {}; }
	virtual bool ApplyGameplay(const GameplayRequest&, GameplayReply&) noexcept { return false; }
	virtual std::optional<PortalName> TakePortalEntry(const GameplayAddress&) noexcept { return {}; }
	// Take the view cues the survivor felt since the last map capture, alive or dead.
	virtual ViewCues TakeViewCues(const GameplayAddress&) noexcept { return {}; }
	// Called on the map authority lane for the active input binding.
	virtual void StageAction(const MapActionInput&) noexcept {}
	// Expose the oldest unconfirmed demand from completed ticks.
	virtual std::optional<ActionResultSubmission> PeekActionResult(const MapActor&, u32) noexcept { return {}; }
	virtual void ConfirmActionResult(const MapActor&, const ActionResultSubmission&) noexcept {}
};

class WorkerEndpoint
{
public:
	explicit WorkerEndpoint(MapWorker Identity) noexcept : Identity(Identity) {}

	template <class ReadSome, class WriteFrame>
	[[nodiscard]] WorkerPoll Poll(u32 ArrivalNodes, ReadSome Read, WriteFrame Write, IWorkerSurvivors& Backend) noexcept
	{
		return PollImpl(ArrivalNodes, Read, Write, &Backend);
	}

	template <class ReadSome, class WriteFrame>
	[[nodiscard]] WorkerPoll Poll(u32 ArrivalNodes, ReadSome Read, WriteFrame Write) noexcept
	{
		return PollImpl(ArrivalNodes, Read, [&](const Frame& Reply, xr_span<const u8>) { return Write(Reply); }, nullptr);
	}

private:
	struct Resident
	{
		Resident(TransferSubject Subject, MapWorker Identity) noexcept : Subject(Subject), Authority(Subject, Identity) {}

		TransferSubject Subject;
		WorkerAuthority Authority;
		u64 Checkpoint = 0;
		std::optional<EntityRef> Body;
		u32 InputEpoch = 0;
		SnapshotPayload Activation;
		SnapshotPayload Frozen;
	};

	struct Response
	{
		WorkerReply Reply;
		xr_span<const u8> Payload;
	};

	struct PendingMapCapture
	{
		MapGameplayKey Key;
		u32 StagedAt;
		u16 StagedInputs;
	};

	template <class ReadSome>
	PipeStatus ReadSegment(xr_span<u8> Destination, ReadSome& Read) noexcept
	{
		const auto Pending = Destination.subspan(Received);
		const auto Result = Read(Pending);
		if (Result.Status == PipeStatus::Closed && !Result.Count && !Received)
		{
			return PipeStatus::Closed;
		}
		if (Result.Status == PipeStatus::Idle && !Result.Count)
		{
			return PipeStatus::Idle;
		}
		if (Result.Status != PipeStatus::Data || !Result.Count || Result.Count > Pending.size())
		{
			return PipeStatus::Error;
		}
		Received += Result.Count;
		if (Received < Destination.size())
		{
			return PipeStatus::Idle;
		}
		Received = 0;
		return PipeStatus::Data;
	}

	template <class WriteFrame>
	WorkerPoll WriteMapReply(const MapGameplayReply& Reply, WriteFrame& Write) noexcept
	{
		const auto Packet = EncodeMapGameplayReply(Reply);
		if (!Packet || !Write(Packet->Header, Packet->Payload()))
		{
			return Terminal.emplace(WorkerPoll::Failed);
		}
		return WorkerPoll::Replied;
	}

	template <class ReadSome, class WriteFrame>
	WorkerPoll ReadMapInputs(ReadSome& Read, WriteFrame& Write, IWorkerSurvivors* Backend) noexcept
	{
		const auto Request = *PendingMapRequest;
		const auto Size = MapGameplayRequestSize(Request);
		if (!Size)
		{
			return Terminal.emplace(WorkerPoll::Failed);
		}
		const auto Bytes = xr_span(MapInputs).first(*Size);
		if (!Bytes.empty())
		{
			const auto Status = ReadSegment(Bytes, Read);
			if (Status == PipeStatus::Idle)
			{
				return WorkerPoll::Waiting;
			}
			if (Status != PipeStatus::Data)
			{
				return Terminal.emplace(WorkerPoll::Failed);
			}
		}
		PendingMapRequest.reset();
		const auto Inputs = DecodeMapGameplayBatch(Request, Bytes);
		if (!Inputs)
		{
			return Terminal.emplace(WorkerPoll::Failed);
		}
		const auto Tick = Backend ? Backend->CompletedGameplayTick() : std::nullopt;
		if (!Tick || (World && *World != Request.Key.World) || Request.Key.Worker != Identity)
		{
			return WriteMapReply({Request.Key}, Write);
		}
		const auto Staged = StageMapInputs(Request.Key, xr_span(Inputs->Movement).first(Request.InputCount), *Backend);
		ApplyMapActions(Request.Key,
			{xr_span(Inputs->Actions).first(Request.ActionCount), xr_span(Inputs->Receipts).first(Request.ReceiptCount)}, *Backend);
		PendingCapture.emplace(PendingMapCapture{Request.Key, *Tick, Staged});
		return WorkerPoll::Waiting;
	}

	// Requests are fully decoded before they reach the simulation. A map reply
	// uses the next completed tick, even if the request contains zero inputs.
	template <class ReadSome, class WriteFrame>
	[[nodiscard]] WorkerPoll PollImpl(u32 ArrivalNodes, ReadSome Read, WriteFrame Write, IWorkerSurvivors* Backend) noexcept
	{
		if (Terminal)
		{
			return *Terminal;
		}
		if (PendingCapture)
		{
			const auto Tick = Backend ? Backend->CompletedGameplayTick() : std::nullopt;
			if (Tick == PendingCapture->StagedAt)
			{
				return WorkerPoll::Waiting;
			}
			const auto Reply = Tick ? CaptureMap(*PendingCapture, *Tick, *Backend) : std::nullopt;
			PendingCapture.reset();
			return Reply ? WriteMapReply(*Reply, Write) : Terminal.emplace(WorkerPoll::Failed);
		}
		if (PendingMapRequest)
		{
			return ReadMapInputs(Read, Write, Backend);
		}
		const auto Status = ReadSegment(PendingCommand ? xr_span<u8>(Payload) : xr_span<u8>(Input), Read);
		if (Status == PipeStatus::Closed && !PendingCommand)
		{
			return Terminal.emplace(WorkerPoll::Closed);
		}
		if (Status == PipeStatus::Idle)
		{
			return WorkerPoll::Waiting;
		}
		if (Status != PipeStatus::Data)
		{
			return Terminal.emplace(WorkerPoll::Failed);
		}

		if (!PendingCommand)
		{
			PendingMapRequest = DecodeMapGameplayRequest(Input);
			if (PendingMapRequest)
			{
				return ReadMapInputs(Read, Write, Backend);
			}
			if (const auto Gameplay = DecodeGameplayRequest(Input))
			{
				const auto Reply = ApplyGameplay(*Gameplay, Backend);
				if (Reply.Inventory)
				{
					auto Header = EncodeGameplayReply(Reply);
					SnapshotPayload Bytes;
					bool Encoded = false;
					if (const auto Size = GameplayReplySize(Header, Reply.Address))
					{
						try
						{
							Bytes.resize(*Size);
							Encoded = EncodeOwnerInventoryItems(*Reply.Inventory, Reply.Address.Body, Bytes);
						}
						catch (...)
						{
							Encoded = false;
						}
					}
					if (!Encoded)
					{
						Header = EncodeGameplayReply({Reply.Address});
						Bytes.clear();
					}
					if (!Write(Header, Bytes))
					{
						return Terminal.emplace(WorkerPoll::Failed);
					}
					return WorkerPoll::Replied;
				}
				const auto Payload = Reply.Snapshot ? EncodeActorSnapshot(*Reply.Snapshot) : ActorSnapshotPayload{};
				if (!Write(EncodeGameplayReply(Reply), Reply.Snapshot ? xr_span<const u8>(Payload) : xr_span<const u8>{}))
				{
					return Terminal.emplace(WorkerPoll::Failed);
				}
				return WorkerPoll::Replied;
			}
			PendingCommand = DecodeCommand(Input);
			if (!PendingCommand)
			{
				return Terminal.emplace(WorkerPoll::Failed);
			}
			const u16 Size = SnapshotSize(Input);
			if (Size)
			{
				if (!Backend)
				{
					return Terminal.emplace(WorkerPoll::Failed);
				}
				Payload.resize(Size);
				return WorkerPoll::Waiting;
			}
		}

		const auto ResultMessage = Apply(*PendingCommand, ArrivalNodes, Payload, Backend);
		PendingCommand.reset();
		Payload.clear();
		if (!ResultMessage || !Write(EncodeReply(ResultMessage->Reply, static_cast<u16>(ResultMessage->Payload.size())), ResultMessage->Payload))
		{
			return Terminal.emplace(WorkerPoll::Failed);
		}
		return WorkerPoll::Replied;
	}

	[[nodiscard]] std::optional<Response> Apply(const WorkerCommand& Command, u32 ArrivalNodes,
		xr_span<const u8> Payload, IWorkerSurvivors* Backend) noexcept;

	[[nodiscard]] GameplayReply ApplyGameplay(const GameplayRequest&, IWorkerSurvivors*) noexcept;

	void ApplyMapActions(MapGameplayKey, MapActionBatch, IWorkerSurvivors&) noexcept;
	[[nodiscard]] u16 StageMapInputs(MapGameplayKey, xr_span<const MapGameplayInput>, IWorkerSurvivors&) noexcept;
	[[nodiscard]] std::optional<MapGameplayReply> CaptureMap(const PendingMapCapture&, u32 Tick, IWorkerSurvivors&) noexcept;

	MapWorker Identity;
	std::optional<WorldIdentity> World;
	xr_array<std::optional<Resident>, MaxWorkerSurvivors> Residents;
	std::optional<WorkerPoll> Terminal;
	Frame Input{};
	std::optional<WorkerCommand> PendingCommand;
	SnapshotPayload Payload;
	std::optional<MapGameplayRequest> PendingMapRequest;
	std::optional<PendingMapCapture> PendingCapture;
	xr_array<u8, MaxMapGameplayRequestBytes> MapInputs;
	std::size_t Received = 0;
};
}
