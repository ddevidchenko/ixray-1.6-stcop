#include "CoopWorkerProcess.h"
#include "Platform/CoopWorkerStdio.h"
#include "WireEndian.h"
#include "../../../utils/ArenaNavPack/CFormReader.h"
#include "../../../utils/ArenaNavPack/WalkGrid.h"

#include <SDL3/SDL_main.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_timer.h>

#include <bit>
#include <charconv>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>

namespace
{
using namespace Multiplayer;
using namespace Multiplayer::Coop;
using namespace Multiplayer::Coop::Ipc;
namespace fs = std::filesystem;

constexpr TransferSubject Traveller{{481, 1}, 101, 1};
constexpr TransferSubject Companion{Traveller.World, 102, 1};
constexpr u64 InitialSnapshot = 41;
constexpr u32 ExchangeDeadlineMs = 30000;
constexpr u32 StopDeadlineMs = 5000;
constexpr xr_string_view Synthetic = "--synthetic";

void Require(bool Condition, const char* What)
{
	if (!Condition)
	{
		throw std::runtime_error(What);
	}
}

template <class Integer>
Integer Number(xr_string_view Text)
{
	Integer Result{};
	const auto Parsed = std::from_chars(Text.data(), Text.data() + Text.size(), Result);
	Require(Parsed.ec == std::errc{} && Parsed.ptr == Text.data() + Text.size(), "invalid numeric worker argument");
	return Result;
}

fs::path Utf8Path(xr_string_view Text)
{
	return fs::path(std::u8string(Text.begin(), Text.end()));
}

std::vector<u8> ReadAsset(const fs::path& Path)
{
	std::ifstream File(Path, std::ios::binary | std::ios::ate);
	const auto Size = File.tellg();
	constexpr u64 MaxAssetBytes = 512u * 1024u * 1024u;
	if (Size <= 0 || static_cast<u64>(Size) > MaxAssetBytes)
	{
		throw std::runtime_error("missing, empty or oversized map asset: " + Path.string());
	}
	std::vector<u8> Data(static_cast<std::size_t>(Size));
	File.seekg(0);
	if (!File.read(reinterpret_cast<char*>(Data.data()), std::streamsize(Size)))
	{
		throw std::runtime_error("could not read map asset: " + Path.string());
	}
	return Data;
}

void AppendWord(std::vector<u8>& Bytes, u32 Value)
{
	xr_array<u8, 4> Field{};
	Wire::Detail::WriteLittleEndian(xr_span(Field), Value);
	Bytes.insert(Bytes.end(), Field.begin(), Field.end());
}

std::vector<u8> FixtureGrid(u32 Map)
{
	std::vector<u8> Bytes;
	AppendWord(Bytes, 10);
	AppendWord(Bytes, Map + 2);
	for (f32 Value : {1.f, 1.f, 0.f, 0.f, 0.f, 3.f, 1.f, 3.f})
	{
		AppendWord(Bytes, std::bit_cast<u32>(Value));
	}
	for (u32 Value : {Map + 1, 0u, 17u, 0u})
	{
		AppendWord(Bytes, Value);
	}
	Bytes.resize(56 + 23 * (Map + 2));
	return Bytes;
}

std::vector<u8> FixtureCollision()
{
	std::vector<u8> Bytes;
	for (u32 Value : {4u, 3u, 1u})
	{
		AppendWord(Bytes, Value);
	}
	for (f32 Value : {0.f, 0.f, 0.f, 3.f, 1.f, 3.f, 0.f, 0.f, 0.f, 3.f, 0.f, 0.f, 0.f, 0.f, 3.f})
	{
		AppendWord(Bytes, std::bit_cast<u32>(Value));
	}
	for (u32 Value : {0u, 1u, 2u, 0u})
	{
		AppendWord(Bytes, Value);
	}
	return Bytes;
}

int WorkerMain(MapWorker Identity, xr_string_view Directory)
{
	Require(CoopWorkerStdio::UseBinaryStreams(), "could not switch worker pipes to binary mode");
	const bool Fixture = Directory == Synthetic;
	const fs::path Root = Utf8Path(Directory);
	const auto Grid = ArenaWalkGrid::Grid::Read(Fixture ? FixtureGrid(Identity.Map) : ReadAsset(Root / "level.ai"));
	Require(Grid.has_value(), "worker could not load level.ai");
	const auto Faces = ArenaCollision::ReadCForm(Fixture ? FixtureCollision() : ReadAsset(Root / "level.cform"));
	Require(Faces && !Faces->empty(), "worker could not load level.cform");
	std::fprintf(stderr, "COOP-003 worker map=%u incarnation=%llu grid_nodes=%zu collision_faces=%zu\n", Identity.Map,
		static_cast<unsigned long long>(Identity.Incarnation), Grid->GetNodes().size(), Faces->size());

	WorkerAuthority Moving(Traveller, Identity);
	WorkerAuthority Staying(Companion, Identity);
	for (;;)
	{
		std::size_t Received = 0;
		const auto Bytes = ReadFrame([&](xr_span<u8> Buffer) {
			const auto Count = std::fread(Buffer.data(), 1, Buffer.size(), stdin);
			Received += Count;
			return Count;
		});
		if (!Bytes)
		{
			Require(!Received && std::feof(stdin) && !std::ferror(stdin), "worker input ended within a frame");
			return 0;
		}
		const auto Command = DecodeCommand(*Bytes);
		Require(Command && Command->Lease.Worker == Identity, "worker received a malformed or incorrectly addressed command");
		WorkerAuthority& Authority = Command->Subject == Companion ? Staying : Moving;
		const bool ValidArrival = Command->Arrival <= Grid->GetNodes().size();
		WorkerReply Reply{*Command, false, 0};
		if (Command->Operation != WorkerOperation::Prepare || ValidArrival)
		{
			Require(ValidArrival, "worker received a grant for an unavailable arrival");
			const u64 FrozenSnapshot = Command->Operation == WorkerOperation::Fence ? 100 + Command->Transfer : 0;
			const auto Applied = Authority.Apply(*Command, FrozenSnapshot);
			Require(Applied.has_value(), "worker rejected an unexpected lease operation");
			Reply = Applied->Reply;
		}
		const auto Response = EncodeReply(Reply);
		Require(std::fwrite(Response.data(), 1, Response.size(), stdout) == Response.size() && std::fflush(stdout) == 0,
			"worker output pipe closed within a reply");
	}
}

struct MapInput
{
	std::string Directory;
	u32 Arrival;
};

struct Journal
{
	std::optional<TransferCommit> Last;

