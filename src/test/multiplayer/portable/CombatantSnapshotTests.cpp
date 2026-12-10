#include "CombatantBaseline.h"
#include "CoopMapMessages.h"
#include "SnapshotSendQueue.h"

#include <algorithm>
#include <bit>
#include <cstdio>

namespace CombatantSnapshotTests
{
using namespace Multiplayer;
using namespace Multiplayer::Wire;

constexpr u8 GoldenHuman[] = {
	0x04, 0x03, 0x02, 0x01, 0x34, 0x12, 0x44, 0x33, 0x22, 0x11, 0x88, 0x77, 0x66, 0x55, 0xcc, 0xbb, 0xaa, 0x99,
	0x00, 0x00, 0x80, 0x3f, 0x00, 0x00, 0x20, 0xc0, 0x00, 0x00, 0x00, 0x80,
	0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x90, 0x40, 0x00, 0x00, 0x40, 0xbf,
	0x23, 0x81, 0xfe, 0xff, 0x00, 0xc0, 0x01, 0x05, 0x0d, 0x0c, 0x0b, 0x0a,
	0x02, 0xa4, 0xa3, 0xa2, 0xa1, 0x00, 0x00, 0x00, 0x00,
};
constexpr u8 GoldenStalkerSuffix[] = {
	0x24, 0x23, 0x22, 0x21, 0x43, 0x32, 0x65, 0x54, 0x04, 0x03, 0x02, 0x01,
	0x87, 0x76, 0xa9, 0x98, 0x08, 0x07, 0x06, 0x05, 0x01, 0x02, 0x0c, 0x0b, 0x0a, 0x09,
};
constexpr auto GoldenStalker = []
{
	xr_array<u8, sizeof(GoldenHuman) + sizeof(GoldenStalkerSuffix)> Bytes{};
	std::ranges::copy(GoldenHuman, Bytes.begin());
	std::ranges::copy(GoldenStalkerSuffix, Bytes.begin() + sizeof(GoldenHuman));
	Bytes[0] = 0x06;
	Bytes[4] = 0x48;
	return Bytes;
}();

// Numeric tags and offsets are part of the compatibility fixture.
constexpr auto MutantKind = static_cast<SnapshotRecordKind>(0x03);
static_assert(SnapshotRecordKind::MutantCombatant == MutantKind);
constexpr u8 GoldenMutant[] = {
	0x08, 0x03, 0x02, 0x01, 0x50, 0x12, 0x44, 0x33, 0x22, 0x11, 0x88, 0x77, 0x66, 0x55, 0xcc, 0xbb, 0xaa, 0x99,
	0x00, 0x00, 0x80, 0x3f, 0x00, 0x00, 0x20, 0xc0, 0x00, 0x00, 0x00, 0x80,
	0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x90, 0x40, 0x00, 0x00, 0x40, 0xbf,
	0x23, 0x81, 0xfe, 0xff, 0x00, 0xc0, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x24, 0x23, 0x22, 0x21, 0x43, 0x32, 0x65, 0x54, 0x04, 0x03, 0x02, 0x01,
	0x87, 0x76, 0xa9, 0x98, 0x08, 0x07, 0x06, 0x05, 0x01, 0x00, 0x40, 0x00, 0x80,
};
static_assert(sizeof(GoldenMutant) == 88);

constexpr HumanCombatantSnapshot Human{{
	{0x01020304}, {0x1234, 0x11223344, 0x55667788}, 0x99aabbcc, {1.0f, -2.5f, -0.0f},
	{std::bit_cast<f32>(u32{1}), 4.5f, -0.75f}, 0x8123, 0xfffe, -16384, SnapshotStance::Crouched,
	SnapshotAirborne | SnapshotSpawnProtected, 0x0a0b0c0d, SnapshotWeaponAction::Reloading, 0xa1a2a3a4, 0,
}};
constexpr StalkerCombatantSnapshot Stalker = []
{
	StalkerCombatantSnapshot Result{Human.State, 0x21222324, {0x3243, 0x5465, 0x01020304},
		{0x7687, 0x98a9, 0x05060708}, SnapshotRootMotion::AnimationDriven, SnapshotTraversal::ClimbingDown, 0x090a0b0c};
	Result.State.Participant.Value = 0x01020306;
	Result.State.Body.ObjectId = 0x1248;
	return Result;
}();

constexpr MutantCombatantSnapshot Mutant = []
{
	MutantCombatantSnapshot Result{Human.State, 0x21222324, {0x3243, 0x5465, 0x01020304},
		{0x7687, 0x98a9, 0x05060708}, SnapshotRootMotion::AnimationDriven, 16384, -32768};
	Result.State.Participant.Value = 0x01020308;
	Result.State.Body.ObjectId = 0x1250;
	Result.State.Stance = SnapshotStance::Standing;
	Result.State.Flags = SnapshotAirborne;
	Result.State.WeaponProfileId = 0;
	Result.State.WeaponAction = SnapshotWeaponAction::Idle;
	Result.State.WeaponActionStartTick = 0;
	return Result;
}();

static bool Expect(const char* Step, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Step);
	}
	return Passed;
}

