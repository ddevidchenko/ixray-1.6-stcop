#include "CoopWorkerProcess.h"
#include "CoopTransferJournal.h"
#include "CoopWorkerEndpoint.h"
#include "Platform/CoopWorkerStdio.h"
#include "WireEndian.h"
#include "../../../xrGame/Multiplayer/WorkerSurvivorSnapshot.h"
#include "../../../utils/ArenaNavPack/CFormReader.h"
#include "../../../utils/ArenaNavPack/WalkGrid.h"

#include <SDL3/SDL_main.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_timer.h>

#include <bit>
#include <charconv>
#include <cstdio>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>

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

SurvivorSnapshot ProbeSnapshot(bool Native, bool Played)
{
	SurvivorSnapshot Snapshot{.Health = Played ? .625f : .875f, .Money = Played ? 19023u : 11603u,
		.Items = {{.Section = "ammo_9x18_fmj", .Condition = .75f, .State = SurvivorAmmoBox{Played ? u16(7) : u16(3)}},
			{.Section = "ammo_9x18_fmj", .Condition = .5f, .State = SurvivorAmmoBox{Played ? u16(13) : u16(5)}},
			{.Section = "medkit", .Condition = .875f, .State = SurvivorConsumable{1}}}};
	if (!Native)
	{
		// Exercise a snapshot larger than the fixed header and small pipe writes.
		Snapshot.Items.resize(300, SurvivorItem{.Section = std::string(48, 'x')});
		if (Played)
		{
			Snapshot.Pose = SurvivorPose{17.5f, 1.5f, -11.f, .75f, -.25f, .125f};
		}
	}
	return Snapshot;
}

SurvivorPose ArrivalPose(const ArenaWalkGrid::Grid& Grid, u32 OneBasedNode)
{
	Require(OneBasedNode && OneBasedNode <= Grid.GetNodes().size(), "snapshot probe arrival is absent from the staged grid");
	const auto& Point = Grid.GetNodes()[OneBasedNode - 1].Position;
	return {Point.X, Point.Y + .25f, Point.Z};
}

class FixtureSurvivors final : public IWorkerSurvivors
{
public:
	explicit FixtureSurvivors(const ArenaWalkGrid::Grid& Grid) : Grid(Grid) {}

	bool Restore(const WorkerCommand& Command, xr_span<const u8> Payload) noexcept override
	{
		auto Snapshot = DecodeSurvivorSnapshot(Payload);
		if (!Snapshot)
		{
			return false;
		}
		if (!Command.Transfer)
		{
			*Snapshot = ProbeSnapshot(false, true);
		}
		else if (Command.Arrival)
		{
			Snapshot->Pose = ArrivalPose(Grid, Command.Arrival);
		}
		auto& Body = Bodies[Index(Command.Subject)];
		Body = EncodeSurvivorSnapshot(*Snapshot);
		return Body.has_value();
	}

	std::optional<SnapshotPayload> CaptureAndRemove(const WorkerCommand& Command) noexcept override
	{
		auto& Body = Bodies[Index(Command.Subject)];
		return std::exchange(Body, std::nullopt);
	}

private:
	static std::size_t Index(TransferSubject Subject) { return Subject == Traveller ? 0 : 1; }
	const ArenaWalkGrid::Grid& Grid;
	xr_array<std::optional<SnapshotPayload>, 2> Bodies;
};

int WorkerMain(MapWorker Identity, xr_string_view Directory, bool Snapshots)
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

	WorkerEndpoint Endpoint(Identity);
	FixtureSurvivors Survivors(*Grid);
	const auto Read = [](xr_span<u8> Buffer) {
		const auto Count = std::fread(Buffer.data(), 1, Buffer.size(), stdin);
		if (std::ferror(stdin))
		{
			return PipeRead{PipeStatus::Error};
		}
		return PipeRead{Count ? PipeStatus::Data : PipeStatus::Closed, Count};
	};
	const auto Write = [](xr_span<const u8> Bytes) {
		return Bytes.empty() || std::fwrite(Bytes.data(), 1, Bytes.size(), stdout) == Bytes.size();
	};
	for (;;)
	{
		const auto Nodes = static_cast<u32>(Grid->GetNodes().size());
		const auto Result = Snapshots
			? Endpoint.Poll(Nodes, Read, [&](const Frame& Reply, xr_span<const u8> Payload) {
				return Write(Reply) && Write(Payload) && std::fflush(stdout) == 0;
			}, Survivors)
			: Endpoint.Poll(Nodes, Read, [&](const Frame& Reply) { return Write(Reply) && std::fflush(stdout) == 0; });
		if (Result == WorkerPoll::Closed)
		{
			return 0;
		}
		Require(Result != WorkerPoll::Failed, "worker could not apply the command or return its reply");
	}
}

