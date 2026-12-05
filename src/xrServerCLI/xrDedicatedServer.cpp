#include "stdafx.h"
#include "resource.h"
#include "../xrEngine/XR_IOConsole.h"
#include "../xrNetServer/CoopWorkerTransport.h"
#include "DedicatedConsoleInput.h"
#include "WorkerCommandLine.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstring>
#include <cstdio>
#include <string>
#include <vector>
#ifndef IXR_WINDOWS
#include <sstream>
#endif

ENGINE_API void EngineLoadStage1(char* lpCmdLine);
ENGINE_API void EngineLoadStage2();
ENGINE_API void EngineLoadStage3();
ENGINE_API void EngineLoadStage4();
ENGINE_API void EngineLoadStage5();
ENGINE_API void EngineLoopAndDestroy();

namespace
{
template <class Integer>
bool ReadWorkerNumber(const char* Text, Integer& Value)
{
	const auto End = Text + std::strlen(Text);
	const auto Parsed = std::from_chars(Text, End, Value);
	return Parsed.ec == std::errc{} && Parsed.ptr == End;
}

std::vector<char> BuildCommandLineBuffer(int argc, char** argv, bool OwnedMapWorker)
{
	if (OwnedMapWorker)
	{
		const auto Tail = DedicatedWorkerCommandLine::FromArguments({argv + 1, static_cast<std::size_t>(argc - 1)});
		std::vector<char> Buffer(Tail.begin(), Tail.end());
		Buffer.push_back('\0');
		return Buffer;
	}
#if defined(IXR_WINDOWS)
	LPSTR rawCommandLine = GetCommandLineA();
	char* commandStart = rawCommandLine;
	if (commandStart && *commandStart)
	{
		if (*commandStart == '"')
		{
			++commandStart;
			while (*commandStart && *commandStart != '"')
			{
				++commandStart;
			}
			if (*commandStart == '"')
			{
				++commandStart;
			}
		}
		else
		{
			while (*commandStart && !std::isspace(static_cast<unsigned char>(*commandStart)))
			{
				++commandStart;
			}
		}

		while (*commandStart && std::isspace(static_cast<unsigned char>(*commandStart)))
		{
			++commandStart;
		}
	}

	std::string commandTail = commandStart ? commandStart : "";
#else
	std::ostringstream oss;
	for (int index = 1; index < argc; ++index)
	{
		if (index > 1)
		{
			oss << ' ';
		}
		oss << argv[index];
	}
	std::string commandTail = oss.str();
#endif

	std::vector<char> buffer(commandTail.begin(), commandTail.end());
	buffer.push_back('\0');
	return buffer;
}

const char* SkipConsoleMark(const char* line)
{
	if (!line || !*line)
		return line;

	static constexpr char markers[] = "~!@#$%^&*-+/";

	if (std::strchr(markers, *line))
	{
		if (line[1] != '\0')
			return line + 2;
		return line + 1;
	}

	return line;
}

void StdoutLogCallback(LPCSTR line)
{
	const char* text = SkipConsoleMark(line);
	if (text == nullptr || *text == '\0')
		return;

	const u32 length = xr_strlen(text);
	const xr_string utf8Text = Platform::ANSI_TO_UTF8(xr_string(text));
	DedicatedConsoleInput::HandleLogLine(utf8Text, length);
}

void CreateGameWindow()
{
	if (g_AppInfo.Window == NULL)
	{
		SDL_WindowFlags window_flags = SDL_WINDOW_HIDDEN;
		u32 screen_width = GetSystemMetrics(SM_CXSCREEN);
		u32 screen_height = GetSystemMetrics(SM_CYSCREEN);
		g_AppInfo.Window = SDL_CreateWindow("IX-Ray Dedicated Server", screen_width, screen_height, window_flags);
	}
}
} // namespace

int main(int argc, char** argv)
{
	using namespace Multiplayer::Coop::Ipc;
	const auto End = argv + argc;
	const auto WorkerOption = std::find_if(argv + 1, End, [](const char* Argument) {
		return std::strcmp(Argument, "-coop_worker_ipc") == 0;
	});
	const bool OwnedMapWorker = WorkerOption != End;
	if (OwnedMapWorker)
	{
		Multiplayer::Coop::MapWorker Identity;
		if (End - WorkerOption < 3 || !ReadWorkerNumber(WorkerOption[1], Identity.Map) ||
			!ReadWorkerNumber(WorkerOption[2], Identity.Incarnation) || !OpenNativeWorkerTransport(Identity))
		{
			std::fputs("COOP-003 could not reserve the native map worker pipes\n", stderr);
			return 1;
		}
	}

	if (!SDL_Init(SDL_INIT_AUDIO | SDL_INIT_EVENTS))
	{
		return -1;
	}

	Debug._initialize(true);

#if defined(IXR_WINDOWS)
	SetConsoleOutputCP(CP_UTF8);
	SetConsoleCP(CP_UTF8);
#endif
	std::ios::sync_with_stdio(false);
	std::cin.tie(nullptr);

	g_dedicated_server = true;

	CreateGameWindow();

	std::vector<char> commandLineBuffer = BuildCommandLineBuffer(argc, argv, OwnedMapWorker);
	EngineLoadStage1(commandLineBuffer.data());

	EngineLoadStage2();

	Console = new CConsole();
	xrLogger::AddLogCallback(StdoutLogCallback);
	EngineLoadStage3();

	Engine.External.CreateRendererList();
	Console->Execute("renderer renderer_ds0");
	Engine.External.Initialize();

	const bool OwnedLocalMatch = std::any_of(argv + 1, argv + argc, [](const char* Argument)
	{
		return std::strcmp(Argument, "-local_bot_child") == 0;
	});
	if (!OwnedMapWorker)
	{
		DedicatedConsoleInput::Start(OwnedLocalMatch);
	}

	EngineLoadStage4();
	Console->Execute("rs_fullscreen 0");
	Console->Execute("vid_mode 800x600");
	Console->Execute("vid_restart");

	EngineLoadStage5();
	EngineLoopAndDestroy();

	if (!OwnedMapWorker)
	{
		DedicatedConsoleInput::Stop();
	}

	xrLogger::RemoveLogCallback(StdoutLogCallback);
	Core._destroy();
	SDL_Quit();

	return 0;
}

