#include "StdAfx.h"
#include "xrDecompress.h"
#include "ArchiveSelection.h"

#include <fstream>
#include <iostream>
#include <stdexcept>
#include <vector>

int UnpackSelected(int ArgumentCount, char* Arguments[])
{
	if (ArgumentCount < 7)
	{
		std::cerr << "Usage: xrCompress -unpack-selected <fsgame.ltx> <new-output-dir> <file-or-directory/> [...] -- <archive> [...]\n";
		return 1;
	}

	std::vector<std::string> Selectors;
	int Index = 4;
	for (; Index < ArgumentCount && std::string_view(Arguments[Index]) != "--"; ++Index)
	{
		auto Path = ArchiveSelection::ParseSelector(Arguments[Index]);
		if (!Path)
		{
			std::cerr << "Invalid archive asset selector: " << Arguments[Index] << '\n';
			return 1;
		}
		Selectors.push_back(std::move(*Path));
	}
	if (Selectors.empty() || Index >= ArgumentCount - 1)
	{
		std::cerr << "Provide at least one selector and an archive list following --.\n";
		return 1;
	}

	try
	{
		namespace fs = std::filesystem;
		const auto Output = fs::absolute(Arguments[3]);
		std::vector<std::string> Archives;
		for (int Archive = Index + 1; Archive < ArgumentCount; ++Archive)
		{
			const auto Path = fs::absolute(Arguments[Archive]);
			if (!fs::is_regular_file(Path) || !fs::file_size(Path))
			{
				throw std::runtime_error("Missing or empty archive: " + Path.string());
			}
			Archives.push_back(Path.string());
		}
		if (!fs::create_directory(Output))
		{
			throw std::runtime_error("Extraction requires a new output directory: " + Output.string());
		}

		xr_scope_exit Cleanup([&]
		{
			std::error_code Ignore;
			fs::remove_all(Output, Ignore);
		});
		Core._initialize("xrCompress", nullptr, false);
		const xr_scope_exit Shutdown([] { Core._destroy(); });
		FS._initialize(0, nullptr, Arguments[2]);
		for (const auto& Archive : Archives)
		{
			if (!FS.MountArchive(Archive.c_str()))
			{
				throw std::runtime_error("Cannot mount archive: " + Archive);
			}
		}

		auto* Files = FS.file_list_open(_game_data_);
		if (!Files)
		{
			throw std::runtime_error("Cannot list the mounted archive files.");
		}
		const xr_scope_exit CloseFiles([&] { FS.file_list_close(Files); });
		std::size_t Saved = 0;
		for (const char* File : *Files)
		{
			const auto RelativePath = ArchiveSelection::SelectPath(File, Selectors);
			if (!RelativePath)
			{
				continue;
			}
			const auto Reader = FS.rg_open(_game_data_, File);
			if (!Reader)
			{
				throw std::runtime_error("Cannot read archive asset: " + *RelativePath);
			}
			const auto Path = Output / *RelativePath;
			fs::create_directories(Path.parent_path());
			std::ofstream Destination(Path, std::ios::binary);
			if (const auto Size = Reader->length(); Size > 0)
			{
				Destination.write(reinterpret_cast<const char*>(Reader->pointer()), static_cast<std::streamsize>(Size));
			}
			Destination.close();
			if (!Destination)
			{
				throw std::runtime_error("Cannot write archive asset: " + *RelativePath);
			}
			++Saved;
		}
		if (!Saved)
		{
			throw std::runtime_error("No archive asset matched the requested selection.");
		}
		Cleanup.release();
		return 0;
	}
	catch (const std::exception& Error)
	{
		std::cerr << Error.what() << '\n';
		return 1;
	}
}

const char xrDecompressor::s_Separators[4] = "\\/";

xrDecompressor::xrDecompressor(const char* outDir)
	: m_OutDir(outDir)
{
	if (!std::filesystem::exists(Platform::ValidPath(outDir)))
	{
		std::filesystem::create_directory(Platform::ValidPath(outDir));
	}
}

