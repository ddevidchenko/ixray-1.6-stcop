#include "CommandReceiveWindow.h"
#include "OutgoingTraffic.h"
#include "../transport/ScriptedTransport.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace PlayerInputTests
{
using namespace Multiplayer;
using namespace Multiplayer::Wire;

constexpr PlayerInputHeader Header{{0x8877665544332211ull, 0xa1b2c3d4u, 0x01020304u}, 0x89abcdefu, {0x1234, 0x010203, 0x050607}};
constexpr UserCommand Diagonal{0xfffffffeu, 0x10203040u, -127, 127, 0xfffe, -8192, 0x0013};
constexpr InputAction Fire{0x01000000u, 0xfffffffeu, InputActionKind::FirePress, 0};
constexpr InputAction Equip{0x01000001u, 0xfffffffdu, InputActionKind::Equip, 31};
constexpr InputAction Actions[]{Fire, Equip};

// Full little-endian datagram, authored independently of the payload writer.
constexpr u8 Golden[] = {
	0x49,
	0x58,
	0x4d,
	0x50,
	0x01,
	0x00,
	0x0d,
	0x00,
	0x30,
	0x00,
	0x11,
	0x22,
	0x33,
	0x44,
	0x55,
	0x66,
	0x77,
	0x88,
	0xd4,
	0xc3,
	0xb2,
	0xa1,
	0x04,
	0x03,
	0x02,
	0x01,
	0xef,
	0xcd,
	0xab,
	0x89,
	0x34,
	0x12,
	0x03,
	0x02,
	0x01,
	0x00,
	0x07,
	0x06,
	0x05,
	0x00,
	0x01,
	0x02,
	0xfe,
	0xff,
	0xff,
	0xff,
	0x40,
	0x30,
	0x20,
	0x10,
	0x81,
	0x7f,
	0xfe,
	0xff,
	0x00,
	0xe0,
	0x13,
	0x00,
	0x00,
	0x00,
	0x00,
	0x01,
	0xfe,
	0xff,
	0xff,
	0xff,
	0x01,
	0x00,
	0x01,
	0x00,
	0x00,
	0x01,
	0xfd,
	0xff,
	0xff,
	0xff,
	0x03,
	0x1f,
};

static bool Expect(const char* Case, bool IsPassed)
{
	if (!IsPassed)
	{
		std::fprintf(stderr, "%s\n", Case);
	}
	return IsPassed;
}

template <class Value, class Error>
static bool ExpectError(const char* Case, const std::expected<Value, Error>& Result, Error Expected)
{
	return Expect(Case, !Result && Result.error() == Expected);
}

static bool Matches(const InputRecords& Records, xr_span<const UserCommand> Commands, xr_span<const InputAction> ExpectedActions)
{
	return std::ranges::equal(Records.GetCommands(), Commands) && std::ranges::equal(Records.GetActions(), ExpectedActions);
}

static bool CheckGolden()
{
	const auto Decoded = PlayerInput::Decode(Golden);
	bool Passed = Expect("hand-authored datagram must decode with its exact identity, command and independent actions", Decoded && Decoded->GetHeader() == Header && Matches(Decoded->GetRecords(), {&Diagonal, 1}, Actions));
	xr_array<u8, sizeof(Golden) + 2> Storage;
	Storage.fill(0x71);
	const auto Output = xr_span(Storage).subspan(1);
	const auto Written = EncodePlayerInput(Header, {&Diagonal, 1}, Actions, Output);
	Passed &= Expect("encoding must match the independent datagram and preserve surrounding bytes", Written && *Written == sizeof(Golden) && std::ranges::equal(Output.first(sizeof(Golden)), Golden) && Storage.front() == 0x71 && Storage.back() == 0x71);
	const auto Traffic = GetOutgoingTraffic(static_cast<MessageType>(0x0d));
	Passed &= Expect("input has the unreliable command delivery class", Traffic == OutgoingTraffic::Command && !IsReliableTraffic(*Traffic));
	return Passed;
}

static bool CheckMovement()
{
	const auto Move = Diagonal.GetMove();
	constexpr f32 DiagonalComponent = 0.70710678f;
	bool Passed = Expect("full diagonal preserves direction at unit speed", std::abs(Move.Forward + DiagonalComponent) < 0.00001f && std::abs(Move.Right - DiagonalComponent) < 0.00001f);
	auto Command = Diagonal;
	Command.Forward = 0;
	Command.Right = 0;
	const auto Idle = Command.GetMove();
	Passed &= Expect("neutral move is zero", Idle.Forward == 0.f && Idle.Right == 0.f);
	Command.Forward = 64;
	Command.Right = -32;
	const auto Analog = Command.GetMove();
	Passed &= Expect("partial analog input keeps its magnitude and direction", std::abs(Analog.Forward - 64.f / 127.f) < 0.00001f && std::abs(Analog.Right + 32.f / 127.f) < 0.00001f);
	return Passed;
}

static bool CheckMalformed()
{
	using enum BoundMessageError;
	bool Passed = true;
	for (std::size_t Length = 0; Length < sizeof(Golden); ++Length)
	{
		if (!ExpectError("every datagram prefix is incomplete", PlayerInput::Decode(xr_span(Golden).first(Length)), InvalidEnvelope))
		{
			Passed = false;
			break;
		}
	}
	auto Bytes = std::to_array(Golden);
	Bytes[8] = 0x2f;
	Passed &= ExpectError("consistent envelope missing the last action byte", PlayerInput::Decode(xr_span(Bytes).first(sizeof(Golden) - 1)), TruncatedPayload);
	xr_array<u8, sizeof(Golden) + 1> Trailing{};
	std::ranges::copy(Golden, Trailing.begin());
	Trailing[8] = 0x31;
	Passed &= ExpectError("consistent envelope with surplus payload", PlayerInput::Decode(Trailing), TrailingPayload);

	struct Mutation
	{
		const char* Name;
		std::size_t Offset;
		u8 Value;
		BoundMessageError Error;
	};
	constexpr Mutation Cases[]{
		{"wrong supported type", 6, 0x0b, WrongMessageType},
		{"reserved flags", 7, 1, InvalidEnvelope},
		{"command count exceeds four", 40, 5, InvalidPayload},
		{"action count exceeds eight", 41, 9, InvalidPayload},
		{"forward input -128", 50, 0x80, InvalidPayload},
		{"right input -128", 51, 0x80, InvalidPayload},
		{"pitch beyond -90 degrees", 55, 0xbf, InvalidPayload},
		{"unsupported held bits", 56, 0x33, InvalidPayload},
		{"unknown action kind", 66, 0xff, InvalidPayload},
		{"fire press cannot carry a parameter", 67, 1, InvalidPayload},
		{"equip slot 32 is out of range", 77, 32, InvalidPayload},
	};
	for (const auto& Case : Cases)
	{
		Bytes = std::to_array(Golden);
		Bytes[Case.Offset] = Case.Value;
		Passed &= ExpectError(Case.Name, PlayerInput::Decode(Bytes), Case.Error);
	}
	for (const auto Offset : {10, 22, 32, 36})
	{
		Bytes = std::to_array(Golden);
		const int Width = Offset == 10 ? 8 : 4;
		std::fill_n(Bytes.begin() + Offset, Width, u8{0});
		Passed &= ExpectError("zero required identity field", PlayerInput::Decode(Bytes), Offset < 30 ? UnboundJoin : InvalidPayload);
	}
	Bytes = std::to_array(Golden);
	Bytes[30] = Bytes[31] = 0xff;
	Passed &= ExpectError("reserved object slot", PlayerInput::Decode(Bytes), InvalidPayload);
	Bytes = std::to_array(Golden);
	Bytes[8] = 12;
	Bytes[40] = Bytes[41] = 0;
	Passed &= ExpectError("empty payload lists cannot create a no-op datagram", PlayerInput::Decode(xr_span(Bytes).first(42)), InvalidPayload);
	return Passed;
}

static bool CheckEncodingBounds()
{
	using enum BoundMessageError;
	xr_array<u8, 200> Storage;
	Storage.fill(0x71);
	const auto Saved = Storage;
	bool Passed = ExpectError("too little space", EncodePlayerInput(Header, {&Diagonal, 1}, Actions, xr_span(Storage).first(sizeof(Golden) - 1)), OutputTooSmall);
	Passed &= ExpectError("empty command and action lists", EncodePlayerInput(Header, {}, {}, Storage), InvalidPayload);
	xr_array<UserCommand, 5> Commands;
	Commands.fill(Diagonal);
	xr_array<InputAction, 9> EdgeRecords;
	EdgeRecords.fill(Fire);
	Passed &= ExpectError("more than four commands", EncodePlayerInput(Header, Commands, {}, Storage), InvalidPayload);
	Passed &= ExpectError("more than eight actions", EncodePlayerInput(Header, {}, EdgeRecords, Storage), InvalidPayload);
	auto Bad = Diagonal;
	Bad.Pitch = 16385;
	Passed &= ExpectError("pitch beyond +90 degrees", EncodePlayerInput(Header, {&Bad, 1}, {}, Storage), InvalidPayload);
	auto BadHeader = Header;
	BadHeader.Body.LifeId = 0;
	Passed &= ExpectError("no assigned life on encode", EncodePlayerInput(BadHeader, {&Diagonal, 1}, {}, Storage), InvalidPayload);
	BadHeader = Header;
	BadHeader.Identity.ConnectionEpoch = 0;
	Passed &= ExpectError("unbound connection on encode", EncodePlayerInput(BadHeader, {&Diagonal, 1}, {}, Storage), UnboundJoin);
	auto BadAction = Equip;
	BadAction.Parameter = 32;
	Passed &= ExpectError("invalid action on encode", EncodePlayerInput(Header, {&Diagonal, 1}, {&BadAction, 1}, Storage), InvalidPayload);
	Passed &= Expect("failed encodes preserve caller output", Storage == Saved);
	return Passed;
}

static std::expected<PlayerInput, BoundMessageError> MakeInput(PlayerInputHeader PacketHeader, xr_span<const UserCommand> Commands, xr_span<const InputAction> Edges)
{
	xr_array<u8, 200> Bytes;
	const auto Size = EncodePlayerInput(PacketHeader, Commands, Edges, Bytes);
	if (!Size)
	{
		return std::unexpected(Size.error());
	}
	return PlayerInput::Decode(xr_span(Bytes).first(*Size));
}

static UserCommand MoveAt(u32 Sequence)
{
	auto Command = Diagonal;
	Command.Sequence = Sequence;
	return Command;
}

static bool CheckFullPacket()
{
	auto FirstWorld = Header;
	FirstWorld.Identity.WorldEpoch = 0;
	constexpr UserCommand Commands[]{
		{3, 0, 0, 0, 0, -16384, 0},
		{2, 0xffffffffu, 127, 0, 0xffff, 16384, 0x001f},
		{1, 0xfffffffeu, 0, -127, 0x4000, 0, 0x0004},
		{0, 0xfffffffdu, 1, 0, 0x8000, 0, 0x0008},
	};
	constexpr InputAction Edges[]{
		{7, 3, InputActionKind::Jump, 0},
		{6, 3, InputActionKind::Reload, 0},
		{5, 2, InputActionKind::Interact, 0},
		{4, 2, InputActionKind::Equip, 0},
		{3, 1, InputActionKind::Equip, 31},
		{2, 1, InputActionKind::FirePress, 0},
		{1, 0, InputActionKind::FirePress, 0},
		{0, 0, InputActionKind::Jump, 0},
	};
	xr_array<u8, 186> Bytes;
	const auto Size = EncodePlayerInput(FirstWorld, Commands, Edges, Bytes);
	if (!Expect("four commands and eight actions fit an exact-size packet", Size && *Size == 186))
	{
		return false;
	}
	const auto Packet = PlayerInput::Decode(Bytes);
	return Expect("the first world and inclusive angle, button and record boundaries round trip", Packet && Packet->GetHeader() == FirstWorld && Matches(Packet->GetRecords(), Commands, Edges));
}

static bool CheckWindow()
{
	const auto Input = PlayerInput::Decode(Golden);
	if (!Expect("window fixture must decode", Input.has_value()))
	{
		return false;
	}
	CommandReceiveWindow Window(Header.Identity, Header.Body, 0xfffffffeu, 0x01000000u);
	auto Accepted = Window.Accept(*Input);
	bool Passed = Expect("receive a command and two unacknowledged edge records independently", Accepted && Matches(*Accepted, {&Diagonal, 1}, Actions));
	Accepted = Window.Accept(*Input);
	Passed &= Expect("identical packet copy yields no new input", Accepted && Matches(*Accepted, {}, {}));

	const UserCommand Boundary[]{MoveAt(62u), MoveAt(0u), MoveAt(61u), MoveAt(0xfffffffdu)};
	const UserCommand Expected[]{Boundary[1], Boundary[2]};
	const auto Wrapped = MakeInput(Header, Boundary, {});
	if (!Expect("boundary packet must decode", Wrapped.has_value()))
	{
		return false;
	}
	Accepted = Window.Accept(*Wrapped);
	Passed &= Expect("only distances 0 through 63 are eligible across wrap", Accepted && Matches(*Accepted, Expected, {}));
	const auto Gap = MoveAt(0xffffffffu);
	const auto GapPacket = MakeInput(Header, {&Gap, 1}, {});
	if (!Expect("gap packet must decode", GapPacket.has_value()))
	{
		return false;
	}
	Accepted = Window.Accept(*GapPacket);
	Passed &= Expect("unseen reorder inside the window survives a far-ahead accepted record", Accepted && Matches(*Accepted, {&Gap, 1}, {}));
	Passed &= Expect("owner may retire both streams across a gap", Window.Advance(0u, 0x01000001u));
	Accepted = Window.Accept(*Wrapped);
	Passed &= Expect("advance preserves seen bits and makes the old future edge eligible", Accepted && Matches(*Accepted, {Boundary, 1}, {}));
	Accepted = Window.Accept(*Input);
	Passed &= Expect("retired commands and actions, plus a still-eligible duplicate action, yield nothing", Accepted && Matches(*Accepted, {}, {}));
	Passed &= Expect("backward action floor rejects a simultaneous forward command floor", !Window.Advance(10u, 0x01000000u));
	Passed &= Expect("ambiguous command floor rejects a simultaneous forward action floor", !Window.Advance(0x80000000u, 0x01000003u));
	const auto Next = MoveAt(1);
	constexpr InputAction NextAction{0x01000002u, 0, InputActionKind::Reload, 0};
	const auto NextPacket = MakeInput(Header, {&Next, 1}, {&NextAction, 1});
	if (!Expect("next packet must decode", NextPacket.has_value()))
	{
		return false;
	}
	Accepted = Window.Accept(*NextPacket);
	Passed &= Expect("failed advances preserve both floors", Accepted && Matches(*Accepted, {&Next, 1}, {&NextAction, 1}));
	Passed &= Expect("unchanged floor advance succeeds", Window.Advance(0u, 0x01000001u));
	Accepted = Window.Accept(*NextPacket);
	Passed &= Expect("unchanged floors preserve deduplication", Accepted && Matches(*Accepted, {}, {}));
	Passed &= Expect("a complete window can retire in one owner turn", Window.Advance(64u, 0x01000041u));
	const auto New = MoveAt(65u);
	constexpr InputAction NewAction{0x01000042u, 65, InputActionKind::Reload, 0};
	const auto NewPacket = MakeInput(Header, {&New, 1}, {&NewAction, 1});
	if (!Expect("packet beyond a retired window must decode", NewPacket.has_value()))
	{
		return false;
	}
	Accepted = Window.Accept(*NewPacket);
	Passed &= Expect("full retirement clears old seen bits in both independent streams", Accepted && Matches(*Accepted, {&New, 1}, {&NewAction, 1}));
	return Passed;
}

static bool CheckDeliveryTrace()
{
	using namespace Multiplayer::Test;
	using namespace std::chrono_literals;
	ScriptedTransport Link;
	CommandReceiveWindow Window(Header.Identity, Header.Body, 100, 0xffffffffu);
	const auto First = MoveAt(100);
	const auto Second = MoveAt(101);
	const auto Third = MoveAt(102);
	constexpr InputAction BeforeWrap{0xffffffffu, 100, InputActionKind::FirePress, 0};
	constexpr InputAction AfterWrap{0, 101, InputActionKind::Jump, 0};
	constexpr InputAction Later{1, 100, InputActionKind::Reload, 0};
	constexpr InputAction ResentWithChange{0xffffffffu, 101, InputActionKind::Reload, 0};
	const UserCommand Redundant[]{Third, First, Third};
	const UserCommand Recovered[]{Third, First};
	const UserCommand Delayed[]{Second, {100, 7, 0, 0, 0, 0, 0}};
	const InputAction Edges[]{AfterWrap, BeforeWrap};
	const auto Send = [&](u32 Sequence, xr_span<const UserCommand> Commands, xr_span<const InputAction> Actions)
	{
		auto Envelope = Header;
		Envelope.MessageSequence = Sequence;
		xr_array<u8, 186> Bytes;
		const auto Size = EncodePlayerInput(Envelope, Commands, Actions, Bytes);
		return Size && Link.Send(Peer::First, xr_span(Bytes).first(*Size)) == TransportStatus::Success;
	};
	const auto Receive = [&](u32 Sequence, xr_span<const UserCommand> Commands, xr_span<const InputAction> Actions)
	{
		const auto Datagram = Link.Receive(Peer::Second);
		if (Datagram.Status != TransportStatus::Success)
		{
			return false;
		}
		const auto Packet = PlayerInput::Decode(Datagram.Bytes);
		if (!Packet || Packet->GetHeader().MessageSequence != Sequence)
		{
			return false;
		}
		const auto Accepted = Window.Accept(*Packet);
		return Accepted && Matches(*Accepted, Commands, Actions);
	};
	bool Passed = Expect("connect to the deterministic delivery fixture", Link.Connect() == TransportStatus::Success);
	Passed &= Expect("script missing first command packet", Link.QueueDelivery(Peer::First, {}) && Send(20, {&First, 1}, {&BeforeWrap, 1}));
	Passed &= Expect("script reordered and duplicated older packet", Link.QueueDelivery(Peer::First, {6ms, 8ms}) && Send(21, Delayed, {&ResentWithChange, 1}));
	Passed &= Expect("script newest packet arriving first", Link.QueueDelivery(Peer::First, {2ms}) && Send(22, Redundant, Edges));
	Passed &= Expect("nothing arrives before its deadline", Link.AdvanceTo(1ms) && Link.Receive(Peer::Second).Status == TransportStatus::Empty);
	Passed &= Expect("redundancy recovers the lost command and action and filters within-packet duplicates", Link.AdvanceTo(2ms) && Receive(22, Recovered, Edges));
	Passed &= Expect("late packet fills a gap and cannot overwrite either accepted serial", Link.AdvanceTo(6ms) && Receive(21, {&Second, 1}, {}));
	Passed &= Expect("duplicate delivery yields nothing", Link.AdvanceTo(8ms) && Receive(21, {}, {}));
	Passed &= Expect("retire movement and action floors independently", Window.Advance(103, 1));
	Passed &= Expect("an action can arrive without its retired command history", Send(23, {}, {&Later, 1}) && Receive(23, {}, {&Later, 1}));
	return Passed;
}

static bool CheckIdentity()
{
	CommandReceiveWindow Window(Header.Identity, Header.Body, Diagonal.Sequence, Fire.Id);
	bool Passed = true;
	const PlayerInputHeader WrongHeaders[]{
		{{Header.Identity.ServerSession + 1, Header.Identity.WorldEpoch, Header.Identity.ConnectionEpoch}, Header.MessageSequence, Header.Body},
		{{Header.Identity.ServerSession, Header.Identity.WorldEpoch + 1, Header.Identity.ConnectionEpoch}, Header.MessageSequence, Header.Body},
		{{Header.Identity.ServerSession, Header.Identity.WorldEpoch, Header.Identity.ConnectionEpoch - 1}, Header.MessageSequence, Header.Body},
		{Header.Identity, Header.MessageSequence, {0x1235, Header.Body.Generation, Header.Body.LifeId}},
		{Header.Identity, Header.MessageSequence, {Header.Body.ObjectId, Header.Body.Generation - 1, Header.Body.LifeId}},
		{Header.Identity, Header.MessageSequence, {Header.Body.ObjectId, Header.Body.Generation, Header.Body.LifeId - 1}},
	};
	for (const auto& Wrong : WrongHeaders)
	{
		const auto Packet = MakeInput(Wrong, {&Diagonal, 1}, Actions);
		if (!Expect("foreign packet is structurally valid", Packet.has_value()))
		{
			return false;
		}
		const auto Error = Wrong.Identity == Header.Identity ? CommandReceiveError::WrongBody : CommandReceiveError::WrongIdentity;
		Passed &= ExpectError("connection or life must match exactly", Window.Accept(*Packet), Error);
	}
	const auto Packet = PlayerInput::Decode(Golden);
	if (!Expect("trusted-life packet must decode", Packet.has_value()))
	{
		return false;
	}
	const auto Accepted = Window.Accept(*Packet);
	Passed &= Expect("foreign input never consumes the live body's serials", Accepted && Matches(*Accepted, {&Diagonal, 1}, Actions));
	auto RespawnHeader = Header;
	++RespawnHeader.Body.Generation;
	++RespawnHeader.Body.LifeId;
	const auto Respawn = MakeInput(RespawnHeader, {&Diagonal, 1}, Actions);
	if (!Expect("respawn packet must decode", Respawn.has_value()))
	{
		return false;
	}
	CommandReceiveWindow NewLife(RespawnHeader.Identity, RespawnHeader.Body, Diagonal.Sequence, Fire.Id);
	Passed &= ExpectError("delayed input cannot cross the respawn", NewLife.Accept(*Packet), CommandReceiveError::WrongBody);
	const auto NextLife = NewLife.Accept(*Respawn);
	Passed &= Expect("fresh life can start with the same command and action serials", NextLife && Matches(*NextLife, {&Diagonal, 1}, Actions));
	return Passed;
}

bool Run()
{
	bool Passed = CheckGolden();
	Passed &= CheckMovement();
	Passed &= CheckMalformed();
	Passed &= CheckEncodingBounds();
	Passed &= CheckFullPacket();
	Passed &= CheckWindow();
	Passed &= CheckDeliveryTrace();
	Passed &= CheckIdentity();
	if (Passed)
	{
		std::puts("Player input checks passed");
	}
	return Passed;
}
} // namespace PlayerInputTests