template <class Value, std::size_t Size>
static bool CheckGolden(const Value& Expected, SnapshotRecordKind Kind, xr_span<const u8, Size> Bytes)
{
	const auto Decoded = DecodeCombatantSnapshot({Kind, Bytes});
	const auto* Typed = Decoded ? std::get_if<Value>(&*Decoded) : nullptr;
	bool Passed = Expect("independent bytes decode into the right combatant type and every field", Typed && *Typed == Expected);
	Passed &= Expect("finite float decoding preserves signed zero and subnormal bits", Typed &&
		std::bit_cast<u32>(Typed->State.Position[2]) == 0x80000000u && std::bit_cast<u32>(Typed->State.Velocity[0]) == 1);
	constexpr u8 Canary = 0x7b;
	xr_array<u8, Size + 2> Output;
	Output.fill(Canary);
	const auto Encoded = EncodeCombatantSnapshot(Expected, xr_span(Output).subspan(1));
	Passed &= Expect("typed record encoding matches independent bytes and borrows caller output", Encoded && Encoded->Kind == Kind &&
		Encoded->Payload.data() == Output.data() + 1 && std::ranges::equal(Encoded->Payload, Bytes));
	Passed &= Expect("encoding keeps surrounding bytes", Output.front() == Canary && Output.back() == Canary);
	return Passed;
}

template <class Value, class Error>
static bool ExpectError(const char* Step, const std::expected<Value, Error>& Result, Error Expected)
{
	return Expect(Step, !Result && Result.error() == Expected);
}

static bool CheckShape(xr_span<const u8> Bytes, SnapshotRecordKind Kind, SnapshotRecordKind Other)
{
	bool Passed = ExpectError("unknown record kind is rejected",
		DecodeCombatantSnapshot({static_cast<SnapshotRecordKind>(0xff), Bytes}), CombatantRecordError::UnknownKind);
	Passed &= ExpectError("one combatant kind cannot use the other kind's body layout",
		DecodeCombatantSnapshot({Other, Bytes}), CombatantRecordError::InvalidSize);
	for (std::size_t Size = 0; Size < Bytes.size(); ++Size)
	{
		Passed &= ExpectError("every shortened typed record is rejected",
			DecodeCombatantSnapshot({Kind, Bytes.first(Size)}), CombatantRecordError::InvalidSize);
	}
	xr_array<u8, 90> Trailing{};
	std::ranges::copy(Bytes, Trailing.begin());
	Passed &= ExpectError("an extra byte is rejected",
		DecodeCombatantSnapshot({Kind, xr_span(Trailing).first(Bytes.size() + 1)}), CombatantRecordError::InvalidSize);
	return Passed;
}

struct FieldMutation
{
	std::size_t Offset;
	std::size_t Width;
	u32 Bits;
	const char* Reason;
};

static bool CheckFields(xr_span<const u8> Golden, SnapshotRecordKind Kind, xr_span<const FieldMutation> Mutations)
{
	xr_array<u8, 89> Storage;
	const auto Bytes = xr_span(Storage).first(Golden.size());
	bool Passed = true;
	for (const auto& Mutation : Mutations)
	{
		std::ranges::copy(Golden, Bytes.begin());
		for (std::size_t Byte = 0; Byte < Mutation.Width; ++Byte)
		{
			Bytes[Mutation.Offset + Byte] = static_cast<u8>(Mutation.Bits >> (Byte * 8));
		}
		Passed &= ExpectError(Mutation.Reason, DecodeCombatantSnapshot({Kind, Bytes}), CombatantRecordError::InvalidFields);
	}
	return Passed;
}

static bool CheckInvalidFields()
{
	constexpr FieldMutation Common[] = {
		{0, 4, 0, "participant must be assigned"},
		{4, 2, 0xffff, "reserved engine slot is rejected"},
		{6, 4, 0, "generation must be assigned"},
		{10, 4, 0, "life must be assigned"},
		{14, 4, 0, "body profile must be assigned"},
		{18, 4, 0x7f800000, "position X cannot be infinite"},
		{22, 4, 0xff800000, "position Y cannot be negatively infinite"},
		{26, 4, 0x7fc00001, "position Z cannot be NaN"},
		{30, 4, 0x7f800001, "velocity X cannot be NaN"},
		{34, 4, 0xff800000, "velocity Y cannot be negatively infinite"},
		{38, 4, 0x7f800000, "velocity Z cannot be infinite"},
		{46, 2, 0x4001, "pitch above positive 90 degrees is rejected"},
		{46, 2, 0xbfff, "pitch below negative 90 degrees is rejected"},
		{48, 1, 0x02, "unknown stance is rejected"},
		{49, 1, 0x85, "reserved public-state flags are rejected"},
		{50, 4, 0, "non-idle weapon action needs an equipped profile"},
		{54, 1, 0x05, "unknown weapon action is rejected"},
	};
	constexpr FieldMutation StalkerOnly[] = {
		{63, 4, 0, "animation profile must be assigned"},
		{67, 2, 0, "absent locomotion cannot carry a phase or tick"},
		{75, 2, 0, "absent action cannot carry a phase or tick"},
		{83, 1, 2, "unknown root-motion mode is rejected"},
		{84, 1, 3, "unknown traversal is rejected"},
		{84, 1, 0, "a nonclimbing body cannot carry a ladder link"},
		{85, 4, 0, "climbing requires an assigned link"},
	};
	bool Passed = CheckFields(GoldenHuman, SnapshotRecordKind::HumanCombatant, Common);
	Passed &= CheckFields(GoldenStalker, SnapshotRecordKind::StalkerCombatant, Common);
	Passed &= CheckFields(GoldenStalker, SnapshotRecordKind::StalkerCombatant, StalkerOnly);
	auto NoChannels = GoldenStalker;
	std::ranges::fill(xr_span(NoChannels).subspan(67, 16), u8{0});
	Passed &= ExpectError("animation-driven root motion with no active channels is rejected on decode",
		DecodeCombatantSnapshot({SnapshotRecordKind::StalkerCombatant, NoChannels}), CombatantRecordError::InvalidFields);
	return Passed;
}