int xrDecompressor::ExtractFile(const char* filename)
{
	// FX: Skip shader objects cache
	if (strstr(filename, ".ps\\"))
		return 0;
	
	if (strstr(filename, ".vs\\"))
		return 0;
	
	if (strstr(filename, ".cs\\"))
		return 0;
	
	if (strstr(filename, ".gs\\"))
		return 0;
	
	if (strstr(filename, ".ds\\"))
		return 0;
	
	if (strstr(filename, ".hs\\"))
		return 0;

	const char* outPath;
	string_path dir = {};
	xr_strcpy(dir, filename);

	char* rightmostSlash = strrchr(dir, '\\');
	if (rightmostSlash)
	{
		*rightmostSlash = 0;
		if (!(outPath = CreatePath(dir)))
		{
			Msg("[ERROR] Failed to find or creare path %s", dir);
			return -1;
		}
	}

	IReader* pReader = FS.r_open(_game_data_, filename);
	if (pReader)
	{
		size_t size = pReader->length();
		Msg("[extract] %s (%d byte(s))", filename, (int)size);
		void* buffer = malloc(size);
		pReader->r(buffer, size);
		FS.r_close(pReader);

		char fullPath[MAX_PATH + 1];
		xr_sprintf(fullPath, "%s%c%s", m_OutDir, s_Separators[0], filename);
		FILE* FF = fopen(fullPath, "wb");

		if (!FF)
		{
			free(buffer);
			return -3;
		}

		if (size)
		{
			if (fwrite(buffer, size, 1, FF) != 1)
			{
				free(buffer);
				fclose(FF);
				return -4;
			}
		}

		free(buffer);
		fclose(FF);
	}
	else
	{
		Msg("[ERROR] Failed to extract %s", filename);
		return -2;
	}
	return 0;
}

const char* xrDecompressor::CreatePath(const char* path)
{
	if (m_PathCache.find(path)==m_PathCache.end())
	{
		char relPath[MAX_PATH + 1];
		xr_strcpy(relPath, path);

		char fullPath[MAX_PATH + 1];
		xr_sprintf(fullPath, "%s%c%s", m_OutDir, s_Separators[0], path);

		if (CreateDir(m_OutDir, path) < 0)
			return nullptr;
		else
			m_PathCache[path] = fullPath;
	}

	return m_PathCache[path].c_str();
}

int xrDecompressor::CreateDir(const char* base, const char* path)
{
	string_path newBase = {};
	string_path newPath = {};
	string_path relPath = {};

	xr_strcpy(newBase, base);
	xr_strcpy(relPath, path);

	char* token = strtok(relPath, s_Separators);
	if (!token)
		return 0;
	xr_strcat(newBase, "\\");
	xr_strcat(newBase, token);
	while (token)
	{
		if (token != relPath && strlen(newPath))
		{
			xr_strcat(newPath, "\\");
			xr_strcat(newPath, token);
		}
		else if (token != relPath)
			xr_strcpy(newPath, token);

		token = strtok(nullptr, s_Separators);
	}

	Msg("[mkdir] %s", newBase);
	if (_mkdir(newBase) < 0 && errno == ENOENT)
		return -1;

	if (xr_strlen(newPath))
		return CreateDir(newBase, newPath);

	return 0;
}

void xrDecompressor::Decompress()
{
	FS.load_all_unloaded_archives();
	
	auto LogCallback = [](const char* Msg)
	{
		std::cout << Msg << std::endl;
	};

	xrLogger::AddLogCallback(LogCallback);

	CTimer timer = {};
	Msg("Start Decompress\n");
	timer.Start();

	auto files = FS.file_list_open(_game_data_);
	VERIFY(files);

	Msg("%d file(s) to decompress in %d archive(s)\n", (int)files->size(), (int)FS.m_archives.size());

	xr_parallel_foreach(files->begin(), files->end(), 
	[this](const char* File)
	{
		if (int err = ExtractFile(File))
		{
			Msg("[ERROR] Failed to extract %s: %d", File, err);
		}
	});

	Msg("End Decompress: %d", timer.GetElapsed_ms());

	FS.file_list_close(files);

	for (auto& Arch : FS.m_archives)
		FS.unload_archive(Arch);

	xrLogger::RemoveLogCallback(LogCallback);
}