struct MapInput
{
	std::string Directory;
	u32 Arrival;
};

std::string NativeOverlay(xr_string_view Stage, MapWorker Identity)
{
	return "coop-native-" + std::string(Stage) + "-" + std::to_string(Identity.Map) + "-" + std::to_string(Identity.Incarnation);
}

bool NativeCombatObserved(const fs::path& Overlay, xr_string_view Map)
{
	std::error_code Error;
	fs::directory_iterator Logs(Overlay / "logs", Error);
	if (Error)
	{
		return false;
	}
	const std::string Prefix = "COOP-003 worker stalkers: map=" + std::string(Map) + " phase=";
	constexpr xr_string_view Phases[]{"armed", "hit", "death"};
	for (const auto& Entry : Logs)
	{
		if (Entry.path().extension() != ".log")
		{
			continue;
		}
		std::ifstream Log(Entry.path());
		std::string Line;
		std::size_t Phase = 0;
		u32 PreviousTick = 0;
		while (std::getline(Log, Line) && !Log.eof())
		{
			if (!Line.empty() && Line.back() == '\r')
			{
				Line.pop_back();
			}
			Require(!Line.starts_with("[SteamNetServer] created on port ") &&
				!Line.starts_with("[SteamNetClient] Connecting to server at "), "a native worker started a network peer");
			if (!Line.starts_with(Prefix))
			{
				continue;
			}
			const auto Fields = xr_string_view(Line).substr(Prefix.size());
			const auto TickStart = Fields.find(" tick=");
			const auto Clients = Fields.find(" clients=");
			Require(TickStart != xr_string_view::npos && Clients != xr_string_view::npos && Clients > TickStart + 6 &&
				Fields.substr(Clients) == " clients=0" && Phase < std::size(Phases) && Fields.substr(0, TickStart) == Phases[Phase],
				"native worker logged invalid autonomous combat evidence");
			const auto Tick = Number<u32>(Fields.substr(TickStart + 6, Clients - TickStart - 6));
			Require(Tick > PreviousTick, "native worker combat ticks were out of order");
			PreviousTick = Tick;
			++Phase;
		}
		if (Phase == std::size(Phases))
		{
			return true;
		}
	}
	return false;
}

struct Journal
{
	std::optional<TransferCommit> Last;

	static TransferWriteResult Store(void* Context, const TransferCommit& Value) noexcept
	{
		static_cast<Journal*>(Context)->Last = Value;
		return TransferWriteResult::Stored;
	}
};

struct DiskCommit
{
	const fs::path& File;
	xr_span<const u8> Payload;

	static TransferWriteResult Store(void* Context, const TransferCommit& Value) noexcept
	{
		const auto& Disk = *static_cast<const DiskCommit*>(Context);
		const TransferRecovery Recovery{Value.Subject, Value.Transfer, Value.Destination,
			Value.Destination.Generation, Value.Arrival, Value.Snapshot};
		return WriteTransferJournal(Disk.File, Recovery, Value, Disk.Payload);
	}
};

class Scenario
{
public:
	Scenario(std::string Executable, xr_array<MapInput, 2> Maps, bool Native, bool Snapshots)
		: Executable(std::move(Executable)), Maps(std::move(Maps)), Native(Native), Snapshots(Snapshots)
	{
	}

