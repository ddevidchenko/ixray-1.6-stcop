#include "CoopTransferJournalFile.h"

#include <cstdio>
#include <string>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#else
#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace Multiplayer::Coop::Detail
{
namespace
{
#ifdef _WIN32
class JournalTempFile
{
public:
	explicit JournalTempFile(std::filesystem::path Path) : Path(std::move(Path)),
		Handle(CreateFileW(this->Path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr)),
		Created(Handle != INVALID_HANDLE_VALUE)
	{
	}

	~JournalTempFile()
	{
		if (Handle != INVALID_HANDLE_VALUE)
		{
			CloseHandle(Handle);
		}
		if (Created)
		{
			DeleteFileW(Path.c_str());
		}
	}
	JournalTempFile(const JournalTempFile&) = delete;
	JournalTempFile& operator=(const JournalTempFile&) = delete;

	bool Flush(xr_span<const u8> Bytes) noexcept
	{
		DWORD Written = 0;
		return Created && WriteFile(Handle, Bytes.data(), static_cast<DWORD>(Bytes.size()), &Written, nullptr) &&
			Written == Bytes.size() && FlushFileBuffers(Handle) &&
			CloseHandle(std::exchange(Handle, INVALID_HANDLE_VALUE));
	}

	TransferWriteResult Replace(const std::filesystem::path& File) noexcept
	{
		if (!MoveFileExW(Path.c_str(), File.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
		{
			return TransferWriteResult::Indeterminate;
		}
		Created = false;
		return TransferWriteResult::Stored;
	}

private:
	std::filesystem::path Path;
	HANDLE Handle;
	bool Created;
};
#else
class JournalFileDescriptor
{
public:
	explicit JournalFileDescriptor(int Value) noexcept : Value(Value) {}
	~JournalFileDescriptor()
	{
		if (Value != -1)
		{
			close(Value);
		}
	}
	JournalFileDescriptor(const JournalFileDescriptor&) = delete;
	JournalFileDescriptor& operator=(const JournalFileDescriptor&) = delete;

	int Get() const noexcept { return Value; }
	bool Close() noexcept { return close(std::exchange(Value, -1)) == 0; }

private:
	int Value;
};

struct JournalTempPath
{
	const std::string& Path;
	bool Published = false;
	~JournalTempPath()
	{
		if (!Published)
		{
			unlink(Path.c_str());
		}
	}
};

bool SyncJournalFile(int Descriptor) noexcept
{
	int Result;
	do
	{
		Result = fsync(Descriptor);
	} while (Result != 0 && errno == EINTR);
	return Result == 0;
}

bool WriteJournalFile(int Descriptor, xr_span<const u8> Bytes) noexcept
{
	while (!Bytes.empty())
	{
		const auto Written = write(Descriptor, Bytes.data(), Bytes.size());
		if (Written < 0 && errno == EINTR)
		{
			continue;
		}
		if (Written <= 0)
		{
			return false;
		}
		Bytes = Bytes.subspan(static_cast<std::size_t>(Written));
	}
	return true;
}
#endif
}

TransferWriteResult ReplaceTransferJournalFile(const std::filesystem::path& File, xr_span<const u8> Bytes)
{
#ifdef _WIN32
	auto Temp = File;
	Temp += L".pending-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64());
	JournalTempFile Candidate(std::move(Temp));
	return Candidate.Flush(Bytes) ? Candidate.Replace(File) : TransferWriteResult::Unchanged;
#else
	const auto Parent = File.has_parent_path() ? File.parent_path() : std::filesystem::path(".");
	JournalFileDescriptor Directory(open(Parent.c_str(), O_RDONLY | O_DIRECTORY));
	if (Directory.Get() == -1)
	{
		return TransferWriteResult::Unchanged;
	}
	auto Temp = File.string() + ".pending.XXXXXX";
	JournalFileDescriptor Candidate(mkstemp(Temp.data()));
	if (Candidate.Get() == -1)
	{
		return TransferWriteResult::Unchanged;
	}
	JournalTempPath Cleanup{Temp};
	if (!WriteJournalFile(Candidate.Get(), Bytes) || !SyncJournalFile(Candidate.Get()) || !Candidate.Close())
	{
		return TransferWriteResult::Unchanged;
	}
	if (rename(Temp.c_str(), File.c_str()) != 0)
	{
		return TransferWriteResult::Indeterminate;
	}
	Cleanup.Published = true;
	return SyncJournalFile(Directory.Get()) ? TransferWriteResult::Stored : TransferWriteResult::Indeterminate;
#endif
}
}
