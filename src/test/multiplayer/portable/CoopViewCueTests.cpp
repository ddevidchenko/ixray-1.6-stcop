#include "CoopViewCue.h"
#include "CoopWorkerEndpoint.h"
#include "CoopWorkerIpc.h"

#include <algorithm>
#include <bit>
#include <cstdio>
#include <limits>
#include <string>
#include <type_traits>
#include <utility>

namespace CoopViewCueTests
{
namespace
{
using namespace Multiplayer;
using namespace Multiplayer::Coop;
using namespace Multiplayer::Coop::Ipc;

constexpr WorldIdentity World{0x0102030405060708, 41};
constexpr MapWorker Swamps{1, 5};
constexpr MapGameplayKey Key{World, Swamps, 42};

bool Expect(const char* Step, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Step);
	}
	return Passed;
}

ViewEffectorCue Cue(xr_string_view Section, f32 Scale = 1.f)
{
	return {*EffectorSection::Parse(Section), Scale};
}

ViewCues Cues(std::initializer_list<ViewEffectorCue> Items)
{
	ViewCues Result;
	for (const auto& Item : Items)
	{
		(void)Result.Record(Item);
	}
	return Result;
}

static_assert(!std::is_same_v<EffectorSection, PortalName>, "an effector section is not a portal name");
static_assert(MaxMapGameplayReplyBytes <= std::tuple_size_v<decltype(MapGameplayPacket::Bytes)>,
	"the largest reply fits one packet");
static_assert(MaxMapGameplayRequestBytes <= std::tuple_size_v<decltype(MapGameplayPacket::Bytes)>,
	"the largest request fits one packet");

bool CheckSections()
{
	const std::string Longest(EffectorSection::Capacity - 1, 'a');
	const std::string TooLong(EffectorSection::Capacity, 'a');
	bool Passed = Expect("shipped and dotted effector sections parse and keep their spelling",
		EffectorSection::Parse("controller_control_effector") &&
		EffectorSection::Parse("controller_control_effector")->View() == "controller_control_effector" &&
		EffectorSection::Parse("mod.psy-dog_2") && EffectorSection::Parse(Longest));
	for (const xr_string_view Bad : {xr_string_view{}, xr_string_view{TooLong}, xr_string_view{"a b"}, xr_string_view{"[x]"},
		xr_string_view{"a=b"}, xr_string_view{"a;b"}, xr_string_view{"a/b"}, xr_string_view{"\xC3\xA9"}})
	{
		Passed &= Expect("an effector section outside the config charset or capacity is rejected", !EffectorSection::Parse(Bad));
	}
	return Passed;
}

bool CheckCues()
{
	bool Passed = Expect("a cue scales its effector by a positive factor up to one",
		Cue("a", 1.f).Valid() && Cue("a", .01f).Valid());
	for (const f32 Bad : {0.f, -.5f, 1.0001f, std::numeric_limits<f32>::quiet_NaN(), std::numeric_limits<f32>::infinity()})
	{
		Passed &= Expect("a zero, negative, oversized or non-finite scale is not a cue", !Cue("a", Bad).Valid());
	}
	return Passed;
}

bool CheckQueue()
{
	ViewCues Pending;
	bool Passed = Expect("an empty queue has no cues", Pending.View().empty());
	Passed &= Expect("an invalid cue is refused without taking a slot", !Pending.Record(Cue("a", 0.f)) && Pending.View().empty());
	for (const char* Section : {"a", "b", "c", "d"})
	{
		Passed &= Expect("the queue keeps a tick's first cues", Pending.Record(Cue(Section)));
	}
	Passed &= Expect("a full queue refuses later cues", !Pending.Record(Cue("e")));
	const auto Taken = std::exchange(Pending, {});
	Passed &= Expect("cues keep the order the monsters recorded them",
		Taken.View().size() == MaxViewCues && Taken == Cues({Cue("a"), Cue("b"), Cue("c"), Cue("d")}) &&
		Taken.View().front().Effector.View() == "a" && Taken.View().back().Effector.View() == "d");
	return Passed && Expect("taking the cues empties the queue for the next tick", Pending.View().empty() && Pending.Record(Cue("e")));
}