	static bool Store(void* Context, const TransferCommit& Value) noexcept
	{
		static_cast<Journal*>(Context)->Last = Value;
		return true;
	}
};

class Scenario
{
public:
	Scenario(std::string Executable, xr_array<MapInput, 2> Maps) : Executable(std::move(Executable)), Maps(std::move(Maps))
	{
	}

	void RunSplit()
	{
		auto Source = Start({0, 1});
		auto Target = Start({1, 1});
		MapTransfer Moving(Traveller, {Source.Identity(), 1}, InitialSnapshot);
		MapTransfer Staying(Companion, {Source.Identity(), 1}, InitialSnapshot);
		const auto StayGrant = Staying.NextCommand();
		Require(StayGrant && Send(Staying, Source, WorkerOperation::Activate).Accepted, "could not place companion on source");
		(void)Send(Moving, Source, WorkerOperation::Activate);
		Require(Moving.Begin(1, Target.Identity(), std::numeric_limits<u32>::max()), "could not request invalid arrival fixture");
		Require(!Send(Moving, Target, WorkerOperation::Prepare).Accepted && Moving.CanPublish(Traveller, {Source.Identity(), 1}),
			"invalid arrival affected the source worker");
		Journal Store;
		Cross(Moving, Source, Target, Store, 2);
		const auto StillThere = Exchange(Source, *StayGrant);
		Require(StillThere.Accepted && StillThere.Command == *StayGrant && Staying.CanPublish(Companion, StayGrant->Lease) &&
			Store.Last && Moving.CanPublish(Traveller, Store.Last->Destination), "split workers did not retain both leases");
		std::printf("COOP-003 split source_pid=%llu target_pid=%llu\n", Pid(Source), Pid(Target));
		Cross(Moving, Target, Source, Store, 3);
		Require(Moving.CommittedMap() == Source.Identity().Map && Exchange(Source, *StayGrant).Accepted, "survivors did not reunite");
		std::puts("COOP-003 reunion passed");
	}

