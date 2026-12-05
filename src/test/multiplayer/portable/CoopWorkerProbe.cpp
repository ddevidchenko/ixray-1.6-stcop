#include "CoopWorkerProcess.h"
#include "CoopCoordinatorTransfer.h"
#include "CoopNativeWorkerLaunch.h"
#include "CoopWorkerEndpoint.h"
#include "CoopWorkerInputState.h"
#include "Platform/CoopWorkerStdio.h"
#include "WireEndian.h"
#include "WorkerSurvivorSnapshot.h"
#include "../../../utils/ArenaNavPack/CFormReader.h"
#include "../../../utils/ArenaNavPack/WalkGrid.h"

#include <SDL3/SDL_main.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_timer.h>

#include <algorithm>
#include <bit>
#include <charconv>
#include <cstdio>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <numbers>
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

constexpr GameplayAddress ProcessAddress{Traveller, {{0, 1}, 9}, {4, 33, Traveller.Life}, 0, 23, GameplayOperation::ReadActor};

int GameplayFixture(xr_string_view Mode)
{
	Require(CoopWorkerStdio::UseBinaryStreams(), "could not set gameplay fixture binary streams");
	auto Request = ReadFrame([](xr_span<u8> Part) { return std::fread(Part.data(), 1, Part.size(), stdin); });
	Require(Request && DecodeGameplayRequest(*Request) == GameplayRequest{ProcessAddress}, "unexpected gameplay fixture request");
	if (Mode == "--gameplay-stalled")
	{
		SDL_Delay(5000);
		return 0;
	}
	auto Address = ProcessAddress;
	if (Mode == "--gameplay-mismatch")
	{
		++Address.RequestId;
	}
	const ActorSnapshot State{.Tick = 7, .Position = {1, 2, 3}, .LastAppliedInput = 0, .Alive = true};
	const auto Header = EncodeGameplayReply({Address, true, State});
	const auto Payload = EncodeActorSnapshot(State);
	const auto Write = [](xr_span<const u8> Bytes) {
		Require(std::fwrite(Bytes.data(), 1, Bytes.size(), stdout) == Bytes.size() && std::fflush(stdout) == 0,
			"could not return gameplay fixture reply");
	};
	Write(xr_span(Header).first(15));
	SDL_Delay(120);
	Write(xr_span(Header).subspan(15));
	Write(xr_span(Payload).first(9));
	SDL_Delay(120);
	Write(xr_span(Payload).subspan(9));
	return 0;
}

void CheckGameplayProcess(const char* Program)
{
	for (const xr_string_view Mode : {"--gameplay-stalled", "--gameplay-mismatch", "--gameplay-fragments"})
	{
		const char* Args[]{Program, Mode.data(), nullptr};
		WorkerProcess Process(ProcessAddress.Lease.Worker, Args, 0);
		auto WrongWorker = ProcessAddress;
		++WrongWorker.Lease.Worker.Incarnation;
		Require(!Process.BeginGameplay({WrongWorker}, 5000) && !Process.BeginGameplay({ProcessAddress}, 0),
			"bad gameplay bound or address opened an exchange");
		Require(Process.BeginGameplay({ProcessAddress}, Mode == "--gameplay-stalled" ? 150 : 5000),
			"could not begin gameplay exchange");
		const WorkerCommand Transfer{Traveller, 0, WorkerOperation::Activate, ProcessAddress.Lease, 0, 1};
		Require(!Process.BeginGameplay({ProcessAddress}, 5000) && !Process.BeginExchange(Transfer, 5000),
			"gameplay and transfer must share one bounded in-flight exchange");
		u32 PendingPolls = 0;
		for (;;)
		{
			const auto Progress = Process.PollGameplay();
			if (Progress.Status == WorkerExchangeStatus::Pending)
			{
				++PendingPolls;
				SDL_Delay(1);
				continue;
			}
			Require(PendingPolls > 1, "the owner did not retain control while waiting for the worker");
			if (Mode == "--gameplay-fragments")
			{
				Require(Progress.Status == WorkerExchangeStatus::Completed && Progress.Result &&
					Progress.Result->Address == ProcessAddress && Progress.Result->Snapshot &&
					Progress.Result->Snapshot->Tick == 7 && Progress.Result->Snapshot->LastAppliedInput == 0 &&
					Progress.Result->Snapshot->Position[2] == 3, "fragmented gameplay frame did not complete");
			}
			else
			{
				Require(Progress.Status == WorkerExchangeStatus::Failed && !Progress.Result && !Process.IsOpen() &&
					!Process.BeginGameplay({ProcessAddress}, 5000), "mismatch or timeout failed to retire the pipe");
			}
			break;
		}
	}
}

constexpr MapGameplayKey MapProcessKey{Traveller.World, {0, 1}, 81};

xr_array<MapGameplayInput, MaxWorkerSurvivors> MapProcessInputs()
{
	xr_array<MapGameplayInput, MaxWorkerSurvivors> Inputs;
	for (u8 Index = 0; Index < Inputs.size(); ++Index)
	{
		Inputs[Index] = {{100u + Index, 6, {Index, 4, 1}}, 1, {Index, 0, 127, 0, 0, 0, 0}};
	}
	return Inputs;
}

