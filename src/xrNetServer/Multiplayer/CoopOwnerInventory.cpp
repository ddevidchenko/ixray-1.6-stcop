#include "CoopOwnerInventory.h"
#include "SerialSequence.h"
#include "WireEndian.h"
#include "WirePayload.h"

#include <bit>
#include <bitset>
#include <cmath>

namespace Multiplayer::Coop
{
namespace
{
using Wire::Detail::ReadLittleEndian;
using Wire::Detail::WriteLittleEndian;

bool ValidItems(xr_span<const OwnerInventoryItem> Items, EntityRef Body) noexcept
{
	if (!Body.IsAssigned() || Items.size() > MaxOwnerInventoryItems)
	{
		return false;
	}
	std::bitset<MaxEquipmentSlot + 1> Slots;
	std::optional<u16> Previous;
	for (const auto& Item : Items)
	{
		if (Item.ObjectId == Body.ObjectId || Item.ObjectId == InvalidObjectId || (Previous && Item.ObjectId <= *Previous) ||
			!Item.Birth || Item.Section.View().empty() || !std::isfinite(Item.Condition) || Item.Condition < 0.f || Item.Condition > 1.f)
		{
			return false;
		}
		switch (Item.Place)
		{
		case InventoryPlace::Slot:
			if (!Item.Slot || Item.Slot > MaxEquipmentSlot || Slots.test(Item.Slot))
			{
				return false;
			}
			Slots.set(Item.Slot);
			break;
		case InventoryPlace::Ruck:
		case InventoryPlace::Belt:
			if (Item.Slot)
			{
				return false;
			}
			break;
		default:
			return false;
		}
		Previous = Item.ObjectId;
	}
	return true;
}

std::optional<u16> PageCount(const Wire::OwnerInventoryPage& Page) noexcept
{
	if (!Page.Revision || Page.Total > MaxOwnerInventoryItems ||
		(Page.Total ? Page.Offset >= Page.Total : Page.Offset != 0) || Page.Offset % Wire::OwnerInventoryPageCapacity)
	{
		return {};
	}
	return std::min<u16>(static_cast<u16>(Page.Total - Page.Offset), Wire::OwnerInventoryPageCapacity);
}
}

bool EncodeOwnerInventoryItems(xr_span<const OwnerInventoryItem> Items, EntityRef Body, xr_span<u8> Output) noexcept
{
	if (!ValidItems(Items, Body) || Output.size() != Items.size() * OwnerInventoryItemBytes)
	{
		return false;
	}
	for (const auto& Item : Items)
	{
		auto Bytes = Output.first<OwnerInventoryItemBytes>();
		WriteLittleEndian(Bytes.subspan<0, 2>(), Item.ObjectId);
		WriteLittleEndian(Bytes.subspan<2, 8>(), Item.Birth);
		WriteLittleEndian(Bytes.subspan<10, 4>(), std::bit_cast<u32>(Item.Condition));
		Bytes[14] = static_cast<u8>(Item.Place);
		Bytes[15] = Item.Slot;
		Bytes[16] = Item.Upgraded;
		const auto Name = Bytes.last<EquipmentSection::Capacity>();
		std::ranges::fill(Name, u8{0});
		std::ranges::copy(Item.Section.View(), Name.begin());
		Output = Output.subspan(OwnerInventoryItemBytes);
	}
	return true;
}

bool DecodeOwnerInventoryItems(xr_span<const u8> Input, EntityRef Body, xr_span<OwnerInventoryItem> Items) noexcept
{
	if (Items.size() > MaxOwnerInventoryItems || Input.size() != Items.size() * OwnerInventoryItemBytes)
	{
		return false;
	}
	for (auto& Item : Items)
	{
		const auto Bytes = Input.first<OwnerInventoryItemBytes>();
		const auto Section = EquipmentSection::ParsePadded(Bytes.last<EquipmentSection::Capacity>());
		if (!Section || Bytes[16] > 1)
		{
			return false;
		}
		Item = {ReadLittleEndian<u16>(Bytes.subspan<0, 2>()), ReadLittleEndian<u64>(Bytes.subspan<2, 8>()), *Section,
			std::bit_cast<f32>(ReadLittleEndian<u32>(Bytes.subspan<10, 4>())), static_cast<InventoryPlace>(Bytes[14]), Bytes[15],
			Bytes[16] != 0};
		Input = Input.subspan(OwnerInventoryItemBytes);
	}
	return ValidItems(Items, Body);
}

void OwnerInventoryReceiver::Receive(const Wire::OwnerInventoryPage& Page) noexcept
{
	const auto Count = PageCount(Page);
	if (!Count || (Published && !IsSequenceNewer(Page.Revision, Published->Revision)))
	{
		return;
	}
	if (!Pending || Pending->Revision != Page.Revision)
	{
		if (Page.Offset || (Pending && !IsSequenceNewer(Page.Revision, Pending->Revision)))
		{
			return;
		}
		try
		{
			Pending.emplace(OwnerInventoryRevision{Page.Revision, {}});
			Pending->Items.reserve(Page.Total);
		}
		catch (...)
		{
			Pending.reset();
			return;
		}
		PendingTotal = Page.Total;
	}
	if (Page.Total != PendingTotal || Page.Offset != Pending->Items.size())
	{
		return;
	}
	const auto Records = xr_span(Page.Records).first(*Count);
	Pending->Items.insert(Pending->Items.end(), Records.begin(), Records.end());
	if (Pending->Items.size() == PendingTotal)
	{
		if (ValidItems(Pending->Items, Page.Body))
		{
			Published = std::move(Pending);
		}
		Pending.reset();
	}
}

void OwnerInventoryReceiver::Reset() noexcept
{
	Pending.reset();
	Published.reset();
}
}

