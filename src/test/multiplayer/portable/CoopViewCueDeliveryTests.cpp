#include "OutgoingTraffic.h"
#include "ViewCueMessage.h"
#include "ViewCueSend.h"
#include "WirePayload.h"

#include <bit>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

namespace CoopViewCueDeliveryTests
{
namespace
{
using namespace Multiplayer;
using namespace Multiplayer::Coop;

constexpr JoinIdentity Peer{0x0102030405060708, 41, 9};
constexpr EntityRef Body{12, 14, 1};
constexpr u64 MaxAge = 150;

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

std::vector<u8> Encode(const Wire::PlayerViewCues& Message)
{
	xr_array<u8, Wire::MaxMessageSize> Bytes;
	const auto Size = Wire::EncodeViewCues(Message, Bytes);
	return Size ? std::vector<u8>(Bytes.begin(), Bytes.begin() + *Size) : std::vector<u8>{};
}

struct RawCue
{
	std::string Name;
	u32 ScaleBits;
};

u32 Bits(f32 Scale)
{
	return std::bit_cast<u32>(Scale);
}

// Builds a bound frame by hand so the decoder sees records the encoder would never write.
std::vector<u8> Raw(EntityRef Target, u8 Count, std::initializer_list<RawCue> Records, std::size_t Trailing = 0,
	Wire::MessageType Type = Wire::MessageType::ViewCues)
{
	xr_array<u8, Wire::MaxPayloadSize> Payload;
	Wire::PayloadWriter Writer(Payload);
	bool Written = Writer.WriteInteger(Target.ObjectId) && Writer.WriteInteger(Target.Generation) && Writer.WriteInteger(Target.LifeId) &&
		Writer.WriteInteger(Count);
	for (const auto& Record : Records)
	{
		Written = Written && Writer.WriteInteger(static_cast<u16>(Record.Name.size())) &&
			Writer.WriteBytes({reinterpret_cast<const u8*>(Record.Name.data()), Record.Name.size()}) && Writer.WriteInteger(Record.ScaleBits);
	}
	for (std::size_t Index = 0; Index < Trailing; ++Index)
	{
		Written = Written && Writer.WriteInteger(u8{0});
	}
	xr_array<u8, Wire::MaxMessageSize> Frame;
	const auto Size = Written ? Wire::Detail::EncodeBoundMessage(Type, Peer, 5, Writer.Written(), Frame) : std::unexpected(Wire::BoundMessageError::InvalidPayload);
	return Size ? std::vector<u8>(Frame.begin(), Frame.begin() + *Size) : std::vector<u8>{};
}

bool CheckMessage()
{
	const std::string Longest(EffectorSection::Capacity - 1, 'a');
	const Wire::PlayerViewCues Full{Peer, 77, Body, Cues({Cue(Longest, .25f), Cue("b"), Cue("c.d-e", .5f), Cue("f")})};
	const auto Bytes = Encode(Full);
	const auto Frame = Wire::DecodeEnvelope(Bytes);
	bool Passed = Expect("a full frame round-trips the identity, sequence, body and ordered cues",
		Frame && Frame->Header.Type == Wire::MessageType::ViewCues && Wire::DecodeViewCues(Bytes) == Full);
	const Wire::PlayerViewCues Largest{Peer, 79, Body, Cues({Cue(Longest), Cue(Longest), Cue(Longest), Cue(Longest)})};
	const auto LargestBytes = Encode(Largest);
	Passed &= Expect("four cues with the longest sections fill the largest frame",
		LargestBytes.size() == Wire::MaxViewCuesFrameSize && Wire::DecodeViewCues(LargestBytes) == Largest);
	const Wire::PlayerViewCues Single{Peer, 78, Body, Cues({Cue("controller_control_effector", .5f)})};
	Passed &= Expect("a single cue round-trips", Wire::DecodeViewCues(Encode(Single)) == Single);
	Passed &= Expect("view cues travel as live gameplay traffic, not as reliable control",
		GetOutgoingTraffic(Wire::MessageType::ViewCues) == OutgoingTraffic::Snapshot);

	xr_array<u8, Wire::MaxMessageSize> Output;
	Passed &= Expect("a frame needs an assigned body, a bound join and at least one cue",
		!Wire::EncodeViewCues({Peer, 1, {}, Full.Cues}, Output) && !Wire::EncodeViewCues({{}, 1, Body, Full.Cues}, Output) &&
		!Wire::EncodeViewCues({Peer, 1, Body, {}}, Output));
	Passed &= Expect("a frame that does not fit the output is refused",
		!Wire::EncodeViewCues(Full, xr_span(Output).first(Bytes.size() - 1)));

	const Wire::PlayerViewCues Expected{Peer, 5, Body, Cues({Cue("ab", .5f)})};
	Passed &= Expect("a hand-built frame decodes like an encoded one", Wire::DecodeViewCues(Raw(Body, 1, {{"ab", Bits(.5f)}})) == Expected);
	const std::string TooLong(EffectorSection::Capacity, 'a');
	const RawCue Valid{"ab", Bits(1.f)};
	const std::vector<std::vector<u8>> Malformed{
		Raw(Body, 0, {}),
		Raw(Body, 2, {Valid}),
		Raw(Body, 5, {Valid, Valid, Valid, Valid, Valid}),
		Raw(Body, 1, {{"", Bits(1.f)}}),
		Raw(Body, 1, {{TooLong, Bits(1.f)}}),
		Raw(Body, 1, {{"a b", Bits(1.f)}}),
		Raw(Body, 1, {{"\xC3\xA9", Bits(1.f)}}),
		Raw(Body, 1, {{"ab", Bits(0.f)}}),
		Raw(Body, 1, {{"ab", Bits(-.5f)}}),
		Raw(Body, 1, {{"ab", Bits(1.5f)}}),
		Raw(Body, 1, {{"ab", Bits(std::numeric_limits<f32>::quiet_NaN())}}),
		Raw(Body, 1, {{"ab", Bits(std::numeric_limits<f32>::infinity())}}),
		Raw(Body, 1, {Valid}, 1),
		Raw({}, 1, {Valid}),
		Raw(Body, 1, {Valid}, 0, Wire::MessageType::ActionResult),
	};
	for (const auto& Frame : Malformed)
	{
		Passed &= Expect("an empty, overlong, truncated, padded, misnamed, misscaled, unassigned or mistyped frame is rejected",
			!Frame.empty() && !Wire::DecodeViewCues(Frame));
	}
	return Passed;
}

class Link
{
public:
	auto Sender()
	{
		return [this](xr_span<const u8> Bytes) noexcept {
			Frames.emplace_back(Bytes.begin(), Bytes.end());
			return Result;
		};
	}