const MapActionInput ProcessAction{MapProcessInputs().back().Actor, 1, {17, 15, InputActionKind::FirePress, 0}};
const MapActionReceipt ProcessReceipt{ProcessAction.Actor, 1, 0};
const ActionResultSubmission ProcessResult{ProcessAction.Actor.Body, 1, 1, {17, 46, ActionOutcome::Accepted, 0, 0}};

int MapGameplayFixture(xr_string_view Mode)
{
	Require(CoopWorkerStdio::UseBinaryStreams(), "could not set map gameplay fixture binary streams");
	const auto Read = [](xr_span<u8> Part) { return std::fread(Part.data(), 1, Part.size(), stdin); };
	const auto Header = ReadFrame(Read);
	const auto Request = Header ? DecodeMapGameplayRequest(*Header) : std::nullopt;
	Require(Request && Request->Key == MapProcessKey && Request->InputCount == MaxWorkerSurvivors &&
		Request->ActionCount == 1 && Request->ReceiptCount == 1,
		"unexpected map gameplay fixture header");
	const auto Size = MapGameplayRequestSize(*Request);
	Require(Size && *Size > MaxMapGameplayInputBytes, "incorrect map request payload size");
	SnapshotPayload Payload(*Size);
	const auto Inputs = ReadExact(Payload, Read) ? DecodeMapGameplayBatch(*Request, Payload) : std::nullopt;
	Require(Inputs && Inputs->Movement == MapProcessInputs() && Inputs->Actions.front() == ProcessAction &&
		Inputs->Receipts.front() == ProcessReceipt, "the batch fixture did not receive all input records");
	if (Mode == "--map-gameplay-stalled")
	{
		SDL_Delay(5000);
		return 0;
	}
	MapGameplayReply Reply{MapProcessKey, MapGameplayCapture{47, u16(-1), MaxWorkerSurvivors}};
	if (Mode == "--map-gameplay-mismatch")
	{
		++Reply.Key.RequestId;
	}
	for (std::size_t Index = 0; Index < Inputs->Movement.size(); ++Index)
	{
		const auto& Input = Inputs->Movement[Index];
		Reply.Capture->Roster[Index] = {Input.Actor, {.Tick = 47, .Position = {static_cast<f32>(Index), 0, 0},
			.LastAppliedInput = Input.Command.Sequence, .Alive = true}};
	}
	Reply.Capture->Roster.back().ActionResult = ProcessResult;
	const auto Packet = EncodeMapGameplayReply(Reply);
	Require(Packet.has_value(), "map gameplay fixture could not encode its reply");
	const auto Write = [](xr_span<const u8> Bytes) {
		Require(std::fwrite(Bytes.data(), 1, Bytes.size(), stdout) == Bytes.size() && std::fflush(stdout) == 0,
			"could not return map gameplay fixture reply");
	};
	Write(xr_span(Packet->Header).first(15));
	SDL_Delay(100);
	Write(xr_span(Packet->Header).subspan(15));
	Write(Packet->Payload().first(139));
	SDL_Delay(100);
	if (Mode != "--map-gameplay-truncated")
	{
		Write(Packet->Payload().subspan(139));
	}
	return 0;
}