	void RunSplit()
	{
		SeedSnapshots();
		auto Source = Start({0, 1}, "split");
		auto Target = Start({1, 1}, "split");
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
		const auto StillThere = Exchange(Source, *StayGrant).Reply;
		Require(StillThere.Accepted && StillThere.Command == *StayGrant && Staying.CanPublish(Companion, StayGrant->Lease) &&
			Store.Last && Moving.CanPublish(Traveller, Store.Last->Destination), "split workers did not retain both leases");
		std::printf("COOP-003 split source_pid=%llu target_pid=%llu\n", Pid(Source), Pid(Target));
		if (Native && !Snapshots)
		{
			const auto TravellerGrant = WorkerCommand{Traveller, Store.Last->Transfer, WorkerOperation::Activate,
				Store.Last->Destination, Store.Last->Arrival, Store.Last->Snapshot};
			WaitForCombat(Source, Target);
			Require(Exchange(Source, *StayGrant).Reply.Accepted && Exchange(Target, TravellerGrant).Reply.Accepted,
				"both split leases must stay active through autonomous combat");
			for (const auto* Worker : {&Source, &Target})
			{
				std::printf("COOP-003 native combat map=%s pid=%llu\n", Maps[Worker->Identity().Map].Directory.c_str(), Pid(*Worker));
			}
		}
		Cross(Moving, Target, Source, Store, 3);
		if (Snapshots)
		{
			TraceSnapshot("round-trip", Source, Target);
		}
		Require(Moving.CommittedMap() == Source.Identity().Map && Exchange(Source, *StayGrant).Reply.Accepted, "survivors did not reunite");
		std::puts("COOP-003 reunion passed");
	}

	void RunFailure(bool AfterCommit)
	{
		SeedSnapshots();
		const char* Stage = AfterCommit ? "after" : "before";
		auto Source = Start({0, 1}, Stage);
		auto Target = Start({1, 1}, Stage);
		MapTransfer Moving(Traveller, {Source.Identity(), 1}, InitialSnapshot);
		Journal Store;
		(void)Send(Moving, Source, WorkerOperation::Activate);
		PrepareAndFence(Moving, Source, Target, 1);
		std::optional<WorkerReply> OldReply;
		if (AfterCommit)
		{
			Require(Moving.Commit(Journal::Store, &Store), "could not commit transfer before fault injection");
			const auto Grant = Moving.NextCommand();
			Require(Grant && Grant->Operation == WorkerOperation::Activate, "committed transfer did not issue destination grant");
			OldReply = Exchange(Target, *Grant).Reply;
			Require(OldReply->Accepted, "destination did not activate before acknowledgement loss");
		}
		const auto ExitCode = Target.ForceStop(StopDeadlineMs);
		Require(ExitCode && *ExitCode != 0 && Moving.WorkerStopped(Target.Identity()), "could not confirm the stopped destination process");
		if (AfterCommit)
		{
			auto Replacement = Start({1, 2}, Stage);
			Require(Store.Last && Moving.RestoreOn(Replacement.Identity()) && !ReceiveReply(Moving, Target.Identity(), EncodeReply(*OldReply)),
				"delayed activation reply changed the replacement lease");
			const auto Restored = Send(Moving, Replacement, WorkerOperation::Activate);
			Require(Moving.CommittedMap() == 1 && Restored.Command.Snapshot == Store.Last->Snapshot &&
				Restored.Command.Arrival == Maps[1].Arrival && Moving.CanPublish(Traveller, Restored.Command.Lease),
				"committed destination was not recovered");
			if (Snapshots)
			{
				CheckRecovered(Replacement, Restored.Command);
				TraceSnapshot("after-commit", Target, Replacement);
			}
			std::printf("COOP-003 fault after-commit stopped_pid=%llu exit=%d recovery_pid=%llu recovery_map=1\n",
				Pid(Target), *ExitCode, Pid(Replacement));
		}
		else
		{
			const auto Restored = Send(Moving, Source, WorkerOperation::Activate);
			Require(!Store.Last && Moving.CommittedMap() == 0 && Restored.Command.Snapshot == (Snapshots ? Retained[0].Reference : InitialSnapshot) &&
				Restored.Command.Arrival == 0 && Restored.Command.Lease.Generation > 1 && Moving.CanPublish(Traveller, Restored.Command.Lease),
				"uncommitted source was not recovered");
			if (Snapshots)
			{
				CheckRecovered(Source, Restored.Command);
				TraceSnapshot("before-commit", Target, Source);
			}
			std::printf("COOP-003 fault before-commit stopped_pid=%llu exit=%d recovery_pid=%llu recovery_map=0\n",
				Pid(Target), *ExitCode, Pid(Source));
		}
	}

