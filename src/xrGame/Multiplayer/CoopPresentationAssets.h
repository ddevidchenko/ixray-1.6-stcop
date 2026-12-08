#pragma once

#include "../../xrCore/Platform/Platform.h"

namespace Multiplayer::Coop
{
[[nodiscard]] inline bool CoopPresentationModelExists(const char* Name)
{
	if (!Name || !*Name)
	{
		return false;
	}
	const xr_string Path = Platform::ValidPath(Name);
	xr_string Mesh = Path;
	if (!strext(Mesh.c_str()))
	{
		Mesh += ".ogf";
	}
	string_path Resolved;
	return FS.exist(Path.c_str()) || FS.exist(Resolved, "$level$", Mesh.c_str()) ||
		FS.exist(Resolved, _game_meshes_, Mesh.c_str());
}
}