	void RunFailure(bool AfterCommit)
	{
		auto Source = Start({0, 1});
		auto Target = Start({1, 1});
		MapTransfer Moving(Traveller, {Source.Identity(), 1}, InitialSnapshot);
		Journal Store;
		(void)Send(Moving, Source, WorkerOperation::Activate);
		PrepareAndFence(Moving, Source, Target, 1);
		std::optional<Frame> OldReply;
		if (AfterCommit)
		{
			Require(Moving.Commit(Journal::Store, &Store), "could not commit transfer before fault injection");
			const auto Grant = Moving.NextCommand();
			Require(Grant && Grant->Operation == WorkerOperation::Activate, "committed transfer did not issue destination grant");
			OldReply = Target.Exchange(*Grant, ExchangeDeadlineMs);
			const auto Reply = OldReply ? DecodeReply(*OldReply) : std::nullopt;
			Require(Reply && Reply->Command == *Grant && Reply->Accepted, "destination did not activate before acknowledgement loss");
		}
		const auto ExitCode = Target.ForceStop(StopDeadlineMs);
		Require(ExitCode && *ExitCode != 0 && Moving.WorkerStopped(Target.Identity()), "could not confirm the stopped destination process");
		if (AfterCommit)
		{
			auto Replacement = Start({1, 2});
			Require(Store.Last && Moving.RestoreOn(Replacement.Identity()) && !ReceiveReply(Moving, Target.Identity(), *OldReply),
				"delayed activation reply changed the replacement lease");
			const auto Restored = Send(Moving, Replacement, WorkerOperation::Activate);
			Require(Moving.CommittedMap() == 1 && Restored.Command.Snapshot == Store.Last->Snapshot &&
				Restored.Command.Arrival == Maps[1].Arrival && Moving.CanPublish(Traveller, Restored.Command.Lease),
				"committed destination was not recovered");
			std::printf("COOP-003 fault after-commit stopped_pid=%llu exit=%d recovery_pid=%llu recovery_map=1\n",
				Pid(Target), *ExitCode, Pid(Replacement));
		}
		else
		{
			const auto Restored = Send(Moving, Source, WorkerOperation::Activate);
			Require(!Store.Last && Moving.CommittedMap() == 0 && Restored.Command.Snapshot == 101 &&
				Restored.Command.Arrival == 0 && Restored.Command.Lease.Generation > 1 && Moving.CanPublish(Traveller, Restored.Command.Lease),
				"uncommitted source was not recovered");
			std::printf("COOP-003 fault before-commit stopped_pid=%llu exit=%d recovery_pid=%llu recovery_map=0\n",
				Pid(Target), *ExitCode, Pid(Source));
		}
	}

private:
	static unsigned long long Pid(const WorkerProcess& Worker) noexcept { return static_cast<unsigned long long>(Worker.Pid()); }

	WorkerProcess Start(MapWorker Identity) const
	{
		const auto Index = std::to_string(Identity.Map);
		const auto Incarnation = std::to_string(Identity.Incarnation);
		const auto& Input = Maps[Identity.Map];
		const char* Args[]{Executable.c_str(), "--worker", Index.c_str(), Incarnation.c_str(), Input.Directory.c_str(), nullptr};
		return WorkerProcess(Identity, Args);
	}

	static WorkerReply Exchange(WorkerProcess& Process, const WorkerCommand& Command)
	{
		Require(Process.Pid() != 0, "could not start owned map worker");
		const auto Bytes = Process.Exchange(Command, ExchangeDeadlineMs);
		const auto Reply = Bytes ? DecodeReply(*Bytes) : std::nullopt;
		Require(Reply && Reply->Command == Command, "worker reply was missing or did not match its command");
		return *Reply;
	}