	void WriteRestartJournal(const fs::path& File, bool AfterCommit)
	{
		Require(!fs::exists(File), "the restart fixture needs a new journal file");
		SeedSnapshots();
		const char* Stage = AfterCommit ? "restart-write-after" : "restart-write-before";
		auto Source = Start({0, 1}, Stage);
		auto Target = Start({1, 1}, Stage);
		MapTransfer Moving(Traveller, {Source.Identity(), 1}, InitialSnapshot);
		const auto Initial = Moving.RecoveryState();
		Require(Initial && WriteTransferJournal(File, *Initial, {}, Retained[0].Payload) == TransferWriteResult::Stored,
			"the initial survivor checkpoint must reach disk before activation");
		(void)Send(Moving, Source, WorkerOperation::Activate);
		PrepareAndFence(Moving, Source, Target, 1, &File);
		if (AfterCommit)
		{
			DiskCommit Disk{File, Retained[0].Payload};
			Require(Moving.Commit(DiskCommit::Store, &Disk), "the destination commit did not reach disk");
		}

		// Stop both owned workers before exiting this coordinator at the cut point.
		Require(Source.ForceStop(StopDeadlineMs).has_value() && Target.ForceStop(StopDeadlineMs).has_value(),
			"the old workers must stop before another coordinator takes ownership");
		std::printf("COOP-003 restart phase=saved cut=%s map=%u coordinator=%llu source=%llu target=%llu\n",
			AfterCommit ? "after" : "before", Moving.CommittedMap(), CoopWorkerStdio::ProcessId(), Pid(Source), Pid(Target));
	}

	void RecoverRestartJournal(const fs::path& File, bool AfterCommit)
	{
		auto Saved = ReadTransferJournal(File, Traveller);
		const u32 ExpectedMap = AfterCommit ? 1 : 0;
		Require(Saved && Saved->Commit.has_value() == AfterCommit && Saved->Recovery.Owner.Worker.Map == ExpectedMap &&
			Saved->Recovery.Transfer == 1 && Saved->Recovery.Snapshot > InitialSnapshot,
			"the new coordinator did not load the last owner and fenced snapshot from disk");
		MapTransfer Moving(Saved->Recovery);
		const auto Previous = Saved->Recovery.Owner.Worker;
		Require(Previous.Incarnation < std::numeric_limits<u64>::max(), "saved worker incarnation is exhausted");
		const MapWorker ReplacementIdentity{Previous.Map, Previous.Incarnation + 1};
		Require(Moving.RestoreOn(ReplacementIdentity), "reloading the journal could not grant a replacement lease");
		const auto Recovery = Moving.RecoveryState();
		Require(Recovery && WriteTransferJournal(File, *Recovery, Saved->Commit, Saved->Payload) == TransferWriteResult::Stored,
			"the replacement grant must reach disk before activation");
		Retained[0] = {Saved->Recovery.Snapshot, std::move(Saved->Payload)};
		auto Replacement = Start(ReplacementIdentity, AfterCommit ? "restart-read-after" : "restart-read-before");
		const auto Restored = Send(Moving, Replacement, WorkerOperation::Activate);
		Require(Moving.CanPublish(Traveller, Restored.Command.Lease), "the recovered worker did not acquire the new lease");
		CheckRecovered(Replacement, Restored.Command);
		std::printf("COOP-003 restart phase=recovered cut=%s map=%u coordinator=%llu worker=%llu incarnation=%llu\n",
			AfterCommit ? "after" : "before", Moving.CommittedMap(), CoopWorkerStdio::ProcessId(), Pid(Replacement),
			static_cast<unsigned long long>(Replacement.Identity().Incarnation));
	}

private:
	static unsigned long long Pid(const WorkerProcess& Worker) noexcept { return static_cast<unsigned long long>(Worker.Pid()); }