std::size_t CueRecordOffset(u8 Count, std::size_t Portals, std::size_t Record)
{
	return Count * MapActorSampleSize + Portals * MapPortalSampleSize + Record * MapViewCueSize;
}

void PatchScale(MapGameplayPacket& Packet, std::size_t Offset, f32 Scale)
{
	const auto Bytes = std::bit_cast<xr_array<u8, sizeof(f32)>>(Scale);
	std::ranges::copy(Bytes, Packet.Bytes.begin() + Offset + 1 + EffectorSection::Capacity);
}

bool CheckWire()
{
	const MapGameplayRequest Request{Key, 0};
	MapGameplayCapture Capture{7, 0, 3};
	Capture.Roster[0] = {{117, 12, {1, 21, 13}}, {.Tick = 7, .Alive = true}, PortalName::Parse("exit_A")};
	Capture.Roster[0].Cues = Cues({Cue("controller_control_effector"), Cue("pseudogigant_threaten_effector", .25f)});
	Capture.Roster[1] = {{118, 13, {2, 22, 1}}, {.Tick = 7, .Alive = true}};
	Capture.Roster[2] = {{119, 14, {3, 23, 2}}, {.Tick = 7, .Alive = false}};
	Capture.Roster[2].Cues = Cues({Cue("psy_dog_phantom_appear_effector")});
	const auto Frame = EncodeMapGameplayReply({Key, Capture});
	const auto Decoded = Frame ? DecodeMapGameplayReply(Frame->Header, Request, Frame->Payload()) : std::nullopt;
	if (!Expect("view cues travel after the other sidecars, with a dead survivor's last cue kept",
		Frame && Frame->Size == CueRecordOffset(3, 1, 3) && Decoded && Decoded->Capture &&
		std::ranges::equal(Decoded->Capture->Actors(), Capture.Actors())))
	{
		return false;
	}
	const auto Reject = [&](const MapGameplayPacket& Packet) { return !DecodeMapGameplayReply(Packet.Header, Request, Packet.Payload()); };
	bool Passed = Expect("a truncated cue record is rejected",
		!DecodeMapGameplayReply(Frame->Header, Request, Frame->Payload().first(Frame->Size - 1)));
	auto Broken = *Frame;
	Broken.Bytes[CueRecordOffset(3, 1, 0)] = 3;
	Passed &= Expect("a cue for a roster slot outside the capture is rejected", Reject(Broken));
	Broken = *Frame;
	Broken.Bytes[CueRecordOffset(3, 1, 0) + 1] = '/';
	Passed &= Expect("a cue naming a section outside the charset is rejected", Reject(Broken));
	Broken = *Frame;
	Broken.Bytes[CueRecordOffset(3, 1, 0) + EffectorSection::Capacity] = 'x';
	Passed &= Expect("a cue name must end in zero padding", Reject(Broken));
	Broken = *Frame;
	Broken.Bytes[CueRecordOffset(3, 1, 0) + 1] = 0;
	Passed &= Expect("a cue cannot name an empty section", Reject(Broken));
	for (const f32 Bad : {0.f, 2.f, std::numeric_limits<f32>::quiet_NaN()})
	{
		Broken = *Frame;
		PatchScale(Broken, CueRecordOffset(3, 1, 1), Bad);
		Passed &= Expect("a cue with a scale outside (0, 1] is rejected", Reject(Broken));
	}
	Broken = *Frame;
	Broken.Header[45] = 2;
	Passed &= Expect("a cue count that disagrees with the payload is rejected", Reject(Broken));

	Capture.Roster[0].Cues = Cues({Cue("a"), Cue("b"), Cue("c"), Cue("d")});
	const auto Full = EncodeMapGameplayReply({Key, Capture});
	if (!Expect("a survivor can carry a full cue queue", Full.has_value()))
	{
		return false;
	}
	Broken = *Full;
	Broken.Bytes[CueRecordOffset(3, 1, 4)] = 0;
	Passed &= Expect("one survivor cannot carry more cues than its queue holds", Reject(Broken));

	const auto Empty = EncodeMapGameplayReply({Key, {}});
	if (!Empty)
	{
		return false;
	}
	Broken = *Empty;
	Broken.Header[45] = 1;
	Passed &= Expect("a reply without a capture carries no cue count", Reject(Broken));
	const auto Inputs = EncodeMapGameplayRequest(Key, {});
	if (!Inputs)
	{
		return false;
	}
	auto Header = Inputs->Header;
	Header[45] = 1;
	Passed &= Expect("a request carries no cue count", !DecodeMapGameplayRequest(Header));

	MapGameplayCapture Largest{9, 0, MaxWorkerSurvivors};
	for (u8 Index = 0; Index < MaxWorkerSurvivors; ++Index)
	{
		Largest.Roster[Index] = {{100u + Index, 33, {Index, 123, 14}}, {.Tick = 9, .Alive = true}, PortalName::Parse("exit_A")};
		Largest.Roster[Index].Cues = Cues({Cue("a"), Cue("b"), Cue("c"), Cue("d")});
	}
	const auto Packed = EncodeMapGameplayReply({Key, Largest});
	const auto Unpacked = Packed ? DecodeMapGameplayReply(Packed->Header, Request, Packed->Payload()) : std::nullopt;
	return Passed && Expect("a full roster with full cue queues fits one reply",
		Packed && Packed->Header[45] == MaxWorkerSurvivors * MaxViewCues && Unpacked && Unpacked->Capture &&
		std::ranges::equal(Unpacked->Capture->Actors(), Largest.Actors()));
}

