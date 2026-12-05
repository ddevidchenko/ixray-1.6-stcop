#include "../../../xrGame/Multiplayer/AuthoredAnomalyDefinition.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace
{
using namespace Multiplayer::AuthoredAnomaly;

template <class T>
using List = std::vector<T>;
using ZoneDefinition = Definition<std::string, List>;

struct Ini
{
	struct Section
	{
		std::map<std::string, std::string, std::less<>> Data;
	};
	std::map<std::string, Section, std::less<>> Sections;

	bool section_exist(const char* Name) const { return Sections.contains(Name); }
	const Section& r_section(const char* Name) const { return Sections.at(Name); }
	bool line_exist(const char* SectionName, const char* Key) const
	{
		return section_exist(SectionName) && r_section(SectionName).Data.contains(Key);
	}
	const char* r_string(const char* SectionName, const char* Key) const
	{
		const auto& Value = r_section(SectionName).Data.at(Key);
		return Value.empty() ? nullptr : Value.c_str();
	}
};

// The engine uses CInifile. The fixture only decodes the syntax used in the two
// checked-in files and gives the adapter already resolved section contents.
xr_string_view Trim(xr_string_view Text)
{
	const auto Start = Text.find_first_not_of(" \t\r");
	return Start == xr_string_view::npos ? xr_string_view{} : Text.substr(Start, Text.find_last_not_of(" \t\r") - Start + 1);
}

std::optional<Ini> ReadFixture(const std::filesystem::path& Path)
{
	std::ifstream File(Path);
	if (!File)
	{
		return std::nullopt;
	}
	Ini Config;
	Ini::Section* Current = nullptr;
	std::string Buffer;
	while (std::getline(File, Buffer))
	{
		const auto Line = Trim(xr_string_view(Buffer).substr(0, Buffer.find(';')));
		if (Line.empty())
		{
			continue;
		}
		if (Line.starts_with('['))
		{
			const auto End = Line.find(']');
			if (End == xr_string_view::npos)
			{
				return std::nullopt;
			}
			Current = &Config.Sections[std::string(Line.substr(1, End - 1))];
			const auto Suffix = Trim(Line.substr(End + 1));
			if (Suffix.starts_with(':'))
			{
				const auto Parent = Config.Sections.find(Trim(Suffix.substr(1)));
				if (Parent == Config.Sections.end())
				{
					return std::nullopt;
				}
				Current->Data = Parent->second.Data;
			}
		}
		else if (Current)
		{
			const auto Equals = Line.find('=');
			Current->Data[std::string(Trim(Line.substr(0, Equals)))] =
				Equals == xr_string_view::npos ? std::string{} : std::string(Trim(Line.substr(Equals + 1)));
		}
		else
		{
			return std::nullopt;
		}
	}
	return Config;
}

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

bool CheckPacks(const std::filesystem::path& Root)
{
	constexpr xr_string_view Cop = "scripts/jupiter/anomaly/jup_b10_anomal_zone.ltx";
	constexpr xr_string_view Coc = "scripts/marsh/anomaly/mar_smart_terrain_2c_01_anomal_zone.ltx";
	const auto ReadZone = [&](xr_string_view Pack, xr_string_view File) {
		Ini Spawn;
		Spawn.Sections["anomal_zone"].Data["cfg"] = Pack == "gamedata" ? std::string(File) : '"' + std::string(File) + '"';
		const auto Open = [&](xr_string_view Name) {
			return Name == File ? ReadFixture(Root / Pack / "configs" / Name) : std::nullopt;
		};
		const auto Resolve = [&](Reference Type, xr_string_view Name) {
			switch (Type)
			{
			case Reference::Field: return Pack == "gamedata" ? Name.starts_with("jup_b10_zone_mine_") :
				Name == "mar_2c_01_anomaly_spot" || Name.starts_with("mar_zone_mine_");
			case Reference::Artefact: return Name.starts_with("af_");
			case Reference::Patrol: return Pack == "gamedata" ? Name.starts_with("jup_b10_af_way_") : Name == "mar_2c_01_af_way";
			}
			return false;
		};
		return Read<ZoneDefinition>(Spawn, Open, Resolve);
	};
	const auto Pripyat = ReadZone("gamedata", Cop);
	const auto Chernobyl = ReadZone("gamedata_coc", Coc);
	bool Passed = Expect("both authored packs supply an independently loadable two-layer definition",
		Pripyat && Chernobyl && Pripyat->Layers.size() == 2 && Chernobyl->Layers.size() == 2);
	if (!Passed)
	{
		return false;
	}
	const auto& Jupiter = Pripyat->Layers[0];
	const auto& JupiterNext = Pripyat->Layers[1];
	Passed &= Expect("Call of Pripyat preserves authored weights, the starting item, and the patrol list",
		Jupiter.Artefacts.size() == 5 && Jupiter.Artefacts[3].Section == "af_eye" && Jupiter.Artefacts[3].Weight == 2 &&
		Jupiter.StartArtefacts == List<std::string>{"af_eye"} && Jupiter.RespawnTries == 2 &&
		Jupiter.Patrols == List<std::string>{"jup_b10_af_way_1", "jup_b10_af_way_2", "jup_b10_af_way_3"});
	Passed &= Expect("inherited mines occur in both layers and a layer-exclusive mine remains exclusive",
		std::ranges::count(Jupiter.Mines, "jup_b10_zone_mine_thermal_average") == 1 &&
		std::ranges::count(JupiterNext.Mines, "jup_b10_zone_mine_thermal_average") == 1 &&
		std::ranges::count(Jupiter.Mines, "jup_b10_zone_mine_thermal_average_0009") == 1 &&
		std::ranges::count(JupiterNext.Mines, "jup_b10_zone_mine_thermal_average_0009") == 0);
	const auto& Marsh = Chernobyl->Layers[1];
	Passed &= Expect("Call of Chernobyl preserves the shared field, blank start, and fewer ways than artefact slots",
		Marsh.Fields == List<std::string>{"mar_2c_01_anomaly_spot"} && Marsh.Mines.size() == 4 && Marsh.Artefacts.size() == 7 &&
		Marsh.StartArtefacts.empty() && Marsh.MaxArtefacts == 2 && Marsh.Patrols == List<std::string>{"mar_2c_01_af_way"});
	return Passed;
}

Ini MakeInlineZone()
{
	Ini Inline;
	Inline.Sections["anomal_zone"].Data = {{"artefacts", "af_a, af_b"}, {"artefact_ways", "way"}, {"coeff", "4, 2"},
		{"coeffs_section", "{+story,=effect(a,b)} alternate, coeff"}, {"alternate", "8, 1"}};
	Inline.Sections["layer_1"].Data = {{"artefact_count", "0"}, {"applying_force_xz", "12.5"}, {"mines_section", "mine_names"}};
	Inline.Sections["mine_names"].Data = {{"mine", ""}};
	return Inline;
}

bool CheckValidation()
{
	const auto NoFile = [](xr_string_view) -> std::optional<Ini> { return std::nullopt; };
	const auto Known = [](Reference Type, xr_string_view Name) {
		return (Type == Reference::Artefact && (Name == "af_a" || Name == "af_b")) ||
			(Type == Reference::Patrol && Name == "way") || (Type == Reference::Field && Name == "mine");
	};
	const auto ReadZone = [&](const Ini& Config) { return Read<ZoneDefinition>(Config, NoFile, Known); };
	const auto Base = ReadZone(MakeInlineZone());
	bool Passed = Expect("inline definitions use layer overrides and the actor-free base coefficients", Base && Base->Layers.size() == 1 &&
		Base->Layers[0].Artefacts.size() == 2 && Base->Layers[0].Artefacts[0].Weight == 4 && Base->Layers[0].RespawnTries == 0 &&
		Base->Layers[0].ForceXZ == 12.5f && Base->Layers[0].ForceY == 400.f);
	const auto Set = [&](const char* Section, const char* Key, const char* Value) {
		auto Config = MakeInlineZone();
		Config.Sections[Section].Data[Key] = Value;
		return ReadZone(Config);
	};
	Passed &= Expect("a missing external file cannot fall back to inline content",
		Set("anomal_zone", "cfg", "missing.ltx") == std::unexpected(Failure{Error::MissingConfig}));
	Passed &= Expect("a declared second layer must exist",
		Set("anomal_zone", "layers_count", "2") == std::unexpected(Failure{Error::Layer, 2}));
	Passed &= Expect("zero layers are invalid",
		Set("anomal_zone", "layers_count", "0") == std::unexpected(Failure{Error::LayerCount}));
	Passed &= Expect("numeric overrides must be complete, nonnegative, and finite",
		Set("layer_1", "max_artefacts", "-1") == std::unexpected(Failure{Error::Limits, 1}) &&
		Set("layer_1", "respawn_tries", "2x") == std::unexpected(Failure{Error::Limits, 1}) &&
		Set("layer_1", "applying_force_y", "nan") == std::unexpected(Failure{Error::Force, 1}));
	Passed &= Expect("bad field, mine, artefact, and patrol references are rejected in the layer that uses them",
		Set("layer_1", "field_name", "unknown") == std::unexpected(Failure{Error::Fields, 1}) &&
		Set("layer_1", "mines_section", "unknown") == std::unexpected(Failure{Error::Mines, 1}) &&
		Set("layer_1", "start_artefact", "unknown") == std::unexpected(Failure{Error::Artefacts, 1}) &&
		Set("layer_1", "artefact_ways", "way, unknown") == std::unexpected(Failure{Error::Patrols, 1}));
	auto UnknownMine = MakeInlineZone();
	UnknownMine.Sections["mine_names"].Data["unknown_mine"] = "";
	Passed &= Expect("an existing mine list still requires each named field to resolve",
		ReadZone(UnknownMine) == std::unexpected(Failure{Error::Mines, 1}));
	Passed &= Expect("weight count must match the artefact list and the total must fit the sampler",
		Set("layer_1", "coeff", "1") == std::unexpected(Failure{Error::Weights, 1}) &&
		Set("layer_1", "coeff", "4294967295,1") == std::unexpected(Failure{Error::Weights, 1}));
	auto NoPaths = MakeInlineZone();
	NoPaths.Sections["anomal_zone"].Data.erase("artefact_ways");
	Passed &= Expect("a disabled respawn can omit patrols", ReadZone(NoPaths).has_value());
	NoPaths.Sections["layer_1"].Data["respawn_tries"] = "1";
	Passed &= Expect("an enabled respawn requires a patrol", ReadZone(NoPaths) == std::unexpected(Failure{Error::Patrols, 1}));
	NoPaths.Sections.erase("layer_1");
	NoPaths.Sections["anomal_zone"].Data["max_artefacts"] = "0";
	const auto ImplicitLayer = ReadZone(NoPaths);
	Passed &= Expect("a single implicit layer can carry a zero capacity", ImplicitLayer && ImplicitLayer->Layers.size() == 1 &&
		ImplicitLayer->Layers[0].MaxArtefacts == 0 && ImplicitLayer->Layers[0].Patrols.empty());
	const auto Alternate = Set("layer_1", "coeffs_section", "alternate");
	Passed &= Expect("a literal coefficient key is available without actor state", Alternate && Alternate->Layers[0].Artefacts[0].Weight == 8);
	Passed &= Expect("an omitted mine section is distinct from a missing named section",
		Set("layer_1", "mines_section", "").has_value());
	const auto Uniform = Set("layer_1", "coeff", "0,0");
	Passed &= Expect("an all-zero weight list returns the authored uniform fallback",
		Uniform && Uniform->Layers[0].Artefacts[0].Weight == 1 && Uniform->Layers[0].Artefacts[1].Weight == 1);
	return Passed;
}
}

int main(int Argc, char** Argv)
{
	if (Argc != 2)
	{
		return 2;
	}
	bool Passed = CheckPacks(Argv[1]);
	Passed &= CheckValidation();
	return Passed ? 0 : 1;
}