	WorkerProcess Start(MapWorker Identity, const char* Stage) const
	{
		const auto Index = std::to_string(Identity.Map);
		const auto Incarnation = std::to_string(Identity.Incarnation);
		const auto& Input = Maps[Identity.Map];
		if (Native)
		{
			const auto Overlay = NativeOverlay(Stage, Identity);
			Require(fs::create_directory(Overlay), "could not create isolated native worker overlay");
			const auto Server = "server(" + Input.Directory + "/deathmatch/maxplayers=32/public=0/bots=1/coop_map_worker=1)";
			std::vector<const char*> Args{Executable.c_str(), "-coop_worker_ipc", Index.c_str(), Incarnation.c_str(), "-nosound",
				"-overlaypath", Overlay.c_str(), Snapshots ? "-coop_map_worker_transfer_probe" : "-coop_map_worker_stalker_probe"};
			if (Snapshots && Identity.Map == 0 && xr_string_view(Stage) != "split")
			{
				Args.push_back("-coop_map_worker_pose_probe");
			}
			Args.insert(Args.end(), {"-start", Server.c_str(), nullptr});
			return WorkerProcess(Identity, Args.data(), 5000);
		}
		const char* Args[]{Executable.c_str(), Snapshots ? "--snapshot-worker" : "--worker", Index.c_str(), Incarnation.c_str(), Input.Directory.c_str(), nullptr};
		return WorkerProcess(Identity, Args);
	}

	void WaitForCombat(const WorkerProcess& Source, const WorkerProcess& Target) const
	{
		const u64 Deadline = SDL_GetTicks() + 120000;
		while (SDL_GetTicks() < Deadline)
		{
			if (NativeCombatObserved(NativeOverlay("split", Source.Identity()), Maps[0].Directory) &&
				NativeCombatObserved(NativeOverlay("split", Target.Identity()), Maps[1].Directory))
			{
				return;
			}
			SDL_Delay(100);
		}
		Require(false, "expected autonomous firearm damage and a scored death on each native map worker");
	}

	void SeedSnapshots()
	{
		if (Snapshots)
		{
			const auto Bytes = EncodeSurvivorSnapshot(ProbeSnapshot(Native, false));
			Require(Bytes.has_value(), "could not encode fixture survivor");
			for (auto& Snapshot : Retained)
			{
				Snapshot = {InitialSnapshot, *Bytes};
			}
		}
	}

	std::optional<SurvivorPose> VerifyCapture(const WorkerExchange& Result) const
	{
		if (Result.Payload.empty() && Native)
		{
			std::puts("COOP-003 native snapshot phase=missing");
		}
		auto State = DecodeSurvivorSnapshot(Result.Payload);
		auto Expected = ProbeSnapshot(Native, true);
		Require(State && std::abs(State->Health - Expected.Health) < .02f,
			"fence did not return the live survivor health");
		State->Health = Expected.Health;
		const auto Pose = std::exchange(State->Pose, std::nullopt);
		Expected.Pose.reset();
		Require(*State == Expected, "fence did not return the live survivor money and inventory");
		return Pose;
	}

	void CheckRecovered(WorkerProcess& Process, const WorkerCommand& Grant) const
	{
		const WorkerCommand Fence{Grant.Subject, Grant.Transfer + 1, WorkerOperation::Fence, Grant.Lease, 0, 0};
		const auto Restored = VerifyCapture(Exchange(Process, Fence));
		const auto Source = DecodeSurvivorSnapshot(Retained[0].Payload);
		if (Native && (!Source || !Source->Pose || !Restored))
		{
			std::puts("COOP-003 native pose phase=missing");
		}
		Require(Source && Source->Pose && Restored, "the fenced and recovered survivor must both carry a live pose");
		const auto Distance = [](const SurvivorPose& A, const SurvivorPose& B) {
			return std::hypot(A.X - B.X, A.Y - B.Y, A.Z - B.Z);
		};
		const auto SameOrientation = [](const SurvivorPose& A, const SurvivorPose& B) {
			return std::abs(A.Yaw - B.Yaw) < .01f && std::abs(A.Pitch - B.Pitch) < .01f && std::abs(A.Roll - B.Roll) < .01f;
		};
		const auto MapArrival = [&](u32 Map, u32 Node) {
			const auto File = fs::path("gamedata") / "levels" / Utf8Path(Maps[Map].Directory) / "level.ai";
			const auto Grid = ArenaWalkGrid::Grid::Read(Native ? ReadAsset(File) : FixtureGrid(Map));
			Require(Grid.has_value(), "could not load the staged grid to verify recovery placement");
			return ArrivalPose(*Grid, Node);
		};
		const SurvivorPose Turned{.Yaw = .75f, .Pitch = -.25f, .Roll = .125f};
		Require(Distance(*Source->Pose, MapArrival(0, 1)) > 2.5f && SameOrientation(*Source->Pose, Turned),
			"the live source fixture must first move and turn away from its default spawn");
		if (Grant.Arrival)
		{
			const auto Expected = MapArrival(Process.Identity().Map, Grant.Arrival);
			Require(Distance(*Restored, Expected) < .30f && SameOrientation(*Restored, Expected),
				"committed recovery must use the destination arrival instead of the saved source pose");
		}
		else
		{
			Require(Distance(*Restored, *Source->Pose) < .12f && SameOrientation(*Restored, *Source->Pose),
				"aborted transfer did not restore the survivor to the fenced source pose");
		}
		std::printf("COOP-003 %s pose phase=%s pid=%llu\n", Native ? "native" : "fixture",
			Grant.Arrival ? "destination-arrival" : "source-restored", Pid(Process));
	}

