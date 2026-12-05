#pragma once

#include "CoopWorkerIpc.h"

namespace Multiplayer::Coop::Ipc
{
enum class PipeStatus { Idle, Data, Closed, Error };

struct PipeRead
{
	PipeStatus Status;
	std::size_t Count = 0;
};

enum class WorkerPoll { Waiting, Replied, Closed, Failed };

class IWorkerSurvivors
{
public:
	virtual ~IWorkerSurvivors() = default;
	virtual bool Restore(const WorkerCommand& Command, xr_span<const u8> Payload) noexcept = 0;
	virtual std::optional<SnapshotPayload> CaptureAndRemove(const WorkerCommand& Command) noexcept = 0;
};

class WorkerEndpoint
{
public:
	explicit WorkerEndpoint(MapWorker Identity) noexcept : Identity(Identity) {}

	template <class ReadSome, class WriteFrame>
	[[nodiscard]] WorkerPoll Poll(u32 ArrivalNodes, ReadSome Read, WriteFrame Write, IWorkerSurvivors&) noexcept
	{
		return Poll(ArrivalNodes, Read, [&](const Frame& Reply) { return Write(Reply, xr_span<const u8>{}); });
	}

	// Poll once on the map authority lane. Partial frames are retained across polls.
	template <class ReadSome, class WriteFrame>
	[[nodiscard]] WorkerPoll Poll(u32 ArrivalNodes, ReadSome Read, WriteFrame Write) noexcept
	{
		if (Terminal)
		{
			return *Terminal;
		}
		auto Pending = xr_span(Input).subspan(Received);
		const auto Result = Read(Pending);
		if (Result.Status == PipeStatus::Closed && !Result.Count && !Received)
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
		if (Received < Input.size())
		{
			return WorkerPoll::Waiting;
		}

		Received = 0;
		const auto Command = DecodeCommand(Input);
		const auto Reply = Command ? Apply(*Command, ArrivalNodes) : std::nullopt;
		if (!Reply || !Write(EncodeReply(*Reply)))
		{
			return Terminal.emplace(WorkerPoll::Failed);
		}
		return WorkerPoll::Replied;
	}

private:
	struct Resident
	{
		Resident(TransferSubject Subject, MapWorker Identity) noexcept : Subject(Subject), Authority(Subject, Identity) {}

		TransferSubject Subject;
		WorkerAuthority Authority;
		u64 Checkpoint = 0;
	};

	[[nodiscard]] std::optional<WorkerReply> Apply(const WorkerCommand& Command, u32 ArrivalNodes) noexcept;

	MapWorker Identity;
	std::optional<WorldIdentity> World;
	xr_array<std::optional<Resident>, 16> Residents;
	std::optional<WorkerPoll> Terminal;
	Frame Input{};
	std::size_t Received = 0;
};
}
