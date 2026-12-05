#include "StdAfx.h"
#include "Level.h"
#include "Actor.h"
#include "../xrEngine/x_ray.h"
#include "../Include/xrRender/RenderDeviceRender.h"
#include "../xrPhysics/IPHWorld.h"

namespace
{
bool IsAssignedMapVersion(u32 LevelId, Multiplayer::ClientMapAssignment Assignment)
{
	string_path Relative;
	xr_strconcat(Relative, pApp->Levels[LevelId].folder, "level.ltx");
	string_path Path;
	if (!FS.exist(Path, "$game_levels$", Relative))
	{
		return false;
	}
	const CInifile Config(Path);
	if (Config.line_exist("map_usage", "ver"))
	{
		const auto InstalledVersion = Config.r_string_wb("map_usage", "ver");
		return InstalledVersion.size() && !xr_strcmp(Assignment.Version, InstalledVersion.c_str());
	}
	// Loose maps without metadata use the default version. Packaged maps may declare it in the archive.
	return !xr_strcmp(Assignment.Version, "1.0") || pApp->GetArchiveHeader(Assignment.Name, Assignment.Version);
}
}

Multiplayer::ClientMapOpenResult CLevel::OpenClientMap(Multiplayer::ClientMapAssignment Assignment, ClientMapOptions Options)
{
	using Multiplayer::ClientMapOpenResult;
	return ClientMap.Open(Assignment, [&](Multiplayer::ClientMapAssignment Map) {
		const int LevelId = pApp->Level_ID(Map.Name, Map.Version, false);
		if (LevelId < 0)
		{
			return ClientMapOpenResult::MapNotFound;
		}
		if (Options.VerifyVersion && !IsAssignedMapVersion(u32(LevelId), Map))
		{
			return ClientMapOpenResult::VersionMismatch;
		}
		map_data.m_name = Map.Name;
		map_data.m_map_version = Map.Version;
		map_data.m_map_loaded = LoadLevelResources(u32(LevelId));
		return map_data.m_map_loaded ? ClientMapOpenResult::Opened : ClientMapOpenResult::LoadFailed;
	}, [&] {
		return Options.ReusePreparedPhysics ? MapPhysicsCommander && physics_world() : StartMapPhysics();
	}, [&] { ReleaseClientMapRuntime(); });
}

bool CLevel::PrepareClientMapRendering()
{
	return ClientMap.PrepareRendering([] {
		if (!g_dedicated_server)
		{
			g_pGamePersistent->SetLoadStageTitle("st_loading_textures");
			g_pGamePersistent->LoadTitle();
			Device.m_pRender->DeferredLoad(false);
			Device.m_pRender->ResourcesDeferredUpload();
		}
	});
}

bool CLevel::AttachClientMapPresentation(bool CaptureInput)
{
	return ClientMap.AttachPresentation([&] { AttachLevelPresentation(CaptureInput); });
}

bool CLevel::CloseClientMap()
{
	return ClientMap.Close([&] { ReleaseClientMapRuntime(); });
}

void CLevel::ReleaseClientMapRuntime()
{
	ClearCoopActorControl();
	for (u32 Index = 0; Index < Objects.o_count(); ++Index)
	{
		auto* Actor = Objects.o_get_by_iterator(Index)->cast_actor();
		if (Actor && Actor->IsCoopReplica())
		{
			(void)RemoveCoopActorReplica(Actor->CoopBody());
		}
	}
	CloseLevelRuntime();
	if (!Server)
	{
		StopMapPhysics();
	}
	map_data.m_map_loaded = false;
}