static bool CheckMutantFields()
{
	constexpr FieldMutation Fields[] = {
		{6, 4, 0, "a mutant needs a body generation"},
		{30, 4, 0x7f800000, "a mutant cannot have infinite velocity"},
		{48, 1, 1, "a mutant cannot carry human crouch state"},
		{49, 1, 2, "a mutant cannot carry human sprint state"},
		{49, 1, 4, "a mutant cannot carry human spawn protection"},
		{49, 1, 0x30, "a mutant cannot be both concealed and hidden"},
		{49, 1, 0x28, "a mutant corpse cannot carry living concealment"},
		{49, 1, 0x80, "reserved mutant flag bits are rejected"},
		{50, 4, 1, "a mutant cannot carry a human weapon profile"},
		{54, 1, 1, "a mutant cannot carry a human weapon action"},
		{55, 4, 1, "a mutant cannot carry a human weapon action timer"},
		{59, 4, 1, "a mutant cannot carry a human protection timer"},
		{63, 4, 0, "a mutant needs an animation profile"},
		{67, 2, 0, "absent mutant locomotion cannot carry a phase or tick"},
		{75, 2, 0, "absent mutant action cannot carry a phase or tick"},
		{83, 1, 2, "unknown mutant root motion is rejected"},
		{84, 2, 0x4001, "mutant body pitch above positive 90 degrees is rejected"},
		{84, 2, 0xbfff, "mutant body pitch below negative 90 degrees is rejected"},
	};
	bool Passed = CheckFields(GoldenMutant, MutantKind, Fields);
	auto DefaultPose = Mutant;
	DefaultPose.Locomotion = {};
	DefaultPose.Action = {};
	xr_array<u8, sizeof(GoldenMutant)> Output;
	Output.fill(0xb7);
	const auto Before = Output;
	Passed &= ExpectError("undersized mutant output is rejected", EncodeCombatantSnapshot(Mutant, xr_span(Output).first(87)),
		CombatantRecordError::OutputTooSmall);
	Passed &= ExpectError("animation-driven mutant state needs an active channel", EncodeCombatantSnapshot(DefaultPose, Output),
		CombatantRecordError::InvalidFields);
	auto BadMutant = Mutant;
	BadMutant.State.SpawnProtectionEndTick = 1;
	Passed &= ExpectError("invalid local mutant state is rejected on encode", EncodeCombatantSnapshot(BadMutant, Output),
		CombatantRecordError::InvalidFields);
	Passed &= Expect("rejected mutant encodes preserve caller storage", Output == Before);
	DefaultPose.RootMotion = SnapshotRootMotion::Simulation;
	DefaultPose.State.Flags |= SnapshotMutantDead;
	DefaultPose.BodyPitch = -16384;
	DefaultPose.BodyRoll = 32767;
	const auto Encoded = EncodeCombatantSnapshot(DefaultPose, Output);
	const auto Decoded = Encoded ? DecodeCombatantSnapshot(*Encoded) : std::unexpected(CombatantRecordError::InvalidFields);
	Passed &= Expect("a corpse can use a profile fallback pose and full-range roll",
		Decoded && *Decoded == CombatantSnapshot{DefaultPose} && std::get<MutantCombatantSnapshot>(*Decoded).IsDead());
	for (const u8 Flags : {0x10, 0x20})
	{
		auto Concealed = Mutant;
		Concealed.State.Flags = Flags;
		auto Independent = std::to_array(GoldenMutant);
		Independent[49] = Flags;
		Passed &= CheckGolden(Concealed, MutantKind, xr_span(std::as_const(Independent)));
	}
	return Passed;
}

static bool CheckBoundariesAndAtomicWrites()
{
	xr_array<u8, 91> Output;
	Output.fill(0xb7);
	const auto Before = Output;
	bool Passed = ExpectError("undersized human output is rejected", EncodeCombatantSnapshot(Human, xr_span(Output).first(62)),
		CombatantRecordError::OutputTooSmall);
	Passed &= ExpectError("undersized stalker output is rejected", EncodeCombatantSnapshot(Stalker, xr_span(Output).first(88)),
		CombatantRecordError::OutputTooSmall);
	auto BadHuman = Human;
	BadHuman.State.Velocity[2] = std::bit_cast<f32>(0x7f800000u);
	Passed &= ExpectError("nonfinite local state fails encoding", EncodeCombatantSnapshot(BadHuman, Output), CombatantRecordError::InvalidFields);
	BadHuman = Human;
	BadHuman.State.AimPitch = 16385;
	Passed &= ExpectError("invalid local angles fail encoding", EncodeCombatantSnapshot(BadHuman, Output), CombatantRecordError::InvalidFields);
	auto BadStalker = Stalker;
	BadStalker.TraversalLinkId = 0;
	Passed &= ExpectError("local climbing state without a link fails encoding", EncodeCombatantSnapshot(BadStalker, Output),
		CombatantRecordError::InvalidFields);
	BadStalker = Stalker;
	BadStalker.Locomotion = {};
	BadStalker.Action = {};
	Passed &= ExpectError("animation-driven root motion needs an active channel", EncodeCombatantSnapshot(BadStalker, Output),
		CombatantRecordError::InvalidFields);
	Passed &= Expect("invalid or short output leaves all bytes unchanged", Output == Before);

	auto Boundary = Stalker;
	Boundary.State.Body = {0xfffe, 0xffffffffu, 0xffffffffu};
	Boundary.State.AimPitch = 16384;
	Boundary.State.WeaponProfileId = 0;
	Boundary.State.WeaponAction = SnapshotWeaponAction::Idle;
	Boundary.State.Flags = SnapshotSprinting;
	Boundary.State.SpawnProtectionEndTick = 0xffffffffu;
	Boundary.Locomotion = {};
	Boundary.Action = {0xffff, 0xffff, 0xffffffffu};
	Boundary.Traversal = SnapshotTraversal::None;
	Boundary.TraversalLinkId = 0;

	auto Encoded = EncodeCombatantSnapshot(Boundary, Output);
	auto Decoded = Encoded ? DecodeCombatantSnapshot(*Encoded) : std::unexpected(CombatantRecordError::InvalidFields);
	Passed &= Expect("maximum valid values and a global action without locomotion are valid", Decoded &&
		std::get_if<StalkerCombatantSnapshot>(&*Decoded) && std::get<StalkerCombatantSnapshot>(*Decoded) == Boundary);

	Boundary.RootMotion = SnapshotRootMotion::Simulation;
	Boundary.Action = {};
	Encoded = EncodeCombatantSnapshot(Boundary, Output);
	Decoded = Encoded ? DecodeCombatantSnapshot(*Encoded) : std::unexpected(CombatantRecordError::InvalidFields);
	Passed &= Expect("simulation-driven state can use the profile default pose", Decoded &&
		std::get_if<StalkerCombatantSnapshot>(&*Decoded) && std::get<StalkerCombatantSnapshot>(*Decoded) == Boundary);
	return Passed;
}