	static WorkerReply Send(MapTransfer& Transfer, WorkerProcess& Process, WorkerOperation Operation)
	{
		const auto Command = Transfer.NextCommand();
		Require(Command && Command->Operation == Operation, "unexpected coordinator phase");
		const auto Before = SDL_GetTicks();
		const auto Reply = Exchange(Process, *Command);
		Require(Transfer.AcceptReply(Reply), "coordinator rejected the bound worker reply");
		std::printf("COOP-003 exchange pid=%llu map=%u incarnation=%llu operation=%u elapsed_ms=%llu\n", Pid(Process),
			Process.Identity().Map, static_cast<unsigned long long>(Process.Identity().Incarnation), static_cast<unsigned>(Operation),
			static_cast<unsigned long long>(SDL_GetTicks() - Before));
		return Reply;
	}

	void PrepareAndFence(MapTransfer& Transfer, WorkerProcess& Source, WorkerProcess& Target, u64 Id) const
	{
		Require(Source.Pid() && Target.Pid() && Source.Pid() != Target.Pid(), "maps must run in two distinct worker processes");
		Require(Transfer.Begin(Id, Target.Identity(), Maps[Target.Identity().Map].Arrival) &&
			Send(Transfer, Target, WorkerOperation::Prepare).Accepted, "target arrival could not be prepared");
		(void)Send(Transfer, Source, WorkerOperation::Fence);
		Require(Transfer.Phase() == TransferPhase::AwaitingCommit && Transfer.CommittedMap() == Source.Identity().Map,
			"source did not fence before ownership commit");
	}

	void Cross(MapTransfer& Transfer, WorkerProcess& Source, WorkerProcess& Target, Journal& Store, u64 Id) const
	{
		PrepareAndFence(Transfer, Source, Target, Id);
		Require(Transfer.Commit(Journal::Store, &Store), "could not commit transfer");
		(void)Send(Transfer, Target, WorkerOperation::Activate);
	}

	std::string Executable;
	xr_array<MapInput, 2> Maps;
};
}

int main(int Count, char** Args)
{
	try
	{
		CoopWorkerStdio::IgnoreBrokenPipe();
		if (Count == 5 && xr_string_view(Args[1]) == "--worker")
		{
			const MapWorker Worker{Number<u32>(Args[2]), Number<u64>(Args[3])};
			Require(Worker.Map < 2 && Worker.Incarnation, "invalid worker identity");
			return WorkerMain(Worker, Args[4]);
		}
		const bool Fixture = Count == 2 && xr_string_view(Args[1]) == Synthetic;
		Require(Fixture || (Count == 6 && xr_string_view(Args[1]) == "--maps"),
			"usage: CoopWorkerProbe --maps <cordon-directory> <cordon-arrival-node> <swamps-directory> <swamps-arrival-node>");
		Require(SDL_Init(0), "unable to initialize the process runtime");
		const struct SdlGuard { ~SdlGuard() { SDL_Quit(); } } Sdl;
		const auto Node = [&](int Arg) {
			const u32 Value = Number<u32>(Args[Arg]);
			Require(Value < std::numeric_limits<u32>::max() - 1, "arrival node cannot be represented");
			return Value + 1;
		};
		xr_array<MapInput, 2> Maps{
			MapInput{ Fixture ? std::string(Synthetic) : Args[2], Fixture ? 1u : Node(3)},
			MapInput{ Fixture ? std::string(Synthetic) : Args[4], Fixture ? 2u : Node(5)}
		};
		const auto Program = fs::absolute(Utf8Path(Args[0])).u8string();
		Scenario Check(std::string(Program.begin(), Program.end()), std::move(Maps));
		Check.RunSplit();
		Check.RunFailure(false);
		Check.RunFailure(true);
		std::puts("COOP-003 two-map IPC checks passed");
		return 0;
	}
	catch (const std::exception& Error)
	{
		std::fprintf(stderr, "COOP-003 worker IPC failure: %s\n", Error.what());
		return 1;
	}
}