	void TraceSnapshot(const char* Phase, const WorkerProcess& Source, const WorkerProcess& Target) const
	{
		std::printf("COOP-003 %s snapshot phase=%s source_pid=%llu target_pid=%llu money=19023 items=%u\n",
			Native ? "native" : "fixture", Phase, Pid(Source), Pid(Target), Native ? 3u : 300u);
	}

	WorkerExchange Exchange(WorkerProcess& Process, const WorkerCommand& Command) const
	{
		Require(Process.Pid() != 0, "could not start owned map worker");
		xr_span<const u8> Payload;
		if (Snapshots && Command.Operation == WorkerOperation::Activate)
		{
			const auto& Snapshot = Retained[Command.Subject == Traveller ? 0 : 1];
			Require(Snapshot.Reference == Command.Snapshot, "no retained bytes for the requested survivor snapshot");
			Payload = Snapshot.Payload;
		}
		const auto Result = Process.Exchange(Command, ExchangeDeadlineMs, Payload);
		Require(Result && Result->Reply.Command == Command, "worker reply was missing or did not match its command");
		return *Result;
	}

	WorkerReply Send(MapTransfer& Transfer, WorkerProcess& Process, WorkerOperation Operation, const fs::path* Disk = nullptr)
	{
		const auto Command = Transfer.NextCommand();
		Require(Command && Command->Operation == Operation, "unexpected coordinator phase");
		const auto Before = SDL_GetTicks();
		auto Result = Exchange(Process, *Command);
		if (Snapshots && Operation == WorkerOperation::Fence)
		{
			VerifyCapture(Result);
			auto& Slot = Retained[Command->Subject == Traveller ? 0 : 1];
			Require(Result.Reply.FrozenSnapshot > Slot.Reference, "a live capture must have a new snapshot reference");
			const auto Replay = Exchange(Process, *Command);
			Require(Replay.Reply.FrozenSnapshot == Result.Reply.FrozenSnapshot && Replay.Payload == Result.Payload,
				"repeated fence changed the captured snapshot");
			if (Disk)
			{
				const auto SourceCheckpoint = Transfer.FenceRecovery(Result.Reply);
				if (!SourceCheckpoint || WriteTransferJournal(*Disk, *SourceCheckpoint, {}, Result.Payload) != TransferWriteResult::Stored)
				{
					std::puts("COOP-003 restart phase=missing");
					Require(false, "the fenced survivor and source ownership did not reach disk");
				}
			}
			Slot = {Result.Reply.FrozenSnapshot, std::move(Result.Payload)};
		}
		Require(Transfer.AcceptReply(Result.Reply), "coordinator rejected the bound worker reply");
		std::printf("COOP-003 exchange pid=%llu map=%u incarnation=%llu operation=%u elapsed_ms=%llu\n", Pid(Process),
			Process.Identity().Map, static_cast<unsigned long long>(Process.Identity().Incarnation), static_cast<unsigned>(Operation),
			static_cast<unsigned long long>(SDL_GetTicks() - Before));
		return Result.Reply;
	}

	void PrepareAndFence(MapTransfer& Transfer, WorkerProcess& Source, WorkerProcess& Target, u64 Id, const fs::path* Disk = nullptr)
	{
		Require(Source.Pid() && Target.Pid() && Source.Pid() != Target.Pid(), "maps must run in two distinct worker processes");
		Require(Transfer.Begin(Id, Target.Identity(), Maps[Target.Identity().Map].Arrival) &&
			Send(Transfer, Target, WorkerOperation::Prepare).Accepted, "target arrival could not be prepared");
		(void)Send(Transfer, Source, WorkerOperation::Fence, Disk);
		Require(Transfer.Phase() == TransferPhase::AwaitingCommit && Transfer.CommittedMap() == Source.Identity().Map,
			"source did not fence before ownership commit");
	}