static bool CheckMixedBatch()
{
	constexpr SnapshotBatchHeader BatchHeader{{19, 8, 3}, 5, 100, 103, 233, 7};
	SnapshotRecordView Records[] = {
		{SnapshotRecordKind::HumanCombatant, GoldenHuman},
		{SnapshotRecordKind::StalkerCombatant, GoldenStalker},
	};
	xr_array<u8, 211> Datagram{};
	const auto Written = EncodeSnapshotBatch(BatchHeader, Records, Datagram);
	if (!Expect("the mixed fixture can be framed", Written && *Written == 210))
	{
		return false;
	}
	auto Bytes = xr_span(Datagram).first(*Written);
	const auto Batch = CombatantSnapshotBatch::Decode(Bytes);
	auto BadStalker = GoldenStalker;
	BadStalker[84] = 0xff;
	Records[1].Payload = BadStalker;
	const auto Replaced = EncodeSnapshotBatch(BatchHeader, Records, Datagram);
	bool Passed = Expect("a correctly framed datagram may still have invalid body fields", Replaced && SnapshotBatch::Decode(Bytes).has_value());
	Passed &= ExpectError("the typed decoder preserves envelope errors", CombatantSnapshotBatch::Decode(Bytes.first(209)),
		BoundMessageError::InvalidEnvelope);
	Passed &= ExpectError("a bad later body invalidates the whole typed batch", CombatantSnapshotBatch::Decode(Bytes),
		BoundMessageError::InvalidPayload);
	Passed &= Expect("decoded typed values and header survive reuse of receive storage", Batch && Batch->GetHeader() == BatchHeader &&
		Batch->GetRecords().size() == 2 && Batch->GetRecords()[0] == CombatantSnapshot{Human} &&
		Batch->GetRecords()[1] == CombatantSnapshot{Stalker});

	BadStalker = GoldenStalker;
	BadStalker[0] = GoldenHuman[0];
	Passed &= Expect("a repeated participant can be framed", EncodeSnapshotBatch(BatchHeader, Records, Datagram).has_value());
	Passed &= ExpectError("one tick cannot carry two bodies for the same participant in a batch", CombatantSnapshotBatch::Decode(Bytes),
		BoundMessageError::InvalidPayload);
	BadStalker = GoldenStalker;
	BadStalker[4] = GoldenHuman[4];
	BadStalker[6] = 0x45;
	Passed &= Expect("a repeated object slot with a distinct generation can be framed", EncodeSnapshotBatch(BatchHeader, Records, Datagram).has_value());
	Passed &= ExpectError("one tick cannot carry two bodies for the same slot in a batch", CombatantSnapshotBatch::Decode(Bytes),
		BoundMessageError::InvalidPayload);
	return Passed;
}

constexpr JoinIdentity BaselineReceiver{0x8877665544332211ull, 37, 11};
constexpr BaselineBoundary Capture{0x12345678u, 0xfffffffau, 0};
constexpr auto GoldenBaseline = []
{
	xr_array<u8, 158> Bytes{};
	Bytes[0] = 0x01;
	Bytes[1] = 0x3f;
	std::ranges::copy(GoldenHuman, Bytes.begin() + 3);
	Bytes[66] = 0x02;
	Bytes[67] = 0x59;
	std::ranges::copy(GoldenStalker, Bytes.begin() + 69);
	return Bytes;
}();
constexpr BaselineManifest GoldenManifest{0x12345678u, 0xfffffffau, 0, 158, 2, 1};
constexpr CombatantSnapshot GoldenCombatants[] = {Human, Stalker};

static bool CheckGoldenBaseline()
{
	auto ReceiveStorage = GoldenBaseline;
	const auto Decoded = CombatantBaseline::Decode({BaselineReceiver, GoldenManifest, ReceiveStorage}, BaselineReceiver, Capture);
	ReceiveStorage.fill(0);
	bool Passed = Expect("the golden baseline publishes owned human and stalker state in stream order",
		Decoded && Decoded->GetIdentity() == BaselineReceiver && Decoded->GetBoundary() == Capture &&
		std::ranges::equal(Decoded->GetRecords(), GoldenCombatants));
	constexpr u8 Canary = 0x7b;
	xr_array<u8, 160> Output;
	Output.fill(Canary);
	const auto Bytes = xr_span(Output).subspan(1, 158);
	const auto Manifest = EncodeCombatantBaseline(Capture, GoldenCombatants, Bytes);
	Passed &= Expect("encoded public baseline matches independent record headers and payloads",
		Manifest && *Manifest == GoldenManifest && std::ranges::equal(Bytes, GoldenBaseline));
	Passed &= Expect("baseline encoding preserves the surrounding bytes", Output.front() == Canary && Output.back() == Canary);
	return Passed;
}