	std::optional<Wire::PlayerViewCues> Last() const
	{
		if (Frames.empty())
		{
			return {};
		}
		const auto Message = Wire::DecodeViewCues(Frames.back());
		return Message ? std::optional(*Message) : std::nullopt;
	}

	SnapshotSendAttempt Result = SnapshotSendAttempt::Accepted;
	std::vector<std::vector<u8>> Frames;
};

bool CheckSend()
{
	ViewCueSend Sender(Peer, Body, MaxAge);
	Link Network;
	u32 Sequence = 7;
	bool Passed = Expect("nothing is sent before a capture brings cues",
		Sender.SubmitNext(Sequence, 1, Network.Sender()) == SnapshotSendResult::Empty && Network.Frames.empty() && Sequence == 7);
	Sender.Stage({}, 2);
	Passed &= Expect("a capture without cues stages nothing",
		Sender.SubmitNext(Sequence, 3, Network.Sender()) == SnapshotSendResult::Empty && Network.Frames.empty());

	Sender.Stage(Cues({Cue("a"), Cue("b", .5f)}), 10);
	Sender.Stage(Cues({Cue("c"), Cue("d"), Cue("e")}), 12);
	Passed &= Expect("captures that meet one send merge into a frame that keeps the earliest cues",
		Sender.SubmitNext(Sequence, 20, Network.Sender()) == SnapshotSendResult::Submitted && Network.Frames.size() == 1 &&
		Network.Last() == Wire::PlayerViewCues{Peer, 7, Body, Cues({Cue("a"), Cue("b", .5f), Cue("c"), Cue("d")})} && Sequence == 8);
	Passed &= Expect("an accepted frame is sent once",
		Sender.SubmitNext(Sequence, 21, Network.Sender()) == SnapshotSendResult::Empty && Network.Frames.size() == 1);

	Sender.Stage(Cues({Cue("a")}), 30);
	Network.Result = SnapshotSendAttempt::Dropped;
	Passed &= Expect("a dropped frame keeps the message sequence",
		Sender.SubmitNext(Sequence, 31, Network.Sender()) == SnapshotSendResult::Dropped && Sequence == 8);
	Network.Result = SnapshotSendAttempt::Accepted;
	Network.Frames.clear();
	Passed &= Expect("a dropped frame is not retried",
		Sender.SubmitNext(Sequence, 32, Network.Sender()) == SnapshotSendResult::Empty && Network.Frames.empty());

	Sender.Stage(Cues({Cue("a")}), 100);
	Passed &= Expect("a frame as old as the live snapshot age is discarded unsent",
		Sender.SubmitNext(Sequence, 100 + MaxAge, Network.Sender()) == SnapshotSendResult::Expired && Network.Frames.empty() &&
		Sender.SubmitNext(Sequence, 101 + MaxAge, Network.Sender()) == SnapshotSendResult::Empty && Sequence == 8);

	Sender.Stage(Cues({Cue("a")}), 200);
	Sender.Stage(Cues({Cue("b")}), 199 + MaxAge);
	Passed &= Expect("a later cue does not refresh the age of the cues already waiting",
		Sender.SubmitNext(Sequence, 200 + MaxAge, Network.Sender()) == SnapshotSendResult::Expired && Network.Frames.empty());

	Sender.Stage(Cues({Cue("a")}), 400);
	Sender.Stage(Cues({Cue("b")}), 401);
	Passed &= Expect("a young frame is sent",
		Sender.SubmitNext(Sequence, 399 + MaxAge, Network.Sender()) == SnapshotSendResult::Submitted &&
		Network.Last() == Wire::PlayerViewCues{Peer, 8, Body, Cues({Cue("a"), Cue("b")})});

	Sender.Stage(Cues({Cue("a")}), 600);
	Network.Result = SnapshotSendAttempt::Failed;
	return Passed && Expect("a failed transport asks the owner to close the peer",
		Sender.SubmitNext(Sequence, 601, Network.Sender()) == SnapshotSendResult::CloseRequired && Sequence == 9);
}
}

bool Run()
{
	bool Passed = CheckMessage();
	Passed &= CheckSend();
	if (Passed)
	{
		std::puts("Co-op view cue delivery checks passed");
	}
	return Passed;
}
}
