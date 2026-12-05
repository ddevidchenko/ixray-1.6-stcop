#include "StdAfx.h"
#include "Level.h"
#include "Multiplayer/WorkerEmissionShelter.h"
#include "ai_space.h"
#include "space_restrictor.h"
#include "../xrScripts/script_engine.h"

bool CLevel::LoadWorkerEmissionShelters()
{
	WorkerEmissionShelterNames.reset();
	luabind::functor<luabind::object> ReadCatalog;
	if (!ai().script_engine().functor("level_weathers.get_worker_emission_shelter_config", ReadCatalog))
	{
		return true;
	}

	const luabind::object Catalog = ReadCatalog();
	if (Catalog.type() == LUA_TNIL)
	{
		return true;
	}
	if (Catalog.type() != LUA_TSTRING)
	{
		return false;
	}
	const auto File = luabind::object_cast_nothrow<const char*>(Catalog).value_or(nullptr);
	string_path Path;
	if (!File || !*File || !FS.exist(Path, _game_config_, File))
	{
		return false;
	}

	const CInifile Config(Path);
	if (!Config.section_exist("list"))
	{
		return false;
	}

	auto& Names = WorkerEmissionShelterNames.emplace();
	for (const auto& Entry : Config.r_section("list").Data)
	{
		const char* Name = Entry.first.c_str();
		std::optional<xr_string_view> Rule;
		if (Config.line_exist(Name, "condlist"))
		{
			const char* Value = Config.r_string(Name, "condlist");
			Rule = Value ? xr_string_view(Value) : xr_string_view{};
		}
		if (Multiplayer::WorkerEmissionShelter::Allows(Rule))
		{
			Names.insert(Entry.first);
		}
	}
	return true;
}

bool CLevel::IsInWorkerEmissionShelter(const Fvector& Position)
{
	return MapWorkerStartup && WorkerEmissionShelterNames && Multiplayer::WorkerEmissionShelter::Contains(
		Objects, *WorkerEmissionShelterNames, Position, [](CObject& Object, const Fvector& Point) {
			auto* Restrictor = Object.cast_restrictor();
			if (!Restrictor)
			{
				return false;
			}
			Fsphere Probe;
			Probe.P = Point;
			Probe.R = EPS_L;
			return Restrictor->inside(Probe);
		});
}