static bool CheckMutantWirePaths()
{
	constexpr CombatantSnapshot Typed[] = {Human, Stalker, Mutant};
	SnapshotRecordView Records[] = {
		{SnapshotRecordKind::HumanCombatant, GoldenHuman},
		{SnapshotRecordKind::StalkerCombatant, GoldenStalker},
		{MutantKind, GoldenMutant},
	};
	xr_array<u8, MaxMessageSize> Bytes;
	constexpr SnapshotBatchHeader Header{BaselineReceiver, 5, 6, 8, 200, 0};
	const auto Written = EncodeSnapshotBatch(Header, Records, Bytes);
	const auto Batch = Written ? CombatantSnapshotBatch::Decode(xr_span(Bytes).first(*Written)) :
		std::unexpected(BoundMessageError::InvalidPayload);
	bool Passed = Expect("a live batch accepts human, stalker and mutant together in stream order",
		Batch && std::ranges::equal(Batch->GetRecords(), Typed));

	SnapshotSendQueue SendQueue(BaselineReceiver, 100);
	const auto Count = SendQueue.Stage(Header, Typed, 10);
	bool SentMixed = false;
	const auto Submit = SendQueue.SubmitNext(11, [&](xr_span<const u8> Packet) noexcept
	{
		const auto Sent = CombatantSnapshotBatch::Decode(Packet);
		SentMixed = Sent && Sent->GetHeader() == Header && std::ranges::equal(Sent->GetRecords(), Typed);
		return SnapshotSendAttempt::Accepted;
	});
	Passed &= Expect("the live send queue stages and submits all three kinds", Count && *Count == 1 &&
		Submit == SnapshotSendResult::Submitted && SentMixed);

	auto ConflictingMutant = std::to_array(GoldenMutant);
	ConflictingMutant[0] = GoldenHuman[0];
	Records[2].Payload = ConflictingMutant;
	const auto Conflict = EncodeSnapshotBatch(Header, Records, Bytes);
	Passed &= ExpectError("a mutant cannot reuse a survivor participant in the same live batch",
		Conflict ? CombatantSnapshotBatch::Decode(xr_span(Bytes).first(*Conflict)) : std::unexpected(BoundMessageError::InvalidEnvelope),
		BoundMessageError::InvalidPayload);

	auto BaselineBytes = xr_span(Bytes);
	std::ranges::copy(GoldenBaseline, BaselineBytes.begin());
	const auto Offset = GoldenBaseline.size();
	BaselineBytes[Offset] = 0x03;
	BaselineBytes[Offset + 1] = 88;
	BaselineBytes[Offset + 2] = 0;
	std::ranges::copy(GoldenMutant, BaselineBytes.begin() + Offset + 3);
	auto Manifest = GoldenManifest;
	Manifest.ByteCount += 3 + sizeof(GoldenMutant);
	++Manifest.RecordCount;
	const auto Staged = BaselineBytes.first(Manifest.ByteCount);
	const auto Baseline = CombatantBaseline::Decode({BaselineReceiver, Manifest, Staged}, BaselineReceiver, Capture);
	xr_array<u8, MaxCombatantBaselineBytes> Encoded;
	const auto EncodedManifest = EncodeCombatantBaseline(Capture, Typed, Encoded);
	Passed &= Expect("the mixed baseline encoder matches the independent stream",
		EncodedManifest && *EncodedManifest == Manifest && std::ranges::equal(xr_span(Encoded).first(Manifest.ByteCount), Staged));
	Staged[Offset + 3 + 4] = GoldenStalker[4];
	Staged[Offset + 3 + 6] = 0x45;
	Passed &= ExpectError("a mutant cannot reuse a stalker's object slot even with a distinct generation",
		CombatantBaseline::Decode({BaselineReceiver, Manifest, Staged}, BaselineReceiver, Capture), BaselineRecordsError::InvalidRecord);
	std::ranges::fill(Staged, u8{0});
	Passed &= Expect("the mixed baseline owns its typed records after its buffer is overwritten",
		Baseline && std::ranges::equal(Baseline->GetRecords(), Typed));
	return Passed;
}