class CueBackend final : public IWorkerSurvivors
{
public:
	std::optional<u32> CompletedGameplayTick() const noexcept override { return Tick; }
	bool Restore(const WorkerCommand&, xr_span<const u8>) noexcept override { return true; }
	std::optional<SnapshotPayload> CaptureAndRemove(const WorkerCommand&) noexcept override { return SnapshotPayload{1}; }
	std::optional<Multiplayer::EntityRef> BodyFor(const WorkerCommand& Command) noexcept override
	{
		return Multiplayer::EntityRef{static_cast<u16>(Command.Subject.Profile), 1, Command.Subject.Life};
	}
	bool ApplyGameplay(const GameplayRequest& Request, GameplayReply& Reply) noexcept override
	{
		if (Request.Address.Operation != GameplayOperation::ReadActor)
		{
			return false;
		}
		Reply.Snapshot = ActorSnapshot{.Tick = Tick, .Alive = Request.Address.Subject.Profile != DeadProfile};
		return true;
	}
	ViewCues TakeViewCues(const GameplayAddress& Address) noexcept override
	{
		++Takes[Address.Subject.Profile];
		return std::exchange(Pending[Address.Subject.Profile], {});
	}
	xr_array<ViewCues, 4> Pending{};
	xr_array<u32, 4> Takes{};
	u32 Tick = 0;
	u64 DeadProfile = 0;
};

