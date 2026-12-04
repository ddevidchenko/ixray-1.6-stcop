#include "../../../utils/xrCompress/ArchiveSelection.h"

#include <array>
#include <cstdio>

namespace ArchiveSelectionTests
{
bool Run()
{
	using namespace ArchiveSelection;
	const auto Map = ParseSelector("levels/mp_atp/");
	const auto Material = ParseSelector("gamemtl.xr");
	if (!Map || !Material)
	{
		std::puts("The stock map and material selectors are valid.");
		return false;
	}
	const std::array Keep{*Map, *Material};
	const auto Expect = [](bool Passed, const char* Message)
	{
		if (!Passed)
		{
			std::puts(Message);
		}
		return Passed;
	};
	bool Ok = Expect(SelectPath("LEVELS\\MP_ATP\\level.geom", Keep) == "levels/mp_atp/level.geom" &&
		SelectPath("levels/mp_atp/level_1.cform", Keep) == "levels/mp_atp/level_1.cform" &&
		SelectPath("GAMEMTL.XR", Keep) == "gamemtl.xr", "Select the map subtree and exact material file with native archive separators.");
	for (const auto* Entry : {"levels/mp_atp", "levels/mp_atp2/level.geom", "levels/mp_atp/../mp_other/level",
		 "levels/mp_atp/../../gamemtl.xr", "levels/mp_atp/a:stream", "levels/mp_atp/. /level", "levels/mp_atp//level",
		 "/levels/mp_atp/level", "\\\\host\\share", "levels/mp_atp/gamemtl.xr.", "levels/mp_atp/NUL.bin",
		 "textures/irrelevant.dds", "gamemtl.xr.bak"})
	{
		Ok &= Expect(!SelectPath(Entry, Keep), "Neighboring entries and paths that could escape the output are excluded.");
	}
	Ok &= Expect(!ParseSelector("") && !ParseSelector("../") && !ParseSelector("c:\\game\\") &&
		!ParseSelector("gamemtl.*") && !ParseSelector("/"), "Reject empty, absolute, traversing and wildcard selectors.");
	const std::array MaterialOnly{*Material};
	Ok &= Expect(!SelectPath("levels/mp_atp/gamemtl.xr", MaterialOnly) && !SelectPath("textures/gamemtl.xr", MaterialOnly),
		"An exact selector cannot use a same-name library from a different directory.");
	return Ok;
}
} // namespace ArchiveSelectionTests

