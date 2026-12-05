#include "CoopTransferJournal.h"
#include "Platform/CoopTransferJournalFile.h"
#include "WireEndian.h"

#include <algorithm>
#include <fstream>

namespace Multiplayer::Coop
{
namespace
{
using Wire::Detail::ReadLittleEndian;
using Wire::Detail::WriteLittleEndian;

constexpr xr_array<u8, 4> Signature{'C', 'T', 'J', 1};
constexpr std::size_t CommitFlag = Signature.size();
constexpr std::size_t SizeOffset = CommitFlag + 1;
constexpr std::size_t SubjectOffset = SizeOffset + sizeof(u16);
constexpr std::size_t TransferOffset = SubjectOffset + 2 * sizeof(u64) + 2 * sizeof(u32);
constexpr std::size_t LeaseSize = sizeof(u32) + 2 * sizeof(u64);
constexpr std::size_t OwnerOffset = TransferOffset + sizeof(u64);
constexpr std::size_t GenerationOffset = OwnerOffset + LeaseSize;
constexpr std::size_t ArrivalOffset = GenerationOffset + sizeof(u64);
constexpr std::size_t SnapshotOffset = ArrivalOffset + sizeof(u32);
constexpr std::size_t SourceOffset = SnapshotOffset + sizeof(u64);
constexpr std::size_t DestinationOffset = SourceOffset + LeaseSize;
constexpr std::size_t HeaderSize = DestinationOffset + LeaseSize;
constexpr std::size_t ChecksumSize = sizeof(u32);

void WriteLease(xr_span<u8, LeaseSize> Bytes, MapLease Lease)
{
	WriteLittleEndian(Bytes.first<4>(), Lease.Worker.Map);
	WriteLittleEndian(Bytes.subspan<4, 8>(), Lease.Worker.Incarnation);
	WriteLittleEndian(Bytes.last<8>(), Lease.Generation);
}

MapLease ReadLease(xr_span<const u8, LeaseSize> Bytes)
{
	return {{ReadLittleEndian<u32>(Bytes.first<4>()), ReadLittleEndian<u64>(Bytes.subspan<4, 8>())},
		ReadLittleEndian<u64>(Bytes.last<8>())};
}

u32 JournalChecksum(xr_span<const u8> Bytes)
{
	u32 Crc = u32(-1);
	for (u8 Byte : Bytes)
	{
		Crc ^= Byte;
		for (u32 Bit = 0; Bit < 8; ++Bit)
		{
			Crc = (Crc >> 1) ^ (0xedb88320u & (0u - (Crc & 1u)));
		}
	}
	return ~Crc;
}

bool ValidRecord(const TransferRecovery& Recovery, const std::optional<TransferCommit>& Commit, std::size_t Size)
{
	if (!Recovery.IsValid() || !Size || Size > Ipc::MaxSnapshotPayload)
	{
		return false;
	}
	if (!Commit)
	{
		return Recovery.Arrival == 0;
	}
	return Recovery.Arrival && Commit->Subject == Recovery.Subject && Commit->Transfer == Recovery.Transfer &&
		Commit->Snapshot == Recovery.Snapshot && Commit->Arrival == Recovery.Arrival &&
		Commit->Source.Worker.Incarnation && Commit->Source.Generation &&
		Commit->Source.Worker.Map != Commit->Destination.Worker.Map &&
		Commit->Destination.Worker.Incarnation && Commit->Destination.Generation > Commit->Source.Generation &&
		Commit->Destination.Worker.Map == Recovery.Owner.Worker.Map &&
		Commit->Destination.Worker.Incarnation <= Recovery.Owner.Worker.Incarnation &&
		Commit->Destination.Generation <= Recovery.Owner.Generation;
}

std::optional<TransferJournalRecord> DecodeJournal(xr_span<const u8> Bytes, TransferSubject Subject)
{
	if (Bytes.size() <= HeaderSize + ChecksumSize || !std::ranges::equal(Bytes.first(Signature.size()), Signature) ||
		Bytes[CommitFlag] > 1 || ReadLittleEndian<u32>(Bytes.last<ChecksumSize>()) != JournalChecksum(Bytes.first(Bytes.size() - ChecksumSize)))
	{
		return {};
	}
	const auto Snapshot = Bytes.subspan(HeaderSize, Bytes.size() - HeaderSize - ChecksumSize);
	const TransferSubject SavedSubject{
		{ReadLittleEndian<u64>(Bytes.subspan<SubjectOffset, 8>()), ReadLittleEndian<u32>(Bytes.subspan<SubjectOffset + 8, 4>())},
		ReadLittleEndian<u64>(Bytes.subspan<SubjectOffset + 12, 8>()), ReadLittleEndian<u32>(Bytes.subspan<SubjectOffset + 20, 4>())};
	if (SavedSubject != Subject || ReadLittleEndian<u16>(Bytes.subspan<SizeOffset, sizeof(u16)>()) != Snapshot.size())
	{
		return {};
	}

	const TransferRecovery Recovery{SavedSubject, ReadLittleEndian<u64>(Bytes.subspan<TransferOffset, sizeof(u64)>()),
		ReadLease(Bytes.subspan<OwnerOffset, LeaseSize>()), ReadLittleEndian<u64>(Bytes.subspan<GenerationOffset, sizeof(u64)>()),
		ReadLittleEndian<u32>(Bytes.subspan<ArrivalOffset, sizeof(u32)>()), ReadLittleEndian<u64>(Bytes.subspan<SnapshotOffset, sizeof(u64)>())};
	std::optional<TransferCommit> Commit;
	if (Bytes[CommitFlag])
	{
		Commit = TransferCommit{SavedSubject, Recovery.Transfer, ReadLease(Bytes.subspan<SourceOffset, LeaseSize>()),
			ReadLease(Bytes.subspan<DestinationOffset, LeaseSize>()), Recovery.Arrival, Recovery.Snapshot};
	}
	if (!ValidRecord(Recovery, Commit, Snapshot.size()))
	{
		return {};
	}
	return TransferJournalRecord{Recovery, Commit, Ipc::SnapshotPayload(Snapshot.begin(), Snapshot.end())};
}
}

TransferWriteResult WriteTransferJournal(const std::filesystem::path& File, const TransferRecovery& Recovery,
	const std::optional<TransferCommit>& Commit, xr_span<const u8> Snapshot) noexcept
{
	if (!ValidRecord(Recovery, Commit, Snapshot.size()))
	{
		return TransferWriteResult::Unchanged;
	}
	try
	{
		Ipc::SnapshotPayload Bytes(HeaderSize + Snapshot.size() + ChecksumSize);
		const auto Output = xr_span(Bytes);
		std::ranges::copy(Signature, Output.begin());
		Bytes[CommitFlag] = static_cast<u8>(Commit.has_value());
		WriteLittleEndian(Output.subspan<SizeOffset, sizeof(u16)>(), static_cast<u16>(Snapshot.size()));
		WriteLittleEndian(Output.subspan<SubjectOffset, 8>(), Recovery.Subject.World.ServerSession);
		WriteLittleEndian(Output.subspan<SubjectOffset + 8, 4>(), Recovery.Subject.World.WorldEpoch);
		WriteLittleEndian(Output.subspan<SubjectOffset + 12, 8>(), Recovery.Subject.Profile);
		WriteLittleEndian(Output.subspan<SubjectOffset + 20, 4>(), Recovery.Subject.Life);
		WriteLittleEndian(Output.subspan<TransferOffset, sizeof(u64)>(), Recovery.Transfer);
		WriteLease(Output.subspan<OwnerOffset, LeaseSize>(), Recovery.Owner);
		WriteLittleEndian(Output.subspan<GenerationOffset, sizeof(u64)>(), Recovery.LastGeneration);
		WriteLittleEndian(Output.subspan<ArrivalOffset, sizeof(u32)>(), Recovery.Arrival);
		WriteLittleEndian(Output.subspan<SnapshotOffset, sizeof(u64)>(), Recovery.Snapshot);
		if (Commit)
		{
			WriteLease(Output.subspan<SourceOffset, LeaseSize>(), Commit->Source);
			WriteLease(Output.subspan<DestinationOffset, LeaseSize>(), Commit->Destination);
		}
		std::ranges::copy(Snapshot, Output.subspan<HeaderSize>().begin());
		WriteLittleEndian(Output.last<ChecksumSize>(), JournalChecksum(Output.first(Output.size() - ChecksumSize)));
		return Detail::ReplaceTransferJournalFile(File, Bytes);
	}
	catch (...)
	{
		return TransferWriteResult::Unchanged;
	}
}

std::optional<TransferJournalRecord> ReadTransferJournal(const std::filesystem::path& File, TransferSubject Subject) noexcept
{
	try
	{
		std::ifstream Input(File, std::ios::binary | std::ios::ate);
		const auto Size = Input.tellg();
		constexpr auto MaxRecordSize = HeaderSize + Ipc::MaxSnapshotPayload + ChecksumSize;
		if (Size <= 0 || Size > static_cast<std::streamoff>(MaxRecordSize))
		{
			return {};
		}
		Ipc::SnapshotPayload Bytes(static_cast<std::size_t>(Size));
		Input.seekg(0);
		if (!Input.read(reinterpret_cast<char*>(Bytes.data()), static_cast<std::streamsize>(Bytes.size())))
		{
			return {};
		}
		return DecodeJournal(Bytes, Subject);
	}
	catch (...)
	{
		return {};
	}
}
}