bool CheckCapture()
{
	CueBackend Backend;
	WorkerEndpoint Endpoint(Swamps);
	Frame Receipt{};
	SnapshotPayload Payload;
	std::size_t Offset = 0;
	const auto Poll = [&](const Frame& Header, xr_span<const u8> Body, std::size_t Limit) {
		return Endpoint.Poll(83, [&](xr_span<u8> Output) {
			const auto Segment = Offset < FrameSize ? xr_span<const u8>(Header).subspan(Offset) : Body.subspan(Offset - FrameSize);
			const auto Count = std::min({Output.size(), Segment.size(), Limit});
			std::ranges::copy(Segment.first(Count), Output.begin());
			Offset += Count;
			return Count ? PipeRead{PipeStatus::Data, Count} : PipeRead{PipeStatus::Idle};
		}, [&](const Frame& Reply, xr_span<const u8> Bytes) {
			Receipt = Reply;
			Payload.assign(Bytes.begin(), Bytes.end());
			return true;
		}, Backend);
	};
	const auto Send = [&](const Frame& Header, xr_span<const u8> Body = {}) {
		Offset = 0;
		const auto First = Poll(Header, Body, FrameSize);
		return First == WorkerPoll::Waiting ? Poll(Header, Body, Body.size()) : First;
	};
	const auto Grant = [](u32 Profile) {
		return WorkerCommand{{World, Profile, 1}, 0, WorkerOperation::Activate, {Swamps, 1}, 0, 1};
	};
	const SnapshotPayload Seed{1};
	bool Passed = true;
	for (u32 Profile = 1; Profile <= 3; ++Profile)
	{
		Passed &= Expect("three survivors activate", Send(EncodeCommand(Grant(Profile), 1), Seed) == WorkerPoll::Replied);
	}
	const auto Request = EncodeMapGameplayRequest(Key, {});
	if (!Passed || !Request)
	{
		return false;
	}
	const auto Capture = [&]() -> std::optional<MapGameplayCapture> {
		if (Send(Request->Header, Request->Payload()) != WorkerPoll::Waiting)
		{
			return {};
		}
		++Backend.Tick;
		if (Poll(Request->Header, Request->Payload(), MaxMapGameplayInputBytes) != WorkerPoll::Replied)
		{
			return {};
		}
		const auto Reply = DecodeMapGameplayReply(Receipt, {Key, 0}, Payload);
		return Reply ? Reply->Capture : std::nullopt;
	};
	const auto CuesOf = [](const MapGameplayCapture& Taken, u64 Profile) {
		const auto Sample = std::ranges::find(Taken.Actors(), Profile, [](const MapActorSample& Each) { return Each.Actor.Profile; });
		return Sample == Taken.Actors().end() ? std::optional<ViewCues>{} : std::optional(Sample->Cues);
	};
	Backend.Pending[1] = Cues({Cue("controller_control_effector")});
	Backend.Pending[3] = Cues({Cue("pseudogigant_threaten_effector", .5f), Cue("psy_dog_phantom_appear_effector")});
	Backend.DeadProfile = 3;
	const auto First = Capture();
	Passed &= Expect("each survivor's cues reach the capture once, a dead survivor's included",
		First && CuesOf(*First, 1) == Cues({Cue("controller_control_effector")}) &&
		CuesOf(*First, 2) == ViewCues{} &&
		CuesOf(*First, 3) == Cues({Cue("pseudogigant_threaten_effector", .5f), Cue("psy_dog_phantom_appear_effector")}) &&
		Backend.Takes == xr_array<u32, 4>{0, 1, 1, 1});
	const auto Second = Capture();
	Passed &= Expect("taken cues do not repeat in the next capture",
		Second && CuesOf(*Second, 1) == ViewCues{} && CuesOf(*Second, 3) == ViewCues{});
	const WorkerCommand Fence{{World, 2, 1}, 2, WorkerOperation::Fence, {Swamps, 1}, 0, 0};
	Passed &= Expect("a survivor can fence", Send(EncodeCommand(Fence)) == WorkerPoll::Replied);
	const auto Takes = Backend.Takes[2];
	Backend.Pending[2] = Cues({Cue("a")});
	const auto Third = Capture();
	return Passed && Expect("a fenced survivor's cues are not taken by the map capture",
		Third && !CuesOf(*Third, 2) && Backend.Takes[2] == Takes);
}
}

bool Run()
{
	bool Passed = CheckSections();
	Passed &= CheckCues();
	Passed &= CheckQueue();
	Passed &= CheckWire();
	Passed &= CheckCapture();
	if (Passed)
	{
		std::puts("Co-op view cue checks passed");
	}
	return Passed;
}
}