namespace Multiplayer::Wire
{
std::expected<std::size_t, BoundMessageError> EncodeOwnerInventoryPage(const OwnerInventoryPage& Page, xr_span<u8> Output) noexcept
{
	const auto Count = Coop::PageCount(Page);
	xr_array<u8, MaxPayloadSize> Payload;
	PayloadWriter Writer(Payload);
	const auto Bytes = xr_span(Payload).subspan(OwnerInventoryPageHeaderBytes, Count.value_or(0) * Coop::OwnerInventoryItemBytes);
	if (!Count || !Coop::EncodeOwnerInventoryItems(xr_span(Page.Records).first(*Count), Page.Body, Bytes) ||
		!Writer.WriteInteger(Page.Body.ObjectId) || !Writer.WriteInteger(Page.Body.Generation) ||
		!Writer.WriteInteger(Page.Body.LifeId) || !Writer.WriteInteger(Page.Revision) ||
		!Writer.WriteInteger(Page.Total) || !Writer.WriteInteger(Page.Offset))
	{
		return std::unexpected(BoundMessageError::InvalidPayload);
	}
	return Detail::EncodeBoundMessage(MessageType::CoopOwnerInventory, Page.Identity, Page.MessageSequence,
		xr_span(Payload).first(OwnerInventoryPageHeaderBytes + Bytes.size()), Output);
}

std::expected<OwnerInventoryPage, BoundMessageError> DecodeOwnerInventoryPage(xr_span<const u8> Bytes) noexcept
{
	const auto Frame = Detail::DecodeBoundMessage(Bytes, MessageType::CoopOwnerInventory, OwnerInventoryPageHeaderBytes,
		OwnerInventoryPageHeaderBytes + OwnerInventoryPageCapacity * Coop::OwnerInventoryItemBytes);
	if (!Frame)
	{
		return std::unexpected(Frame.error());
	}
	PayloadReader Reader(Frame->Payload);
	const EntityRef Body{*Reader.ReadInteger<u16>(), *Reader.ReadInteger<u32>(), *Reader.ReadInteger<u32>()};
	OwnerInventoryPage Page{Frame->Identity, Frame->MessageSequence, Body, *Reader.ReadInteger<u32>(),
		*Reader.ReadInteger<u16>(), *Reader.ReadInteger<u16>()};
	const auto Count = Coop::PageCount(Page);
	if (!Count || !Coop::DecodeOwnerInventoryItems(Frame->Payload.subspan(OwnerInventoryPageHeaderBytes), Body,
		xr_span(Page.Records).first(*Count)))
	{
		return std::unexpected(BoundMessageError::InvalidPayload);
	}
	return Page;
}
}
