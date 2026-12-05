#include "StdAfx.h"
#include "WorkerAnomalyAssets.h"
#include "AuthoredAnomalyDefinition.h"
#include "../patrol_path.h"
#include "../patrol_path_storage.h"

#include <algorithm>

namespace Multiplayer
{
std::expected<WorkerAnomalyDefinition, AuthoredAnomaly::Failure> ReadWorkerAnomalyDefinition(
	const CInifile& SpawnIni, const CInifile& ItemSettings, const CPatrolPathStorage& Patrols, xr_span<const shared_str> Fields)
{
	const auto Open = [](xr_string_view File) -> xr_unique_ptr<CInifile> {
		const xr_string Relative(File);
		string_path FullPath;
		return FS.exist(FullPath, _game_config_, Relative.c_str()) ? xr_make_unique<CInifile>(FullPath) : nullptr;
	};
	const auto Exists = [&](AuthoredAnomaly::Reference Type, xr_string_view Name) {
		switch (Type)
		{
		case AuthoredAnomaly::Reference::Field:
			return std::ranges::any_of(Fields, [&](const shared_str& Field) { return Field.c_str() && Name == Field.c_str(); });
		case AuthoredAnomaly::Reference::Artefact:
		{
			const xr_string Section(Name);
			const char* Class = ItemSettings.line_exist(Section.c_str(), "class") ? ItemSettings.r_string(Section.c_str(), "class") : nullptr;
			return Class && xr_string_view(Class) == "ARTEFACT";
		}
		case AuthoredAnomaly::Reference::Patrol:
		{
			const xr_string PathName(Name);
			const auto* Path = Patrols.path(PathName.c_str(), true);
			return Path && !Path->vertices().empty();
		}
		}
		return false;
	};
	return AuthoredAnomaly::Read<WorkerAnomalyDefinition>(SpawnIni, Open, Exists);
}
}