	void Cross(MapTransfer& Transfer, WorkerProcess& Source, WorkerProcess& Target, Journal& Store, u64 Id)
	{
		PrepareAndFence(Transfer, Source, Target, Id);
		Require(Transfer.Commit(Journal::Store, &Store), "could not commit transfer");
		(void)Send(Transfer, Target, WorkerOperation::Activate);
	}

	std::string Executable;
	xr_array<MapInput, 2> Maps;
	bool Native;
	bool Snapshots;
	struct RetainedSnapshot
	{
		u64 Reference = 0;
		SnapshotPayload Payload;
	};
	xr_array<RetainedSnapshot, 2> Retained;
};
}

int main(int Count, char** Args)
{
	try
	{
		CoopWorkerStdio::IgnoreBrokenPipe();
		const auto Mode = Count >= 2 ? xr_string_view(Args[1]) : xr_string_view{};
		if (Count == 5 && (Mode == "--worker" || Mode == "--snapshot-worker"))
		{
			const MapWorker Worker{Number<u32>(Args[2]), Number<u64>(Args[3])};
			Require(Worker.Map < 2 && Worker.Incarnation, "invalid worker identity");
			return WorkerMain(Worker, Args[4], Mode == "--snapshot-worker");
		}
		const bool NativeJournal = Count == 7 && Mode == "--native-journal";
		const bool FixtureJournal = Count == 4 && Mode == "--synthetic-journal";
		const bool JournalMode = NativeJournal || FixtureJournal;
		const bool Fixture = FixtureJournal || (Count == 2 && (Mode == Synthetic || Mode == "--synthetic-snapshots"));
		const bool Native = NativeJournal || (Count == 5 && (Mode == "--native" || Mode == "--native-snapshots"));
		const bool Snapshots = JournalMode || Mode == "--native-snapshots" || Mode == "--synthetic-snapshots";
		Require(Fixture || Native || (Count == 6 && xr_string_view(Args[1]) == "--maps"),
			"usage: CoopWorkerProbe --native or --native-snapshots <server> <source-map> <target-map>; "
			"--native-journal <write|recover> <journal-dir> <server> <source-map> <target-map>; "
			"--maps <source-dir> <arrival> <target-dir> <arrival>");
		Require(SDL_Init(0), "unable to initialize the process runtime");
		const struct SdlGuard { ~SdlGuard() { SDL_Quit(); } } Sdl;
		const auto Node = [&](int Arg) {
			const u32 Value = Number<u32>(Args[Arg]);
			Require(Value < std::numeric_limits<u32>::max() - 1, "arrival node cannot be represented");
			return Value + 1;
		};
		const int EngineArgument = NativeJournal ? 4 : 2;
		xr_array<MapInput, 2> Maps = Native
			? xr_array<MapInput, 2>{MapInput{Args[EngineArgument + 1], 1}, MapInput{Args[EngineArgument + 2], 1}}
			: xr_array<MapInput, 2>{
				MapInput{Fixture ? std::string(Synthetic) : Args[2], Fixture ? 1u : Node(3)},
				MapInput{Fixture ? std::string(Synthetic) : Args[4], Fixture ? 2u : Node(5)}};
		const auto Program = fs::absolute(Utf8Path(Args[Native ? EngineArgument : 0])).u8string();
		Scenario Check(std::string(Program.begin(), Program.end()), std::move(Maps), Native, Snapshots);
		if (JournalMode)
		{
			const xr_string_view Action = Args[2];
			const auto Directory = Utf8Path(Args[3]);
			Require((Action == "write" || Action == "recover") && fs::is_directory(Directory), "journal mode needs write or recover and a journal directory");
			for (const bool After : {false, true})
			{
				const auto File = Directory / (After ? "after.ctj" : "before.ctj");
				if (Action == "write")
				{
					Check.WriteRestartJournal(File, After);
				}
				else
				{
					Check.RecoverRestartJournal(File, After);
				}
			}
			return 0;
		}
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