void CheckMapGameplayProcess(const char* Program)
{
	for (const xr_string_view Mode : {"--map-gameplay-fragments", "--map-gameplay-mismatch",
		"--map-gameplay-truncated", "--map-gameplay-stalled"})
	{
		const char* Args[]{Program, Mode.data(), nullptr};
		WorkerProcess Process(MapProcessKey.Worker, Args, 0);
		const auto Inputs = MapProcessInputs();
		auto WrongWorker = MapProcessKey;
		++WrongWorker.Worker.Incarnation;
		Require(!Process.BeginMapGameplay(WrongWorker, Inputs, 5000) && !Process.BeginMapGameplay(MapProcessKey, Inputs, 0),
			"invalid map scope or deadline opened a batch");
		Require(Process.BeginMapGameplay(MapProcessKey, Inputs, Mode == "--map-gameplay-stalled" ? 150 : 5000,
			{{&ProcessAction, 1}, {&ProcessReceipt, 1}}),
			"could not begin map gameplay exchange");
		const WorkerCommand Transfer{Traveller, 0, WorkerOperation::Activate, ProcessAddress.Lease, 0, 1};
		Require(!Process.BeginExchange(Transfer, 5000) && !Process.BeginGameplay({ProcessAddress}, 5000) &&
			!Process.BeginMapGameplay(MapProcessKey, {}, 5000), "the three request types must share one in-flight slot");
		Require(Process.PollExchange().Status == WorkerExchangeStatus::Failed &&
			Process.PollGameplay().Status == WorkerExchangeStatus::Failed && Process.IsOpen(),
			"polling the wrong type interfered with a map exchange");
		u32 PendingPolls = 0;
		for (;;)
		{
			const auto Progress = Process.PollMapGameplay();
			if (Progress.Status == WorkerExchangeStatus::Pending)
			{
				++PendingPolls;
				SDL_Delay(1);
				continue;
			}
			Require(PendingPolls > 1, "the owner did not retain control while waiting for the map worker");
			if (Mode == "--map-gameplay-fragments")
			{
				Require(Progress.Status == WorkerExchangeStatus::Completed && Progress.Result &&
					Progress.Result->Key == MapProcessKey && Progress.Result->Capture &&
					Progress.Result->Capture->Count == MaxWorkerSurvivors && Progress.Result->Capture->Tick == 47 &&
					Progress.Result->Capture->Roster.back().State.LastAppliedInput == MaxWorkerSurvivors - 1 &&
					Progress.Result->Capture->Roster.back().ActionResult == ProcessResult,
					"fragmented maximum-size map capture did not complete");
			}
			else
			{
				Require(Progress.Status == WorkerExchangeStatus::Failed && !Progress.Result && !Process.IsOpen(),
					"truncated, mismatched or stalled map reply failed to retire the pipe");
			}
			break;
		}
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

class Scenario
{
public:
	Scenario(std::string Executable, xr_array<MapInput, 2> Maps, bool Native, bool Snapshots)
		: Executable(std::move(Executable)), Maps(std::move(Maps)), Native(Native), Snapshots(Snapshots)
	{
	}

	void RunGameplay()
	{
		auto Worker = Start({0, 1}, "gameplay", true);
		const auto Grid = ArenaWalkGrid::Grid::Read(ReadAsset(fs::path("gamedata") / "levels" /
			Utf8Path(Maps[0].Directory) / "level.ai"));
		Require(Grid && !Grid->GetNodes().empty(), "worker gameplay requires a walk grid");
		const auto First = ArrivalPose(*Grid, 1);
		u32 CompanionNode = 0;
		f32 Shortest = std::numeric_limits<f32>::infinity();
		for (u32 Node = 2; Node <= Grid->GetNodes().size(); ++Node)
		{
			const auto Candidate = ArrivalPose(*Grid, Node);
			const f32 Distance = std::hypot(Candidate.X - First.X, Candidate.Z - First.Z);
			if (Distance >= 3.f && Distance < Shortest && std::abs(Candidate.Y - First.Y) < .20f)
			{
				Shortest = Distance;
				CompanionNode = Node;
			}
		}
		Require(CompanionNode != 0, "source gameplay arena needs two same-height walk nodes at least three metres apart");
		const auto Second = ArrivalPose(*Grid, CompanionNode);
		const f32 FirstYaw = std::atan2(First.X - Second.X, Second.Z - First.Z);
		const f32 Yaws[]{FirstYaw, FirstYaw + std::numbers::pi_v<f32>};
		const SurvivorPose Starts[]{First, Second};
		const TransferSubject Subjects[]{Traveller, Companion};
		GameplayAddress Bodies[2]{};
		u32 RequestId = 0;
		for (std::size_t Index = 0; Index < 2; ++Index)
		{
			SurvivorSnapshot Snapshot;
			Snapshot.Health = 1.f;
			Snapshot.Pose = Starts[Index];
			Snapshot.Pose->Yaw = Yaws[Index];
			const auto Bytes = EncodeSurvivorSnapshot(Snapshot);
			const WorkerCommand Grant{Subjects[Index], 0, WorkerOperation::Activate, {Worker.Identity(), 1}, 0, InitialSnapshot};
			const auto Receipt = Bytes ? Worker.Exchange(Grant, ExchangeDeadlineMs, *Bytes) : std::nullopt;
			Require(Receipt && Receipt->Reply.Accepted && Receipt->Reply.Body, "native activation did not return a worker body generation");
			Bodies[Index] = {Grant.Subject, Grant.Lease, *Receipt->Reply.Body, 1, 0, GameplayOperation::BindInput};
		}
		Require(Bodies[0].Body.ObjectId != Bodies[1].Body.ObjectId, "both gameplay grants selected the same actor");
		const auto Send = [&](GameplayAddress Address, GameplayOperation Operation, UserCommand Input = {}) {
			Address.Operation = Operation;
			Address.RequestId = ++RequestId;
			if (Operation == GameplayOperation::ReadActor)
			{
				Address.ConnectionEpoch = 0;
			}
			Require(Worker.BeginGameplay({Address, Input}, ExchangeDeadlineMs), "could not begin native gameplay request");
			for (;;)
			{
				auto Progress = Worker.PollGameplay();
				if (Progress.Status != WorkerExchangeStatus::Pending)
				{
					Require(Progress.Status == WorkerExchangeStatus::Completed && Progress.Result, "native gameplay exchange failed");
					return *Progress.Result;
				}
				SDL_Delay(1);
			}
		};
		const auto Read = [&](GameplayAddress Address) {
			const auto Reply = Send(Address, GameplayOperation::ReadActor);
			Require(Reply.Snapshot && Reply.Snapshot->Alive, "the native actor did not yield a live post-tick snapshot");
			return *Reply.Snapshot;
		};
		for (const auto& Body : Bodies)
		{
			Require(Send(Body, GameplayOperation::BindInput).Accepted, "native actor did not bind its connection");
		}
		auto WrongBody = Bodies[0];
		WrongBody.Body.ObjectId = Bodies[1].Body.ObjectId;
		auto WrongLease = Bodies[0];
		++WrongLease.Lease.Generation;
		auto WrongEpoch = Bodies[0];
		++WrongEpoch.ConnectionEpoch;
		for (const auto& Wrong : {WrongBody, WrongLease, WrongEpoch})
		{
			Require(!Send(Wrong, GameplayOperation::SubmitInput, {1, 0, 127, 0, 0, 0, 0}).Accepted,
				"native actor admitted input from the wrong body, lease or epoch");
		}
		const auto Distance = [](const ActorSnapshot& A, const ActorSnapshot& B) {
			return std::hypot(A.Position[0] - B.Position[0], A.Position[2] - B.Position[2]);
		};
		SDL_Delay(500); // Let both actors settle on the floor before measuring movement.
		for (std::size_t Index = 0; Index < 2; ++Index)
		{
			const std::size_t Other = 1 - Index;
			const auto StartPose = Read(Bodies[Index]);
			const auto OtherPose = Read(Bodies[Other]);
			constexpr f32 UnitsPerRadian = 65536.f / (2.f * std::numbers::pi_v<f32>);
			UserCommand Input{1, 0, 127, 0, static_cast<u16>(std::lround(Yaws[Index] * UnitsPerRadian)), 1024, 0};
			const u64 Deadline = SDL_GetTicks() + 4000;
			for (;;)
			{
				Require(SDL_GetTicks() < Deadline, "worker-owned input did not move its actor on the source floor");
				Require(Send(Bodies[Index], GameplayOperation::SubmitInput, Input).Accepted, "native actor rejected a newer command");
				const auto Moved = Read(Bodies[Index]);
				Require(IsSequenceNewer(Moved.Tick, StartPose.Tick) && Moved.LastAppliedInput == Input.Sequence &&
					std::abs(Moved.Pitch - .098175f) < .01f, "snapshot did not observe the applied input on a later tick");
				if (Distance(StartPose, Moved) > .20f)
				{
					break;
				}
				++Input.Sequence;
				SDL_Delay(15);
			}
			auto Older = Input;
			--Older.Sequence;
			Require(!Send(Bodies[Index], GameplayOperation::SubmitInput, Input).Accepted &&
				!Send(Bodies[Index], GameplayOperation::SubmitInput, Older).Accepted &&
				Distance(OtherPose, Read(Bodies[Other])) < .12f, "a replay, old command or input on another body took effect");
			SDL_Delay(700);
			const auto Settled = Read(Bodies[Index]);
			SDL_Delay(150);
			const auto Neutral = Read(Bodies[Index]);
			Require(IsSequenceNewer(Neutral.Tick, Settled.Tick) && Neutral.LastAppliedInput == Input.Sequence &&
				Distance(Neutral, Settled) < .08f, "expired native input did not return to neutral");
			std::printf("COOP-003 native gameplay phase=verified actor=%zu body=%u generation=%u tick=%u pid=%llu\n",
				Index, static_cast<unsigned>(Bodies[Index].Body.ObjectId), Bodies[Index].Body.Generation, Neutral.Tick, Pid(Worker));
		}
		const auto Batch = [&](xr_span<const MapGameplayInput> Inputs) {
			const MapGameplayKey Key{Traveller.World, Worker.Identity(), ++RequestId};
			Require(Worker.BeginMapGameplay(Key, Inputs, ExchangeDeadlineMs), "could not begin native map gameplay exchange");
			for (;;)
			{
				auto Progress = Worker.PollMapGameplay();
				if (Progress.Status != WorkerExchangeStatus::Pending)
				{
					Require(Progress.Status == WorkerExchangeStatus::Completed && Progress.Result && Progress.Result->Capture,
						"native map gameplay exchange failed");
					return *Progress.Result->Capture;
				}
				SDL_Delay(1);
			}
		};
		const auto PoseOf = [](const MapGameplayCapture& Capture, const GameplayAddress& Address) {
			const MapActor Identity{Address.Subject.Profile, Address.Lease.Generation, Address.Body};
			const auto Actors = Capture.Actors();
			const auto Found = std::ranges::find(Actors, Identity, &MapActorSample::Actor);
			Require(Found != Actors.end() && Found->State.Alive && Found->State.Tick == Capture.Tick,
				"native map capture did not contain the body on the shared tick");
			return Found->State;
		};
		const auto StartMap = Batch({});
		Require(StartMap.Count == 2 && !StartMap.StagedInputs, "native map baseline needs exactly the two survivors");
		const ActorSnapshot Origins[]{PoseOf(StartMap, Bodies[0]), PoseOf(StartMap, Bodies[1])};
		MapGameplayInput Inputs[2];
		// Move back toward the original spawn points after the single-body checks.
		constexpr f32 UnitsPerRadian = 65536.f / (2.f * std::numbers::pi_v<f32>);
		for (u32 Index = 0; Index < 2; ++Index)
		{
			const auto& Body = Bodies[Index];
			const auto Turn = static_cast<u16>(std::lround((Yaws[Index] + std::numbers::pi_v<f32>) * UnitsPerRadian));
			Inputs[Index] = {{Body.Subject.Profile, Body.Lease.Generation, Body.Body}, Body.ConnectionEpoch,
				{1000u * (Index + 1), 0, 127, 0, Turn, static_cast<s16>(Index ? -2048 : 2048), 0}};
		}
		const u64 BatchDeadline = SDL_GetTicks() + 4000;
		u32 PreviousTick = StartMap.Tick;
		u32 BothMoved = 0;
		for (;;)
		{
			Require(SDL_GetTicks() < BatchDeadline, "batched commands did not move both worker-owned actors");
			const auto Current = Batch(Inputs);
			Require(Current.Count == 2 && Current.StagedInputs == 3 && IsSequenceNewer(Current.Tick, PreviousTick),
				"native map capture did not acknowledge both commands on a new shared tick");
			PreviousTick = Current.Tick;
			bool Moved[2]{};
			for (u32 Index = 0; Index < 2; ++Index)
			{
				const auto Pose = PoseOf(Current, Bodies[Index]);
				Require(Pose.LastAppliedInput == Inputs[Index].Command.Sequence &&
					std::abs(Pose.Pitch - Inputs[Index].Command.Pitch / UnitsPerRadian) < .01f,
					"native map capture did not reflect the batch applied to the correct actor");
				Moved[Index] = Distance(Origins[Index], Pose) > .20f;
			}
			if (Moved[0] && Moved[1])
			{
				BothMoved = Current.Tick;
				break;
			}
			++Inputs[0].Command.Sequence;
			++Inputs[1].Command.Sequence;
			SDL_Delay(15);
		}
		++Inputs[0].ConnectionEpoch;
		++Inputs[1].Command.Sequence;
		const auto Mixed = Batch(Inputs);
		Require(Mixed.StagedInputs == 2 && PoseOf(Mixed, Bodies[0]).LastAppliedInput == Inputs[0].Command.Sequence &&
			PoseOf(Mixed, Bodies[1]).LastAppliedInput == Inputs[1].Command.Sequence,
			"a stale epoch interfered with another actor's valid input");
		Require(!Batch(Inputs).StagedInputs, "a replayed batch renewed an input");
		const WorkerCommand Fence{Bodies[0].Subject, 1, WorkerOperation::Fence, Bodies[0].Lease, 0, 0};
		const auto Fenced = Worker.Exchange(Fence, ExchangeDeadlineMs);
		const auto Remaining = Batch({});
		Require(Fenced && Fenced->Reply.Accepted && Remaining.Count == 1 && IsSequenceNewer(Remaining.Tick, BothMoved),
			"the post-fence roster did not fall to one survivor");
		(void)PoseOf(Remaining, Bodies[1]);
		std::printf("COOP-003 native map gameplay phase=verified tick=%u first=%u second=%u remaining_tick=%u pid=%llu\n",
			BothMoved, static_cast<unsigned>(Bodies[0].Body.ObjectId), static_cast<unsigned>(Bodies[1].Body.ObjectId),
			Remaining.Tick, Pid(Worker));
		Require(Worker.Stop() == 0, "native gameplay worker did not stop cleanly");
	}

	void RunSplit()
	{
		auto Source = Start({0, 1}, "split");
		auto Target = Start({1, 1}, "split");
		CoordinatorTransfer Moving(Traveller, {Source.Identity(), 1}, InitialSnapshot, InitialPayload());
		CoordinatorTransfer Staying(Companion, {Source.Identity(), 1}, InitialSnapshot, InitialPayload());
		const auto StayGrant = Staying.State().NextCommand();
		Require(StayGrant && Send(Staying, Source, WorkerOperation::Activate).Accepted, "could not place companion on source");
		(void)Send(Moving, Source, WorkerOperation::Activate);
		Require(Moving.State().Begin(1, Target.Identity(), std::numeric_limits<u32>::max()), "could not request invalid arrival fixture");
		Require(!Send(Moving, Target, WorkerOperation::Prepare).Accepted && Moving.State().CanPublish(Traveller, {Source.Identity(), 1}),
			"invalid arrival affected the source worker");
		Cross(Moving, Source, Target, 2);
		const auto StillThere = Exchange(Staying, Source, *StayGrant).Reply;
		Require(StillThere.Accepted && StillThere.Command == *StayGrant && Staying.State().CanPublish(Companion, StayGrant->Lease) &&
			Moving.LastCommit() && Moving.State().CanPublish(Traveller, Moving.LastCommit()->Destination), "split workers did not retain both leases");
		std::printf("COOP-003 split source_pid=%llu target_pid=%llu\n", Pid(Source), Pid(Target));
		if (Native && !Snapshots)
		{
			const auto TravellerGrant = WorkerCommand{Traveller, Moving.LastCommit()->Transfer, WorkerOperation::Activate,
				Moving.LastCommit()->Destination, Moving.LastCommit()->Arrival, Moving.LastCommit()->Snapshot};
			WaitForCombat(Source, Target);
			Require(Exchange(Staying, Source, *StayGrant).Reply.Accepted && Exchange(Moving, Target, TravellerGrant).Reply.Accepted,
				"both split leases must stay active through autonomous combat");
			for (const auto* Worker : {&Source, &Target})
			{
				std::printf("COOP-003 native combat map=%s pid=%llu\n", Maps[Worker->Identity().Map].Directory.c_str(), Pid(*Worker));
			}
		}
		Cross(Moving, Target, Source, 3);
		if (Snapshots)
		{
			TraceSnapshot("round-trip", Source, Target);
		}
		Require(Moving.State().CommittedMap() == Source.Identity().Map && Exchange(Staying, Source, *StayGrant).Reply.Accepted, "survivors did not reunite");
		std::puts("COOP-003 reunion passed");
	}

	void RunFailure(bool AfterCommit)
	{
		const char* Stage = AfterCommit ? "after" : "before";
		auto Source = Start({0, 1}, Stage);
		auto Target = Start({1, 1}, Stage);
		CoordinatorTransfer Moving(Traveller, {Source.Identity(), 1}, InitialSnapshot, InitialPayload());
		(void)Send(Moving, Source, WorkerOperation::Activate);
		const auto Frozen = PrepareAndFence(Moving, Source, Target, 1);
		std::optional<WorkerReply> OldReply;
		if (AfterCommit)
		{
			Require(Moving.Commit(), "could not commit transfer before fault injection");
			const auto Grant = Moving.State().NextCommand();
			Require(Grant && Grant->Operation == WorkerOperation::Activate, "committed transfer did not issue destination grant");
			OldReply = Exchange(Moving, Target, *Grant).Reply;
			Require(OldReply->Accepted, "destination did not activate before acknowledgement loss");
		}
		const auto ExitCode = Target.ForceStop(StopDeadlineMs);
		Require(ExitCode && *ExitCode != 0 && Moving.State().WorkerStopped(Target.Identity()), "could not confirm the stopped destination process");
		if (AfterCommit)
		{
			auto Replacement = Start({1, 2}, Stage);
			Require(Moving.LastCommit() && Moving.State().RestoreOn(Replacement.Identity()) && !ReceiveReply(Moving.State(), Target.Identity(), EncodeReply(*OldReply)),
				"delayed activation reply changed the replacement lease");
			const auto Restored = Send(Moving, Replacement, WorkerOperation::Activate);
			Require(Moving.State().CommittedMap() == 1 && Restored.Command.Snapshot == Moving.LastCommit()->Snapshot &&
				Restored.Command.Arrival == Maps[1].Arrival && Moving.State().CanPublish(Traveller, Restored.Command.Lease),
				"committed destination was not recovered");
			if (Snapshots)
			{
				CheckRecovered(Moving, Replacement, Restored.Command);
				TraceSnapshot("after-commit", Target, Replacement);
			}
			std::printf("COOP-003 fault after-commit stopped_pid=%llu exit=%d recovery_pid=%llu recovery_map=1\n",
				Pid(Target), *ExitCode, Pid(Replacement));
		}
		else
		{
			const auto Restored = Send(Moving, Source, WorkerOperation::Activate);
			Require(!Moving.LastCommit() && Moving.State().CommittedMap() == 0 && Restored.Command.Snapshot == Frozen.FrozenSnapshot &&
				Restored.Command.Arrival == 0 && Restored.Command.Lease.Generation > 1 && Moving.State().CanPublish(Traveller, Restored.Command.Lease),
				"uncommitted source was not recovered");
			if (Snapshots)
			{
				CheckRecovered(Moving, Source, Restored.Command);
				TraceSnapshot("before-commit", Target, Source);
			}
			std::printf("COOP-003 fault before-commit stopped_pid=%llu exit=%d recovery_pid=%llu recovery_map=0\n",
				Pid(Target), *ExitCode, Pid(Source));
		}
	}

	void WriteRestartJournal(const fs::path& File, bool AfterCommit)
	{
		Require(!fs::exists(File), "the restart fixture needs a new journal file");
		const char* Stage = AfterCommit ? "restart-write-after" : "restart-write-before";
		auto Source = Start({0, 1}, Stage);
		auto Target = Start({1, 1}, Stage);
		CoordinatorTransfer Moving(Traveller, {Source.Identity(), 1}, InitialSnapshot, InitialPayload(), File);
		Require(Moving.SaveLease(), "the initial survivor checkpoint must reach disk before activation");
		(void)Send(Moving, Source, WorkerOperation::Activate);
		(void)PrepareAndFence(Moving, Source, Target, 1);
		if (AfterCommit)
		{
			Require(Moving.Commit(), "the destination commit did not reach disk");
		}

		// Stop both owned workers before exiting this coordinator at the cut point.
		Require(Source.ForceStop(StopDeadlineMs).has_value() && Target.ForceStop(StopDeadlineMs).has_value(),
			"the old workers must stop before another coordinator takes ownership");
		std::printf("COOP-003 restart phase=saved cut=%s map=%u coordinator=%llu source=%llu target=%llu\n",
			AfterCommit ? "after" : "before", Moving.State().CommittedMap(), CoopWorkerStdio::ProcessId(), Pid(Source), Pid(Target));
	}

	void RecoverRestartJournal(const fs::path& File, bool AfterCommit)
	{
		auto Saved = ReadTransferJournal(File, Traveller);
		const u32 ExpectedMap = AfterCommit ? 1 : 0;
		Require(Saved && Saved->Commit.has_value() == AfterCommit && Saved->Recovery.Owner.Worker.Map == ExpectedMap &&
			Saved->Recovery.Transfer == 1 && Saved->Recovery.Snapshot > InitialSnapshot,
			"the new coordinator did not load the last owner and fenced snapshot from disk");
		const auto Previous = Saved->Recovery.Owner.Worker;
		Require(Previous.Incarnation < std::numeric_limits<u64>::max(), "saved worker incarnation is exhausted");
		const MapWorker ReplacementIdentity{Previous.Map, Previous.Incarnation + 1};
		CoordinatorTransfer Moving(std::move(*Saved), File);
		Require(Moving.State().RestoreOn(ReplacementIdentity), "reloading the journal could not grant a replacement lease");
		Require(Moving.SaveLease(), "the replacement grant must reach disk before activation");
		auto Replacement = Start(ReplacementIdentity, AfterCommit ? "restart-read-after" : "restart-read-before");
		const auto Restored = Send(Moving, Replacement, WorkerOperation::Activate);
		Require(Moving.State().CanPublish(Traveller, Restored.Command.Lease), "the recovered worker did not acquire the new lease");
		CheckRecovered(Moving, Replacement, Restored.Command);
		std::printf("COOP-003 restart phase=recovered cut=%s map=%u coordinator=%llu worker=%llu incarnation=%llu\n",
			AfterCommit ? "after" : "before", Moving.State().CommittedMap(), CoopWorkerStdio::ProcessId(), Pid(Replacement),
			static_cast<unsigned long long>(Replacement.Identity().Incarnation));
	}

private:
	static unsigned long long Pid(const WorkerProcess& Worker) noexcept { return static_cast<unsigned long long>(Worker.Pid()); }

	WorkerProcess Start(MapWorker Identity, const char* Stage, bool Gameplay = false) const
	{
		const auto& Input = Maps[Identity.Map];
		if (Native)
		{
			const auto Overlay = NativeOverlay(Stage, Identity);
			Require(fs::create_directory(Overlay), "could not create isolated native worker overlay");
			const char* ProbeOptions[]{Snapshots ? "-coop_map_worker_transfer_probe" : "-coop_map_worker_stalker_probe",
				"-coop_map_worker_pose_probe"};
			const bool CheckPose = Snapshots && Identity.Map == 0 && xr_string_view(Stage) != "split";
			const NativeWorkerLaunch Launch(Executable.c_str(), Identity, Input.Directory, Overlay.c_str(),
				xr_span(ProbeOptions).first(Gameplay ? 0 : (CheckPose ? 2 : 1)));
			return WorkerProcess(Identity, Launch.Get(), 5000);
		}
		const auto Index = std::to_string(Identity.Map);
		const auto Incarnation = std::to_string(Identity.Incarnation);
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

	SnapshotPayload InitialPayload() const
	{
		if (!Snapshots)
		{
			return {};
		}
		auto Bytes = EncodeSurvivorSnapshot(ProbeSnapshot(Native, false));
		Require(Bytes.has_value(), "could not encode fixture survivor");
		return std::move(*Bytes);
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

	void CheckRecovered(const CoordinatorTransfer& Transfer, WorkerProcess& Process, const WorkerCommand& Grant) const
	{
		const WorkerCommand Fence{Grant.Subject, Grant.Transfer + 1, WorkerOperation::Fence, Grant.Lease, 0, 0};
		const auto Restored = VerifyCapture(Exchange(Transfer, Process, Fence));
		const auto Source = DecodeSurvivorSnapshot(Transfer.Snapshot());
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

	WorkerExchange Exchange(const CoordinatorTransfer& Transfer, WorkerProcess& Process, const WorkerCommand& Command) const
	{
		Require(Process.Pid() != 0, "could not start owned map worker");
		xr_span<const u8> Payload;
		if (Snapshots && Command.Operation == WorkerOperation::Activate)
		{
			const auto Recovery = Transfer.State().RecoveryState();
			Require(Recovery && Recovery->Subject == Command.Subject && Recovery->Snapshot == Command.Snapshot,
				"no retained bytes for the requested survivor snapshot");
			Payload = Transfer.Snapshot();
		}
		const auto Result = Process.Exchange(Command, ExchangeDeadlineMs, Payload);
		Require(Result && Result->Reply.Command == Command, "worker reply was missing or did not match its command");
		return *Result;
	}

	WorkerReply Send(CoordinatorTransfer& Transfer, WorkerProcess& Process, WorkerOperation Operation)
	{
		const auto Command = Transfer.State().NextCommand();
		Require(Command && Command->Operation == Operation, "unexpected coordinator phase");
		const auto Before = SDL_GetTicks();
		const auto Result = Exchange(Transfer, Process, *Command);
		if (Snapshots && Operation == WorkerOperation::Fence)
		{
			VerifyCapture(Result);
			const auto Replay = Exchange(Transfer, Process, *Command);
			Require(Replay.Reply.FrozenSnapshot == Result.Reply.FrozenSnapshot && Replay.Payload == Result.Payload,
				"repeated fence changed the captured snapshot");
		}
		if (!Transfer.Accept(Process.Identity(), Result))
		{
			if (Operation == WorkerOperation::Fence)
			{
				std::puts("COOP-003 restart phase=missing");
			}
			Require(false, "coordinator rejected the bound worker reply or could not save the frozen source");
		}
		std::printf("COOP-003 exchange pid=%llu map=%u incarnation=%llu operation=%u elapsed_ms=%llu\n", Pid(Process),
			Process.Identity().Map, static_cast<unsigned long long>(Process.Identity().Incarnation), static_cast<unsigned>(Operation),
			static_cast<unsigned long long>(SDL_GetTicks() - Before));
		return Result.Reply;
	}

	WorkerReply PrepareAndFence(CoordinatorTransfer& Transfer, WorkerProcess& Source, WorkerProcess& Target, u64 Id)
	{
		Require(Source.Pid() && Target.Pid() && Source.Pid() != Target.Pid(), "maps must run in two distinct worker processes");
		Require(Transfer.State().Begin(Id, Target.Identity(), Maps[Target.Identity().Map].Arrival) &&
			Send(Transfer, Target, WorkerOperation::Prepare).Accepted, "target arrival could not be prepared");
		const auto Frozen = Send(Transfer, Source, WorkerOperation::Fence);
		Require(Transfer.State().Phase() == TransferPhase::AwaitingCommit && Transfer.State().CommittedMap() == Source.Identity().Map,
			"source did not fence before ownership commit");
		return Frozen;
	}

	void Cross(CoordinatorTransfer& Transfer, WorkerProcess& Source, WorkerProcess& Target, u64 Id)
	{
		PrepareAndFence(Transfer, Source, Target, Id);
		Require(Transfer.Commit(), "could not commit transfer");
		(void)Send(Transfer, Target, WorkerOperation::Activate);
	}

	std::string Executable;
	xr_array<MapInput, 2> Maps;
	bool Native;
	bool Snapshots;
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
		if (Count == 2 && Mode.starts_with("--gameplay-"))
		{
			return GameplayFixture(Mode);
		}
		if (Count == 2 && Mode.starts_with("--map-gameplay-"))
		{
			return MapGameplayFixture(Mode);
		}
		if (Count == 2 && (Mode == "--synthetic-gameplay" || Mode == "--synthetic-map-gameplay"))
		{
			Require(SDL_Init(0), "unable to initialize the process runtime");
			const struct GameplaySdlGuard { ~GameplaySdlGuard() { SDL_Quit(); } } Sdl;
			const auto Program = fs::absolute(Utf8Path(Args[0])).u8string();
			if (Mode == "--synthetic-map-gameplay")
			{
				CheckMapGameplayProcess(reinterpret_cast<const char*>(Program.c_str()));
			}
			else
			{
				CheckGameplayProcess(reinterpret_cast<const char*>(Program.c_str()));
			}
			return 0;
		}
		const bool NativeJournal = Count == 7 && Mode == "--native-journal";
		const bool FixtureJournal = Count == 4 && Mode == "--synthetic-journal";
		const bool JournalMode = NativeJournal || FixtureJournal;
		const bool Fixture = FixtureJournal || (Count == 2 && (Mode == Synthetic || Mode == "--synthetic-snapshots"));
		const bool NativeGameplay = Count == 5 && Mode == "--native-gameplay";
		const bool Native = NativeJournal || NativeGameplay || (Count == 5 && (Mode == "--native" || Mode == "--native-snapshots"));
		const bool Snapshots = JournalMode || Mode == "--native-snapshots" || Mode == "--synthetic-snapshots";
		Require(Fixture || Native || (Count == 6 && xr_string_view(Args[1]) == "--maps"),
			"usage: CoopWorkerProbe --native, --native-snapshots or --native-gameplay <server> <source-map> <target-map>; "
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
		if (NativeGameplay)
		{
			Check.RunGameplay();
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