static bool CheckMutantCatchUp()
{
	using namespace Multiplayer::Coop;
	xr_array<u8, CatchUpSpawnHeaderSize + sizeof(GoldenMutant)> Payload;
	PayloadWriter Writer(Payload);
	const auto HeaderWritten = Writer.WriteInteger(u32{17}) && Writer.WriteInteger(u32{9}) && Writer.WriteInteger(u64{71}) &&
		Writer.WriteInteger(u32{101}) && Writer.WriteInteger(u8{6}) && Writer.WriteBytes(GoldenMutant);
	if (!Expect("mutant catch-up fixture fits its payload", HeaderWritten))
	{
		return false;
	}
	xr_array<u8, MaxMessageSize> Bytes;
	const auto Frame = [&]
	{
		const auto Size = Multiplayer::Wire::Detail::EncodeBoundMessage(MessageType::CatchUpStateEvent, BaselineReceiver, 12, Payload, Bytes);
		return Size ? xr_span<const u8>(Bytes).first(*Size) : xr_span<const u8>{};
	};
	const auto SpawnFrame = Frame();
	const auto Spawn = DecodeCatchUpSpawn(SpawnFrame);
	const CatchUpCombatantEvent Event{BaselineReceiver, 12, 17, 9, 71, 101, Mutant};
	xr_array<u8, MaxMessageSize> Encoded;
	const auto SpawnSize = EncodeCatchUpSpawn(Event, Encoded);
	bool Passed = Expect("the mutant spawn tag enters the spawn path and encodes the exact frame",
		Spawn && Spawn->Snapshot == Event.Snapshot && Spawn->Identity == Event.Identity && Spawn->MessageSequence == Event.MessageSequence &&
		Spawn->BaselineId == 17 && Spawn->StateEventSequence == 9 && Spawn->EventId == 71 && Spawn->ServerTick == 101 &&
		SpawnSize && std::ranges::equal(SpawnFrame, xr_span(Encoded).first(*SpawnSize)));
	Payload[20] = 7;
	Passed &= Expect("the mutant death tag rejects a live body", !DecodeCatchUpCombatant(Frame()));
	Payload[CatchUpSpawnHeaderSize + 49] = 0x08;
	const auto DeathFrame = Frame();
	const auto Death = DecodeCatchUpCombatant(DeathFrame);
	auto Corpse = Mutant;
	Corpse.State.Flags = SnapshotMutantDead;
	auto DeathEvent = Event;
	DeathEvent.Snapshot = Corpse;
	DeathEvent.Change = CatchUpCombatantChange::MutantDeath;
	const auto DeathSize = EncodeCatchUpCombatant(DeathEvent, Encoded);
	Passed &= Expect("a flagged mutant corpse enters the reliable death path and encodes the exact frame", Death &&
		Death->Change == DeathEvent.Change && Death->Snapshot == DeathEvent.Snapshot && !DecodeCatchUpSpawn(DeathFrame) &&
		DeathSize && std::ranges::equal(DeathFrame, xr_span(Encoded).first(*DeathSize)) && !EncodeCatchUpSpawn(DeathEvent, Encoded));
	DeathEvent.Snapshot = Mutant;
	Passed &= Expect("the encoder rejects a live mutant death event", !EncodeCatchUpCombatant(DeathEvent, Encoded));
	auto DeadStalker = Stalker;
	DeadStalker.State.Flags |= SnapshotStalkerDead;
	DeathEvent.Snapshot = DeadStalker;
	Passed &= Expect("the encoder rejects a stalker corpse passed as a mutant death", !EncodeCatchUpCombatant(DeathEvent, Encoded));
	DeathEvent.Snapshot = Corpse;
	DeathEvent.Change = CatchUpCombatantChange::StalkerDeath;
	Passed &= Expect("the encoder rejects a mutant corpse passed as a stalker death", !EncodeCatchUpCombatant(DeathEvent, Encoded));
	Payload[20] = 4;
	Passed &= Expect("a mutant body cannot pass through the stalker death tag", !DecodeCatchUpCombatant(Frame()));
	return Passed;
}

static bool CheckBaselineScope()
{
	constexpr StagedBaseline Staged{BaselineReceiver, GoldenManifest, GoldenBaseline};
	constexpr JoinIdentity OtherScopes[]{
		{BaselineReceiver.ServerSession + 1, BaselineReceiver.WorldEpoch, BaselineReceiver.ConnectionEpoch},
		{BaselineReceiver.ServerSession, BaselineReceiver.WorldEpoch + 1, BaselineReceiver.ConnectionEpoch},
		{BaselineReceiver.ServerSession, BaselineReceiver.WorldEpoch, BaselineReceiver.ConnectionEpoch + 1},
	};
	bool Passed = true;
	for (const auto Other : OtherScopes)
	{
		Passed &= ExpectError("the staged baseline requires the exact receiver",
			CombatantBaseline::Decode(Staged, Other, Capture), BaselineRecordsError::IdentityMismatch);
	}
	auto ForeignMalformed = Staged;
	ForeignMalformed.Identity = OtherScopes[2];
	ForeignMalformed.Manifest.CaptureTick++;
	ForeignMalformed.Manifest.RecordCount = 33;
	Passed &= ExpectError("foreign data is rejected before capture or record diagnostics",
		CombatantBaseline::Decode(ForeignMalformed, BaselineReceiver, Capture), BaselineRecordsError::IdentityMismatch);

	constexpr JoinIdentity Unbound{BaselineReceiver.ServerSession, BaselineReceiver.WorldEpoch, 0};
	Passed &= ExpectError("unbound scopes cannot validate a baseline",
		CombatantBaseline::Decode({Unbound, GoldenManifest, GoldenBaseline}, Unbound, Capture), BaselineRecordsError::IdentityMismatch);

	constexpr BaselineBoundary OtherCaptures[]{
		{Capture.BaselineId + 1, Capture.CaptureTick, Capture.EventWatermark},
		{Capture.BaselineId, Capture.CaptureTick + 1, Capture.EventWatermark},
		{Capture.BaselineId, Capture.CaptureTick, Capture.EventWatermark + 1},
	};
	for (const auto Other : OtherCaptures)
	{
		Passed &= ExpectError("baseline ID, capture tick and event watermark must all match the selection",
			CombatantBaseline::Decode(Staged, BaselineReceiver, Other), BaselineRecordsError::BaselineMismatch);
	}
	return Passed;
}

