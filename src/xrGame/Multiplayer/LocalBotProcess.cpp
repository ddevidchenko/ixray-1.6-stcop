#include "StdAfx.h"
#include "LocalBotProcess.h"

#include <SDL3/SDL_process.h>
#include <SDL3/SDL_timer.h>
#include <filesystem>

namespace Multiplayer::LocalBotMatch
{
Process::~Process()
{
	if (Child)
	{
		if (!SDL_WaitProcess(Child, false, nullptr))
		{
			SDL_KillProcess(Child, true);
		}
		SDL_DestroyProcess(Child);
	}
}

const char* Process::Start(xr_string_view Map, xr_string_view Version, xr_string_view PlayerName, u32 Count, Difficulty Level)
{
	if (!ValidBotCount(Count))
	{
		return "st_local_bots_invalid_count";
	}
	if (!Profile(Level))
	{
		return "st_local_bots_invalid_difficulty";
	}
	const auto Command = ServerCommand(Map, Version, Count, Level);
	if (!Command)
	{
		return "st_local_bots_map_missing";
	}
	const auto ExePath = Platform::GetBinaryFolderPath() / "xrServerCLI.exe";
	std::error_code FsError;
	if (!std::filesystem::is_regular_file(ExePath, FsError))
	{
		return "st_local_bots_no_exe";
	}
	string_path DataRoot{};
	FS.update_path(DataRoot, "$app_data_root$", "");
	const auto SessionId = std::to_string(SDL_GetPerformanceCounter());
	std::filesystem::path Overlay;
	for (u32 Attempt = 0; Attempt < 16; ++Attempt)
	{
		Overlay = std::filesystem::path(DataRoot) / ("local-bot-" + SessionId + "-" + std::to_string(Attempt));
		if (std::filesystem::create_directory(Overlay, FsError))
		{
			break;
		}
		Overlay.clear();
		if (FsError)
		{
			return "st_local_bots_overlay";
		}
	}
	if (Overlay.empty())
	{
		return "st_local_bots_overlay";
	}
	const xr_scope_exit RemoveUnused([&]
									 {
		if (!Child)
		{
			std::error_code Ignore;
			std::filesystem::remove(Overlay, Ignore);
		} });
	const auto Relative = std::filesystem::relative(Overlay, FsError);
	const auto OverlayText = (FsError || Relative.empty() ? Overlay : Relative).u8string();
	const std::string OverlayArgument(OverlayText.begin(), OverlayText.end());
	const auto ExeText = ExePath.u8string();
	const std::string Exe(ExeText.begin(), ExeText.end());
	const auto Separator = Command->find(" client(");
	const auto Server = Command->substr(0, Separator);
	const auto InternalClient = Command->substr(Separator + 1);
	// The engine's legacy command buffer includes the executable and flags.
	if (Exe.size() + OverlayArgument.size() + Command->size() + 60 >= sizeof(Core.Params))
	{
		return "st_local_bots_launch";
	}
	const char* Args[]{
		Exe.c_str(), "-overlaypath", OverlayArgument.c_str(), "-nosound", "-local_bot_child", "-start", Server.c_str(), InternalClient.c_str(), nullptr
	};
#if defined(IXR_WINDOWS)
	constexpr bool Background = true;
#else
	// SDL 3.2's POSIX detached mode cannot reliably track the child PID on macOS.
	constexpr bool Background = false;
#endif
	const auto Properties = SDL_CreateProperties();
	const xr_scope_exit ReleaseProperties([&]
										  { SDL_DestroyProperties(Properties); });
	if (Properties &&
		SDL_SetPointerProperty(Properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, Args) &&
		SDL_SetBooleanProperty(Properties, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, Background) &&
		SDL_SetNumberProperty(Properties, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_APP) &&
		SDL_SetNumberProperty(Properties, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP) &&
		SDL_SetBooleanProperty(Properties, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true))
	{
		Child = SDL_CreateProcessWithProperties(Properties);
	}
	if (Child && SDL_GetNumberProperty(SDL_GetProcessProperties(Child), SDL_PROP_PROCESS_PID_NUMBER, 0) <= 0)
	{
		SDL_DestroyProcess(Child);
		Child = nullptr;
	}
	if (!Child || !SDL_GetProcessInput(Child) || !SDL_GetProcessOutput(Child))
	{
		Msg("! Local bot match launch failed: %s", SDL_GetError());
		return "st_local_bots_launch";
	}
	Msg("Local bot match server logs: %s", OverlayArgument.c_str());
	Player = PlayerName;
	Match.Begin(SDL_GetTicks(), Count, Level);
	return nullptr;
}

void Process::DrainOutput()
{
	auto* Stream = SDL_GetProcessOutput(Child);
	if (!Stream)
	{
		return;
	}
	char Buffer[4096];
	for (u32 Chunk = 0; Chunk < 16; ++Chunk)
	{
		const auto Size = SDL_ReadIO(Stream, Buffer, sizeof(Buffer));
		if (!Size)
		{
			break;
		}
		Log.Add({Buffer, Size});
	}
}

void Process::Stop()
{
	if (StoppingSince)
	{
		return;
	}
	StoppingSince = SDL_GetTicks();
	// EOF asks the owned dedicated child to quit and releases its stdin reader.
	if (auto* Input = SDL_GetProcessInput(Child))
	{
		SDL_CloseIO(Input);
	}
}

bool Process::ReapStopped()
{
	if (!StoppingSince)
	{
		return false;
	}
	DrainOutput();
	return SDL_WaitProcess(Child, false, nullptr) || SDL_GetTicks() - *StoppingSince >= 3000;
}

Decision Process::Poll(bool OwnsLevel)
{
	if (StoppingSince)
	{
		return {};
	}
	DrainOutput();
	const bool Running = !SDL_WaitProcess(Child, false, nullptr);
	return Match.Poll(SDL_GetTicks(), Running, Log, OwnsLevel);
}
} // namespace Multiplayer::LocalBotMatch

