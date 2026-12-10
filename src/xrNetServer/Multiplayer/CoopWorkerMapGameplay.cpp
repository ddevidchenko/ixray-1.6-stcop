#include "CoopWorkerMapGameplay.h"
#include "WireEndian.h"

#include <algorithm>
#include <bit>

namespace Multiplayer::Coop::Ipc
{
namespace
{
using Wire::Detail::ReadLittleEndian;
using Wire::Detail::WriteLittleEndian;

constexpr xr_array<u8, 4> MapSignature{'C', 'M', 'B', 10};
constexpr u8 MapRequestKind = 1;
constexpr u8 MapReplyKind = 2;
constexpr std::size_t MapActorSize = 26;
constexpr std::size_t PortalCountOffset = 42;
constexpr std::size_t ActionCountOffset = 43;
constexpr std::size_t ReceiptCountOffset = 44;
constexpr std::size_t ViewCueCountOffset = 45;
constexpr std::size_t StalkerCountOffset = 46;
constexpr std::size_t MutantCountOffset = 47;

static_assert(MapGameplayInputSize == MapActorSize + sizeof(u32) + Detail::GameplayInputSize);
static_assert(MapActorSampleSize == MapActorSize + sizeof(u8) + ActorSnapshotSize);
static_assert(MapActionReceiptSize == MapActorSize + sizeof(u32) + sizeof(u64));
static_assert(MapActionInputSize == MapActorSize + 3 * sizeof(u32) + 2 * sizeof(u8));
static_assert(MapViewCueSize == 1 + EffectorSection::Capacity + sizeof(u32));
static_assert(MaxMapGameplayPacketBytes <= MaxSnapshotPayload);
static_assert(MaxWorkerSurvivors <= 16 && MaxWorkerSurvivors * MaxViewCues <= 0xFF);

bool ValidKey(MapGameplayKey Key) noexcept
{
	return Key.World.ServerSession && Key.World.WorldEpoch && Key.Worker.Incarnation && Key.RequestId;
}

Frame EncodeKey(MapGameplayKey Key, u8 Kind, u8 Count) noexcept
{
	Frame Bytes{MapSignature[0], MapSignature[1], MapSignature[2], MapSignature[3], Kind, 0, 0, Count};
	const auto Fields = xr_span(Bytes);
	WriteLittleEndian(Fields.subspan<8, 8>(), Key.World.ServerSession);
	WriteLittleEndian(Fields.subspan<16, 4>(), Key.World.WorldEpoch);
	WriteLittleEndian(Fields.subspan<20, 4>(), Key.Worker.Map);
	WriteLittleEndian(Fields.subspan<24, 8>(), Key.Worker.Incarnation);
	WriteLittleEndian(Fields.subspan<32, 4>(), Key.RequestId);
	return Bytes;
}

bool Zero(xr_span<const u8> Bytes) noexcept
{
	return std::ranges::all_of(Bytes, [](u8 Byte) { return Byte == 0; });
}

std::optional<MapGameplayKey> DecodeKey(const Frame& Packet, u8 Kind) noexcept
{
	const auto Bytes = xr_span(Packet);
	if (!std::ranges::equal(Bytes.first<4>(), MapSignature) || Bytes[4] != Kind || Bytes[5] ||
		Bytes[7] > MaxWorkerSurvivors || !Zero(Bytes.subspan<MutantCountOffset + 1>()) ||
		(Kind == MapRequestKind && (Bytes[StalkerCountOffset] || Bytes[MutantCountOffset])))
	{
		return {};
	}
	const MapGameplayKey Key{
		{ReadLittleEndian<u64>(Bytes.subspan<8, 8>()), ReadLittleEndian<u32>(Bytes.subspan<16, 4>())},
		{ReadLittleEndian<u32>(Bytes.subspan<20, 4>()), ReadLittleEndian<u64>(Bytes.subspan<24, 8>())},
		ReadLittleEndian<u32>(Bytes.subspan<32, 4>())
	};
	return ValidKey(Key) ? std::optional(Key) : std::nullopt;
}

template <class Snapshot>
bool WriteNpcRecords(xr_span<const Snapshot> Records, xr_span<u8>& Bytes) noexcept
{
	for (const auto& Record : Records)
	{
		const auto Encoded = Wire::EncodeCombatantSnapshot(Record, Bytes);
		if (!Encoded)
		{
			return false;
		}
		Bytes = Bytes.subspan(Encoded->Payload.size());
	}
	return true;
}

// The reply header fixes the byte count for each typed section before decoding starts.
template <class Snapshot>
bool ReadNpcRecords(xr_span<Snapshot> Records, Wire::SnapshotRecordKind Kind, xr_span<const u8>& Bytes) noexcept
{
	const auto BodySize = Wire::CombatantRecordBodySize(Kind);
	for (auto& Record : Records)
	{
		const auto Decoded = Wire::DecodeCombatantSnapshot({Kind, Bytes.first(BodySize)});
		const auto* Typed = Decoded ? std::get_if<Snapshot>(&*Decoded) : nullptr;
		if (!Typed)
		{
			return false;
		}
		Record = *Typed;
		Bytes = Bytes.subspan(BodySize);
	}
	return true;
}

bool ValidActor(const MapActor& Actor) noexcept
{
	return Actor.Profile && Actor.LeaseGeneration && Actor.Body.IsAssigned();
}

template <class Name>
void WriteName(const Name& Value, xr_span<u8, Name::Capacity> Field) noexcept
{
	std::ranges::copy(Value.View(), Field.begin());
}

void WriteActor(const MapActor& Actor, xr_span<u8, MapActorSize> Fields) noexcept
{
	WriteLittleEndian(Fields.subspan<0, 8>(), Actor.Profile);
	WriteLittleEndian(Fields.subspan<8, 8>(), Actor.LeaseGeneration);
	WriteLittleEndian(Fields.subspan<16, 2>(), Actor.Body.ObjectId);
	WriteLittleEndian(Fields.subspan<18, 4>(), Actor.Body.Generation);
	WriteLittleEndian(Fields.subspan<22, 4>(), Actor.Body.LifeId);
}

MapActor ReadActor(xr_span<const u8, MapActorSize> Fields) noexcept
{
	return {ReadLittleEndian<u64>(Fields.subspan<0, 8>()), ReadLittleEndian<u64>(Fields.subspan<8, 8>()),
		{ReadLittleEndian<u16>(Fields.subspan<16, 2>()), ReadLittleEndian<u32>(Fields.subspan<18, 4>()),
			ReadLittleEndian<u32>(Fields.subspan<22, 4>())}};
}

bool SameLife(const MapActor& First, const MapActor& Second) noexcept
{
	return First.Profile == Second.Profile && First.Body.LifeId == Second.Body.LifeId;
}

bool ValidInput(const MapGameplayInput& Input, xr_span<const MapGameplayInput> Previous) noexcept
{
	return ValidActor(Input.Actor) && Input.ConnectionEpoch && Input.Command.IsValid() &&
		std::ranges::none_of(Previous, [&](const MapGameplayInput& Prior) { return SameLife(Prior.Actor, Input.Actor); });
}

bool ValidAction(const MapActionInput& Input, xr_span<const MapActionInput> Previous) noexcept
{
	if (!ValidActor(Input.Actor) || !Input.ConnectionEpoch || !Input.Action.IsValid())
	{
		return false;
	}
	u8 SameLifeCount = 0;
	for (const auto& Prior : Previous)
	{
		if (!SameLife(Prior.Actor, Input.Actor))
		{
			continue;
		}
		++SameLifeCount;
		if (SameLifeCount == MaxInputActions || Prior.Action.Id == Input.Action.Id)
		{
			return false;
		}
	}
	return true;
}

bool ValidReceipt(const MapActionReceipt& Receipt, xr_span<const MapActionReceipt> Previous) noexcept
{
	return ValidActor(Receipt.Actor) && Receipt.ConnectionEpoch &&
		std::ranges::none_of(Previous, [&](const MapActionReceipt& Prior) { return SameLife(Prior.Actor, Receipt.Actor); });
}

bool ValidSample(const MapActor& Actor, xr_span<const MapActorSample> Previous) noexcept
{
	return ValidActor(Actor) && std::ranges::none_of(Previous, [&](const MapActorSample& Prior) {
		return SameLife(Prior.Actor, Actor) || Prior.Actor.Body.ObjectId == Actor.Body.ObjectId;
	});
}
}

std::optional<MapGameplayPacket> EncodeMapGameplayRequest(MapGameplayKey Key, xr_span<const MapGameplayInput> Inputs, MapActionBatch Actions) noexcept
{
	if (!ValidKey(Key) || Inputs.size() > MaxWorkerSurvivors ||
		Actions.Inputs.size() > MaxMapActions || Actions.Receipts.size() > MaxWorkerSurvivors)
	{
		return {};
	}
	MapGameplayPacket Packet{EncodeKey(Key, MapRequestKind, static_cast<u8>(Inputs.size()))};
	auto Bytes = xr_span<u8>(Packet.Bytes);
	for (std::size_t Index = 0; Index < Inputs.size(); ++Index)
	{
		const auto& Input = Inputs[Index];
		if (!ValidInput(Input, Inputs.first(Index)))
		{
			return {};
		}
		const auto Record = Bytes.first<MapGameplayInputSize>();
		WriteActor(Input.Actor, Record.first<MapActorSize>());
		WriteLittleEndian(Record.subspan<MapActorSize, sizeof(u32)>(), Input.ConnectionEpoch);
		Detail::WriteGameplayInput(Input.Command, Record.last<Detail::GameplayInputSize>());
		Bytes = Bytes.subspan(MapGameplayInputSize);
	}
	Packet.Header[ActionCountOffset] = static_cast<u8>(Actions.Inputs.size());
	Packet.Header[ReceiptCountOffset] = static_cast<u8>(Actions.Receipts.size());
	for (std::size_t Index = 0; Index < Actions.Inputs.size(); ++Index)
	{
		const auto& [Actor, Epoch, Action] = Actions.Inputs[Index];
		if (!ValidAction(Actions.Inputs[Index], Actions.Inputs.first(Index)))
		{
			return {};
		}
		const auto Record = Bytes.first<MapActionInputSize>();
		WriteActor(Actor, Record.first<MapActorSize>());
		WriteLittleEndian(Record.subspan<MapActorSize, 4>(), Epoch);
		WriteLittleEndian(Record.subspan<MapActorSize + 4, 4>(), Action.Id);
		WriteLittleEndian(Record.subspan<MapActorSize + 8, 4>(), Action.CommandSequence);
		Record[MapActionInputSize - 2] = static_cast<u8>(Action.Kind);
		Record.back() = Action.Parameter;
		Bytes = Bytes.subspan(MapActionInputSize);
	}
	for (std::size_t Index = 0; Index < Actions.Receipts.size(); ++Index)
	{
		const auto& [Actor, Epoch, Demand] = Actions.Receipts[Index];
		if (!ValidReceipt(Actions.Receipts[Index], Actions.Receipts.first(Index)))
		{
			return {};
		}
		const auto Record = Bytes.first<MapActionReceiptSize>();
		WriteActor(Actor, Record.first<MapActorSize>());
		WriteLittleEndian(Record.subspan<MapActorSize, 4>(), Epoch);
		WriteLittleEndian(Record.last<8>(), Demand);
		Bytes = Bytes.subspan(MapActionReceiptSize);
	}
	Packet.Size = static_cast<u16>(Packet.Bytes.size() - Bytes.size());
	return Packet;
}

std::optional<MapGameplayRequest> DecodeMapGameplayRequest(const Frame& Packet) noexcept
{
	const auto Key = DecodeKey(Packet, MapRequestKind);
	if (!Key || Packet[6] || !Zero(xr_span(Packet).subspan<36, 7>()) || Packet[ViewCueCountOffset])
	{
		return {};
	}
	const MapGameplayRequest Request{*Key, Packet[7], Packet[ActionCountOffset], Packet[ReceiptCountOffset]};
	return MapGameplayRequestSize(Request) ? std::optional(Request) : std::nullopt;
}

std::optional<xr_array<MapGameplayInput, MaxWorkerSurvivors>> DecodeMapGameplayInputs(
	const MapGameplayRequest& Request, xr_span<const u8> Payload) noexcept
{
	if (Request.InputCount > MaxWorkerSurvivors || Payload.size() != Request.InputCount * MapGameplayInputSize)
	{
		return {};
	}
	xr_array<MapGameplayInput, MaxWorkerSurvivors> Inputs{};
	for (std::size_t Index = 0; Index < Request.InputCount; ++Index)
	{
		const auto Record = Payload.first<MapGameplayInputSize>();
		const auto Command = Detail::ReadGameplayInput(Record.last<Detail::GameplayInputSize>());
		if (!Command)
		{
			return {};
		}
		auto& Input = Inputs[Index];
		Input = {ReadActor(Record.first<MapActorSize>()), ReadLittleEndian<u32>(Record.subspan<MapActorSize, sizeof(u32)>()), *Command};
		if (!ValidInput(Input, xr_span(Inputs).first(Index)))
		{
			return {};
		}
		Payload = Payload.subspan(MapGameplayInputSize);
	}
	return Inputs;
}

std::optional<u16> MapGameplayRequestSize(const MapGameplayRequest& Request) noexcept
{
	if (Request.InputCount > MaxWorkerSurvivors || Request.ActionCount > MaxMapActions || Request.ReceiptCount > MaxWorkerSurvivors)
	{
		return {};
	}
	return static_cast<u16>(Request.InputCount * MapGameplayInputSize + Request.ActionCount * MapActionInputSize +
		Request.ReceiptCount * MapActionReceiptSize);
}

std::optional<MapGameplayInputs> DecodeMapGameplayBatch(const MapGameplayRequest& Request, xr_span<const u8> Payload) noexcept
{
	const auto Size = MapGameplayRequestSize(Request);
	if (!Size || Payload.size() != *Size)
	{
		return {};
	}
	const auto MovementSize = Request.InputCount * MapGameplayInputSize;
	const auto Movement = DecodeMapGameplayInputs(Request, Payload.first(MovementSize));
	if (!Movement)
	{
		return {};
	}
	MapGameplayInputs Inputs{*Movement};
	Payload = Payload.subspan(MovementSize);
	for (std::size_t Index = 0; Index < Request.ActionCount; ++Index)
	{
		const auto Record = Payload.first<MapActionInputSize>();
		auto& Input = Inputs.Actions[Index];
		Input = {ReadActor(Record.first<MapActorSize>()), ReadLittleEndian<u32>(Record.subspan<MapActorSize, 4>()),
			{ReadLittleEndian<u32>(Record.subspan<MapActorSize + 4, 4>()), ReadLittleEndian<u32>(Record.subspan<MapActorSize + 8, 4>()),
				static_cast<InputActionKind>(Record[MapActionInputSize - 2]), Record.back()}};
		if (!ValidAction(Input, xr_span(Inputs.Actions).first(Index)))
		{
			return {};
		}
		Payload = Payload.subspan(MapActionInputSize);
	}
	for (std::size_t Index = 0; Index < Request.ReceiptCount; ++Index)
	{
		const auto Record = Payload.first<MapActionReceiptSize>();
		auto& Receipt = Inputs.Receipts[Index];
		Receipt = {ReadActor(Record.first<MapActorSize>()), ReadLittleEndian<u32>(Record.subspan<MapActorSize, 4>()),
			ReadLittleEndian<u64>(Record.last<8>())};
		if (!ValidReceipt(Receipt, xr_span(Inputs.Receipts).first(Index)))
		{
			return {};
		}
		Payload = Payload.subspan(MapActionReceiptSize);
	}
	return Inputs;
}

std::optional<MapGameplayPacket> EncodeMapGameplayReply(const MapGameplayReply& Reply) noexcept
{
	if (!ValidKey(Reply.Key) || (Reply.Capture &&
		(Reply.Capture->Count > MaxWorkerSurvivors || !FitsWorkerNpcRoster(Reply.Capture->StalkerCount, Reply.Capture->MutantCount))))
	{
		return {};
	}
	MapGameplayPacket Packet{EncodeKey(Reply.Key, MapReplyKind, Reply.Capture ? Reply.Capture->Count : 0)};
	if (!Reply.Capture)
	{
		return Packet;
	}
	const auto& Capture = *Reply.Capture;
	Packet.Header[6] = 1;
	auto Header = xr_span(Packet.Header);
	WriteLittleEndian(Header.subspan<36, 4>(), Capture.Tick);
	WriteLittleEndian(Header.subspan<40, 2>(), Capture.StagedInputs);

	const auto Roster = Capture.Actors();
	auto Bytes = xr_span<u8>(Packet.Bytes);
	for (std::size_t Index = 0; Index < Roster.size(); ++Index)
	{
		const auto& Sample = Roster[Index];
		if (Sample.State.Tick != Capture.Tick || !ValidSample(Sample.Actor, Roster.first(Index)) ||
			(Sample.Portal && (!Sample.State.Alive || Sample.Portal->View().empty())))
		{
			return {};
		}
		const auto Record = Bytes.first<MapActorSampleSize>();
		WriteActor(Sample.Actor, Record.first<MapActorSize>());
		Record[MapActorSize] = Detail::ActorSnapshotFlags(Sample.State);
		const auto State = EncodeActorSnapshot(Sample.State);
		std::ranges::copy(State, Record.last<ActorSnapshotSize>().begin());
		Bytes = Bytes.subspan(MapActorSampleSize);
	}
	// Each portal record follows the poses with a roster index and a zero-padded name.
	for (u8 Index = 0; Index < Capture.Count; ++Index)
	{
		if (const auto& Portal = Roster[Index].Portal)
		{
			Bytes[0] = Index;
			WriteName(*Portal, Bytes.subspan<1, PortalName::Capacity>());
			Bytes = Bytes.subspan(MapPortalSampleSize);
			++Packet.Header[PortalCountOffset];
		}
	}
	for (u8 Index = 0; Index < Capture.Count; ++Index)
	{
		if (const auto& Head = Roster[Index].ActionResult)
		{
			const auto Outcome = Wire::Detail::EncodeActionOutcome(Head->Result);
			if (!Outcome || Head->Body != Roster[Index].Actor.Body || !Head->ConnectionEpoch)
			{
				return {};
			}
			const auto Record = Bytes.first<MapActionResultSize>();
			Record[0] = Index;
			WriteLittleEndian(Record.subspan<1, 4>(), Head->ConnectionEpoch);
			WriteLittleEndian(Record.subspan<5, 8>(), Head->DemandId);
			std::ranges::copy(*Outcome, Record.last<Wire::Detail::ActionOutcomeSize>().begin());
			Bytes = Bytes.subspan(MapActionResultSize);
			++Packet.Header[ActionCountOffset];
		}
	}
	// Each view cue follows with a roster index, a zero-padded effector section and a scale, in recording order.
	for (u8 Index = 0; Index < Capture.Count; ++Index)
	{
		for (const auto& Cue : Roster[Index].Cues.View())
		{
			if (!Cue.Valid())
			{
				return {};
			}
			const auto Record = Bytes.first<MapViewCueSize>();
			Record[0] = Index;
			WriteName(Cue.Effector, Record.subspan<1, EffectorSection::Capacity>());
			WriteLittleEndian(Record.last<sizeof(u32)>(), std::bit_cast<u32>(Cue.Scale));
			Bytes = Bytes.subspan(MapViewCueSize);
			++Packet.Header[ViewCueCountOffset];
		}
	}
	Packet.Header[StalkerCountOffset] = Capture.StalkerCount;
	Packet.Header[MutantCountOffset] = Capture.MutantCount;
	if (!WriteNpcRecords(Capture.Stalkers(), Bytes) || !WriteNpcRecords(Capture.Mutants(), Bytes))
	{
		return {};
	}
	Packet.Size = static_cast<u16>(Packet.Bytes.size() - Bytes.size());
	return Packet;
}

std::optional<u16> MapGameplayReplySize(const Frame& Packet, const MapGameplayRequest& Request) noexcept
{
	if (!MapGameplayRequestSize(Request) || DecodeKey(Packet, MapReplyKind) != Request.Key ||
		Packet[6] > 1 || Packet[ReceiptCountOffset])
	{
		return {};
	}
	const auto Header = xr_span(Packet);
	if (!Packet[6])
	{
		return !Packet[7] && Zero(Header.subspan<36>())
			? std::optional<u16>(0) : std::nullopt;
	}
	if (Packet[PortalCountOffset] > Packet[7] || Packet[ActionCountOffset] > Packet[7] ||
		Packet[ViewCueCountOffset] > Packet[7] * MaxViewCues ||
		!FitsWorkerNpcRoster(Packet[StalkerCountOffset], Packet[MutantCountOffset]) ||
		(static_cast<u32>(ReadLittleEndian<u16>(Header.subspan<40, 2>())) >> Request.InputCount))
	{
		return {};
	}
	return static_cast<u16>(Packet[7] * MapActorSampleSize + Packet[PortalCountOffset] * MapPortalSampleSize +
		Packet[ActionCountOffset] * MapActionResultSize + Packet[ViewCueCountOffset] * MapViewCueSize +
		Packet[StalkerCountOffset] * Wire::StalkerCombatantRecordSize + Packet[MutantCountOffset] * Wire::MutantCombatantRecordSize);
}

std::optional<MapGameplayReply> DecodeMapGameplayReply(const Frame& Packet, const MapGameplayRequest& Request,
	xr_span<const u8> Payload) noexcept
{
	const auto Size = MapGameplayReplySize(Packet, Request);
	if (!Size || Payload.size() != *Size)
	{
		return {};
	}
	MapGameplayReply Reply{Request.Key};
	if (!Packet[6])
	{
		return Reply;
	}
	const auto Header = xr_span(Packet);
	auto& Capture = Reply.Capture.emplace();
	Capture.Tick = ReadLittleEndian<u32>(Header.subspan<36, 4>());
	Capture.StagedInputs = ReadLittleEndian<u16>(Header.subspan<40, 2>());
	Capture.Count = Packet[7];
	for (std::size_t Index = 0; Index < Capture.Count; ++Index)
	{
		const auto Record = Payload.first<MapActorSampleSize>();
		const auto Actor = ReadActor(Record.first<MapActorSize>());
		const auto State = Detail::ReadActorSnapshot(Capture.Tick, Record[MapActorSize], Record.last<ActorSnapshotSize>());
		if (!State || !ValidSample(Actor, xr_span(Capture.Roster).first(Index)))
		{
			return {};
		}
		Capture.Roster[Index] = {Actor, *State};
		Payload = Payload.subspan(MapActorSampleSize);
	}
	for (u8 Index = 0; Index < Packet[PortalCountOffset]; ++Index)
	{
		const u8 Actor = Payload[0];
		const auto Portal = PortalName::ParsePadded(Payload.subspan<1, PortalName::Capacity>());
		if (Actor >= Capture.Count || !Capture.Roster[Actor].State.Alive || Capture.Roster[Actor].Portal || !Portal)
		{
			return {};
		}
		Capture.Roster[Actor].Portal = Portal;
		Payload = Payload.subspan(MapPortalSampleSize);
	}
	for (u8 Index = 0; Index < Packet[ActionCountOffset]; ++Index)
	{
		const auto Record = Payload.first<MapActionResultSize>();
		const u8 Actor = Record[0];
		const u32 Epoch = ReadLittleEndian<u32>(Record.subspan<1, 4>());
		const u64 Demand = ReadLittleEndian<u64>(Record.subspan<5, 8>());
		const auto Result = Wire::Detail::DecodeActionOutcome(Record.last<Wire::Detail::ActionOutcomeSize>());
		if (Actor >= Capture.Count || Capture.Roster[Actor].ActionResult || !Epoch || !Result)
		{
			return {};
		}
		auto& Sample = Capture.Roster[Actor];
		Sample.ActionResult.emplace(ActionResultSubmission{Sample.Actor.Body, Epoch, Demand, *Result});
		Payload = Payload.subspan(MapActionResultSize);
	}
	for (u8 Index = 0; Index < Packet[ViewCueCountOffset]; ++Index)
	{
		const auto Record = Payload.first<MapViewCueSize>();
		const u8 Actor = Record[0];
		const auto Effector = EffectorSection::ParsePadded(Record.subspan<1, EffectorSection::Capacity>());
		const auto Scale = std::bit_cast<f32>(ReadLittleEndian<u32>(Record.last<sizeof(u32)>()));
		if (Actor >= Capture.Count || !Effector || !Capture.Roster[Actor].Cues.Record({*Effector, Scale}))
		{
			return {};
		}
		Payload = Payload.subspan(MapViewCueSize);
	}
	Capture.StalkerCount = Packet[StalkerCountOffset];
	Capture.MutantCount = Packet[MutantCountOffset];
	if (!ReadNpcRecords(xr_span(Capture.PublicStalkers).first(Capture.StalkerCount), Wire::SnapshotRecordKind::StalkerCombatant, Payload) ||
		!ReadNpcRecords(xr_span(Capture.PublicMutants).first(Capture.MutantCount), Wire::SnapshotRecordKind::MutantCombatant, Payload))
	{
		return {};
	}
	return Reply;
}
}