static bool CheckBaselineInvalidRecords()
{
	auto Bytes = GoldenBaseline;
	Bytes[66] = 0xff;
	bool Passed = ExpectError("a later unsupported kind prevents publication",
		CombatantBaseline::Decode({BaselineReceiver, GoldenManifest, Bytes}, BaselineReceiver, Capture), BaselineRecordsError::InvalidRecord);
	Bytes = GoldenBaseline;
	Bytes[69 + 84] = 0xff;
	Passed &= ExpectError("a valid record frame with an invalid body prevents publication",
		CombatantBaseline::Decode({BaselineReceiver, GoldenManifest, Bytes}, BaselineReceiver, Capture), BaselineRecordsError::InvalidRecord);
	Bytes = GoldenBaseline;
	Bytes[69] = Bytes[3];
	Passed &= ExpectError("a second body for the same participant is rejected",
		CombatantBaseline::Decode({BaselineReceiver, GoldenManifest, Bytes}, BaselineReceiver, Capture), BaselineRecordsError::InvalidRecord);
	Bytes = GoldenBaseline;
	Bytes[69 + 4] = Bytes[3 + 4];
	Bytes[69 + 6] = 0x45;
	Passed &= ExpectError("a second generation in the same slot is rejected",
		CombatantBaseline::Decode({BaselineReceiver, GoldenManifest, Bytes}, BaselineReceiver, Capture), BaselineRecordsError::InvalidRecord);

	auto Manifest = GoldenManifest;
	Manifest.RecordCount = 1;
	Passed &= ExpectError("a smaller declared count cannot hide a record",
		CombatantBaseline::Decode({BaselineReceiver, Manifest, GoldenBaseline}, BaselineReceiver, Capture), BaselineRecordsError::TrailingData);
	Manifest.RecordCount = 3;
	Passed &= ExpectError("a larger declared count cannot publish a partial capture",
		CombatantBaseline::Decode({BaselineReceiver, Manifest, GoldenBaseline}, BaselineReceiver, Capture), BaselineRecordsError::MissingRecords);
	Manifest = GoldenManifest;
	Manifest.ByteCount = 67;
	Passed &= ExpectError("a truncated last record header is rejected",
		CombatantBaseline::Decode({BaselineReceiver, Manifest, xr_span(GoldenBaseline).first(67)}, BaselineReceiver, Capture),
		BaselineRecordsError::TruncatedHeader);
	Manifest.ByteCount = 157;
	Passed &= ExpectError("a truncated last record body is rejected",
		CombatantBaseline::Decode({BaselineReceiver, Manifest, xr_span(GoldenBaseline).first(157)}, BaselineReceiver, Capture),
		BaselineRecordsError::TruncatedPayload);
	Passed &= ExpectError("the staged byte count must match the manifest",
		CombatantBaseline::Decode({BaselineReceiver, GoldenManifest, xr_span(GoldenBaseline).first(157)}, BaselineReceiver, Capture),
		BaselineRecordsError::ByteCountMismatch);
	Manifest = GoldenManifest;
	Manifest.ChunkCount = 2;
	Passed &= ExpectError("typed decode preserves manifest validation",
		CombatantBaseline::Decode({BaselineReceiver, Manifest, GoldenBaseline}, BaselineReceiver, Capture), BaselineRecordsError::InvalidManifest);
	return Passed;
}

static bool CheckBaselineEncodeAndCountLimits()
{
	xr_array<u8, 33 * 92> Output;
	Output.fill(0xa7);
	const auto Before = Output;
	constexpr BaselineManifest Empty{0x12345678u, 0xfffffffau, 0, 0, 0, 0};
	const auto DecodedEmpty = CombatantBaseline::Decode({BaselineReceiver, Empty, {}}, BaselineReceiver, Capture);
	bool Passed = Expect("empty capture is valid with no chunks or records", EncodeCombatantBaseline(Capture, {}, {}) == Empty &&
		DecodedEmpty && DecodedEmpty->GetRecords().empty() && DecodedEmpty->GetBoundary() == Capture);
	Passed &= ExpectError("short output is rejected",
		EncodeCombatantBaseline(Capture, GoldenCombatants, xr_span(Output).first(157)), CombatantBaselineEncodeError::OutputTooSmall);
	auto Invalid = Stalker;
	Invalid.State.AimPitch = 16385;
	const CombatantSnapshot BadRecords[] = {Human, Invalid};
	Passed &= ExpectError("invalid later state does not publish an earlier record",
		EncodeCombatantBaseline(Capture, BadRecords, Output), CombatantBaselineEncodeError::InvalidRecord);
	Invalid = Stalker;
	Invalid.State.Participant = Human.State.Participant;
	const CombatantSnapshot Duplicated[] = {Human, Invalid};
	Passed &= ExpectError("encoder rejects duplicate participants as well",
		EncodeCombatantBaseline(Capture, Duplicated, Output), CombatantBaselineEncodeError::InvalidRecord);
	Invalid = Stalker;
	Invalid.State.Body.ObjectId = Human.State.Body.ObjectId;
	const CombatantSnapshot DuplicateSlots[] = {Human, Invalid};
	Passed &= ExpectError("encoder rejects duplicate engine slots as well",
		EncodeCombatantBaseline(Capture, DuplicateSlots, Output), CombatantBaselineEncodeError::InvalidRecord);

	xr_array<CombatantSnapshot, 33> TooMany{};
	xr_array<u8, 33 * 92> Oversized{};
	for (u8 Index = 0; Index < TooMany.size(); ++Index)
	{
		auto Body = Stalker;
		Body.State.Participant.Value = 0x01020300u + Index;
		Body.State.Body.ObjectId = static_cast<u16>(0x1200u + Index);
		TooMany[Index] = Body;
		auto Record = xr_span(Oversized).subspan(static_cast<std::size_t>(Index) * 92, 92);
		Record[0] = 0x02;
		Record[1] = 0x59;
		std::ranges::copy(GoldenStalker, Record.begin() + 3);
		Record[3] = Index;
		Record[7] = Index;
	}
	Passed &= ExpectError("a valid 33-body stream exceeds the combatant cap",
		CombatantBaseline::Decode({BaselineReceiver, {Capture.BaselineId, Capture.CaptureTick, Capture.EventWatermark, 3036, 33, 3},
			Oversized}, BaselineReceiver, Capture), BaselineRecordsError::InvalidRecord);
	Passed &= ExpectError("33 distinct combatants are also rejected on encode",
		EncodeCombatantBaseline(Capture, TooMany, Output), CombatantBaselineEncodeError::InvalidRecord);
	Passed &= Expect("failed encodes preserve the whole output span", Output == Before);
	return Passed;
}

