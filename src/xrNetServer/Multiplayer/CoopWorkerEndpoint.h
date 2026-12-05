#pragma once

#include "CoopWorkerGameplay.h"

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
	virtual std::optional<SnapshotPayload> CaptureAndRemove(const WorkerCommand& Command) noexcept = 0;
	virtual std::optional<EntityRef> BodyFor(const WorkerCommand&) noexcept { return {}; }
	virtual bool ApplyGameplay(const GameplayRequest&, GameplayReply&) noexcept { return false; }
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
		SnapshotPayload Activation;
		SnapshotPayload Frozen;
	};

	struct Response
	{
		WorkerReply Reply;
		xr_span<const u8> Payload;
	};

	// Partial headers and payloads stay private until the complete message is ready.
	template <class ReadSome, class WriteFrame>
	[[nodiscard]] WorkerPoll PollImpl(u32 ArrivalNodes, ReadSome Read, WriteFrame Write, IWorkerSurvivors* Backend) noexcept
	{
		if (Terminal)
		{
			return *Terminal;
		}
		const auto Destination = PendingCommand ? xr_span<u8>(Payload) : xr_span<u8>(Input);
		auto Pending = Destination.subspan(Received);
		const auto Result = Read(Pending);
		if (Result.Status == PipeStatus::Closed && !Result.Count && !Received && !PendingCommand)
		{
			return Terminal.emplace(WorkerPoll::Closed);
		}
		if (Result.Status == PipeStatus::Idle && !Result.Count)
		{
			return WorkerPoll::Waiting;
		}
		if (Result.Status != PipeStatus::Data || !Result.Count || Result.Count > Pending.size())
		{
			return Terminal.emplace(WorkerPoll::Failed);
		}
		Received += Result.Count;
		if (Received < Destination.size())
		{
			return WorkerPoll::Waiting;
		}

		Received = 0;
		if (!PendingCommand)
		{
			if (const auto Gameplay = DecodeGameplayRequest(Input))
			{
				const auto Reply = ApplyGameplay(*Gameplay, Backend);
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

	MapWorker Identity;
	std::optional<WorldIdentity> World;
	xr_array<std::optional<Resident>, 16> Residents;
	std::optional<WorkerPoll> Terminal;
	Frame Input{};
	std::optional<WorkerCommand> PendingCommand;
	SnapshotPayload Payload;
	std::size_t Received = 0;
};
}