static bool CheckChunkedCombatantBaseline()
{
	xr_array<CombatantSnapshot, 32> Bodies{};
	for (u32 Index = 0; Index < Bodies.size(); ++Index)
	{
		auto Body = Stalker;
		Body.State.Participant = {Index + 1};
		Body.State.Body = {static_cast<u16>(Index), Index + 1, 1};
		Bodies[Index] = Body;
	}
	xr_array<u8, 2944> Stream;
	const auto Manifest = EncodeCombatantBaseline(Capture, Bodies, Stream);
	if (!Expect("32 stalkers require three chunks with an exact tail", Manifest &&
		Manifest->RecordCount == 32 && Manifest->ByteCount == 2944 && Manifest->ChunkCount == 3))
	{
		return false;
	}
	xr_array<u8, 2944> Storage;
	xr_array<u8, 1100> Datagram;
	BaselineStagingBudget Budget(Storage.size(), 1);
	BaselineStaging Staging(BaselineReceiver, Storage, Budget.TryReserve(Storage.size()).value());
	const auto BeginSize = EncodeBaselineBegin({BaselineReceiver, 7, *Manifest}, Datagram);
	const auto Begin = BeginSize ? DecodeBaselineBegin(xr_span(Datagram).first(*BeginSize)) : std::unexpected(BoundMessageError::InvalidEnvelope);
	bool Passed = Expect("typed manifest goes through the reliable begin codec", Begin && Staging.Begin(*Begin).has_value());
	for (const u16 Index : {u16{2}, u16{1}, u16{0}})
	{
		const std::size_t Offset = Index * 1024u;
		const auto Bytes = xr_span(Stream).subspan(Offset, std::min<std::size_t>(1024, Stream.size() - Offset));
		const auto Size = EncodeBaselineChunk({BaselineReceiver, 8u + Index, Capture.BaselineId, Index, Bytes}, Datagram);
		const auto Chunk = Size ? DecodeBaselineChunk(xr_span(Datagram).first(*Size)) : std::unexpected(BoundMessageError::InvalidEnvelope);
		Passed &= Expect("typed snapshot chunks can arrive in reverse order across record boundaries",
			Chunk && Staging.AddChunk(*Chunk).has_value());
	}
	const auto EndSize = EncodeBaselineEnd({BaselineReceiver, 11, Capture.BaselineId}, Datagram);
	const auto End = EndSize ? DecodeBaselineEnd(xr_span(Datagram).first(*EndSize)) : std::unexpected(BoundMessageError::InvalidEnvelope);
	if (!Expect("typed end frame decodes", End.has_value()))
	{
		return false;
	}
	const auto Staged = Staging.Finish(*End);
	if (!Expect("the completed staged view has the full public capture", Staged.has_value()))
	{
		return false;
	}
	const auto Typed = CombatantBaseline::Decode(*Staged, BaselineReceiver, Capture);
	Passed &= Expect("a complete staged capture decodes all 32 bodies in original order",
		Typed && Typed->GetBoundary() == Capture && std::ranges::equal(Typed->GetRecords(), Bodies));
	return Passed;
}

bool RunBaseline()
{
	bool Passed = CheckGoldenBaseline();
	Passed &= CheckBaselineScope();
	Passed &= CheckBaselineInvalidRecords();
	Passed &= CheckBaselineEncodeAndCountLimits();
	Passed &= CheckChunkedCombatantBaseline();
	if (!Passed)
	{
		return false;
	}
	std::puts("Combatant baseline codec checks passed");
	return true;
}

bool Run()
{
	bool Passed = CheckGolden(Human, SnapshotRecordKind::HumanCombatant, xr_span(GoldenHuman));
	Passed &= CheckGolden(Stalker, SnapshotRecordKind::StalkerCombatant, xr_span(GoldenStalker));
	Passed &= CheckShape(GoldenHuman, SnapshotRecordKind::HumanCombatant, SnapshotRecordKind::StalkerCombatant);
	Passed &= CheckShape(GoldenStalker, SnapshotRecordKind::StalkerCombatant, SnapshotRecordKind::HumanCombatant);
	Passed &= CheckInvalidFields();
	Passed &= CheckBoundariesAndAtomicWrites();
	Passed &= CheckMixedBatch();
	Passed &= CheckGolden(Mutant, MutantKind, xr_span(GoldenMutant));
	Passed &= CheckShape(GoldenMutant, MutantKind, SnapshotRecordKind::StalkerCombatant);
	Passed &= CheckMutantFields();
	Passed &= CheckMutantWirePaths();
	Passed &= CheckMutantCatchUp();
	if (!Passed)
	{
		return false;
	}
	std::puts("Combatant snapshot codec checks passed");
	return true;
}
}
