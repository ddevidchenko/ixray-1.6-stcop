#pragma once

#include "../../xrCore/ScalarTypes.h"
#include "../../xrCore/_stl_extensions_nonalloc.h"

#include <charconv>
#include <cmath>
#include <cstdio>
#include <expected>
#include <limits>
#include <optional>
#include <type_traits>

namespace Multiplayer::AuthoredAnomaly
{
enum class Reference { Field, Artefact, Patrol };
enum class Error { MissingZone, MissingConfig, LayerCount, Layer, Limits, Force, Fields, Mines, Artefacts, Weights, Patrols };

struct Failure
{
	Error Code;
	u32 Layer = 0;
	bool operator==(const Failure&) const = default;
};

template <class Text, template <class> class List>
struct Definition
{
	using Name = Text;

	struct Artefact
	{
		Text Section;
		u32 Weight = 1;
	};

	struct Layer
	{
		u32 RespawnTries = 2;
		u32 MaxArtefacts = 3;
		f32 ForceXZ = 200.f;
		f32 ForceY = 400.f;
		List<Text> Fields;
		List<Text> Mines;
		List<Artefact> Artefacts;
		List<Text> StartArtefacts;
		List<Text> Patrols;
	};

	List<Layer> Layers;
};

namespace Detail
{
inline constexpr char ZoneSection[] = "anomal_zone";

inline xr_string_view Trim(xr_string_view Text)
{
	constexpr xr_string_view Whitespace = " \t\r\n";
	const auto First = Text.find_first_not_of(Whitespace);
	return First == xr_string_view::npos ? xr_string_view{} : Text.substr(First, Text.find_last_not_of(Whitespace) - First + 1);
}

inline bool IsName(xr_string_view Text)
{
	return !Text.empty() && Text.find_first_of(" \t\r\n{},%\"") == xr_string_view::npos;
}

template <class Ini>
std::optional<xr_string_view> Value(const Ini& Config, const char* Section, const char* Key)
{
	if (!Config.line_exist(Section, Key))
	{
		return std::nullopt;
	}
	const char* Raw = Config.r_string(Section, Key);
	const auto Text = Raw ? Trim(Raw) : xr_string_view{};
	return Text.size() >= 2 && Text.front() == '"' && Text.back() == '"' ? Trim(Text.substr(1, Text.size() - 2)) : Text;
}

template <class Number>
bool ReadNumber(xr_string_view Text, Number& Target)
{
	if (Text.empty())
	{
		return false;
	}
	const auto End = Text.data() + Text.size();
	const auto Parsed = std::from_chars(Text.data(), End, Target);
	if (Parsed.ec != std::errc{} || Parsed.ptr != End)
	{
		return false;
	}
	if constexpr (std::is_floating_point_v<Number>)
	{
		return std::isfinite(Target) && Target >= 0.f;
	}
	return true;
}

template <class Visit>
bool VisitList(xr_string_view Text, Visit Accept)
{
	if (Text.empty())
	{
		return true;
	}
	while (true)
	{
		const auto Comma = Text.find(',');
		const auto Token = Trim(Text.substr(0, Comma));
		if (Token.empty() || !Accept(Token))
		{
			return false;
		}
		if (Comma == xr_string_view::npos)
		{
			return true;
		}
		Text.remove_prefix(Comma + 1);
	}
}

template <class Artefacts>
bool ReadWeights(xr_string_view Text, Artefacts& Entries)
{
	if (Text.empty())
	{
		return true;
	}
	std::size_t Index = 0;
	u64 Total = 0;
	if (!VisitList(Text, [&](xr_string_view Token) {
		u32 Weight = 0;
		if (Index == Entries.size() || !ReadNumber(Token, Weight))
		{
			return false;
		}
		Entries[Index++].Weight = Weight;
		Total += Weight;
		return Total <= (std::numeric_limits<u32>::max)();
	}) || Index != Entries.size())
	{
		return false;
	}
	if (!Total)
	{
		for (auto& Entry : Entries)
		{
			Entry.Weight = 1;
		}
	}
	return true;
}

template <class Result, class Ini, class Resolve>
std::expected<typename Result::Layer, Failure> ReadLayer(const Ini& Config, const char* Section, u32 Index, bool Multiple, const Resolve& Exists)
{
	if (Multiple && !Config.section_exist(Section))
	{
		return std::unexpected(Failure{Error::Layer, Index});
	}
	const auto LayerValue = [&](const char* Key) { return Value(Config, Section, Key); };
	const auto Inherited = [&](const char* Key) {
		return LayerValue(Key).or_else([&] { return Value(Config, ZoneSection, Key); });
	};
	const auto Assign = [](std::optional<xr_string_view> Authored, auto& Target) {
		return !Authored || ReadNumber(*Authored, Target);
	};

	typename Result::Layer Layer;
	const auto Tries = LayerValue("respawn_tries").or_else([&] { return LayerValue("artefact_count"); })
		.or_else([&] { return Value(Config, ZoneSection, "respawn_tries"); });
	if (!Assign(Tries, Layer.RespawnTries) || !Assign(Inherited("max_artefacts"), Layer.MaxArtefacts))
	{
		return std::unexpected(Failure{Error::Limits, Index});
	}
	if (!Assign(Inherited("applying_force_xz"), Layer.ForceXZ) || !Assign(Inherited("applying_force_y"), Layer.ForceY))
	{
		return std::unexpected(Failure{Error::Force, Index});
	}

	const auto Valid = [&](Reference Type, xr_string_view Name) { return IsName(Name) && Exists(Type, Name); };
	const auto ReadNames = [&](const char* Key, Reference Type, auto& Names) {
		return VisitList(Inherited(Key).value_or(""), [&](xr_string_view Name) {
			if (!Valid(Type, Name))
			{
				return false;
			}
			Names.emplace_back(Name);
			return true;
		});
	};
	if (!ReadNames("field_name", Reference::Field, Layer.Fields))
	{
		return std::unexpected(Failure{Error::Fields, Index});
	}

	const typename Result::Name Mines(Inherited("mines_section").value_or(""));
	if (Mines.empty() ? Multiple : !Config.section_exist(Mines.c_str()))
	{
		return std::unexpected(Failure{Error::Mines, Index});
	}
	if (!Mines.empty())
	{
		for (const auto& Entry : Config.r_section(Mines.c_str()).Data)
		{
			const char* Name = Entry.first.c_str();
			if (!Name || !Valid(Reference::Field, Name))
			{
				return std::unexpected(Failure{Error::Mines, Index});
			}
			Layer.Mines.emplace_back(Name);
		}
	}

	const bool SpawnsArtefacts = Layer.RespawnTries != 0 && Layer.MaxArtefacts != 0;
	if (!VisitList(Inherited("artefacts").value_or(""), [&](xr_string_view Name) {
		if (!Valid(Reference::Artefact, Name))
		{
			return false;
		}
		Layer.Artefacts.push_back({typename Result::Name(Name)});
		return true;
	}) || !ReadNames("start_artefact", Reference::Artefact, Layer.StartArtefacts) || (SpawnsArtefacts && Layer.Artefacts.empty()))
	{
		return std::unexpected(Failure{Error::Artefacts, Index});
	}

	// A conditional selector can access story state or run effects. The worker uses base weights for it.
	const auto Selector = Inherited("coeffs_section").value_or("");
	const typename Result::Name CoefficientKey(IsName(Selector) ? Selector : "coeff");
	const auto Weights = Inherited(CoefficientKey.c_str()).or_else([&] { return Inherited("coeff"); });
	if (!ReadWeights(Weights.value_or(""), Layer.Artefacts))
	{
		return std::unexpected(Failure{Error::Weights, Index});
	}
	if (!ReadNames("artefact_ways", Reference::Patrol, Layer.Patrols) || (SpawnsArtefacts && Layer.Patrols.empty()))
	{
		return std::unexpected(Failure{Error::Patrols, Index});
	}
	return Layer;
}

template <class Result, class Ini, class Resolve>
std::expected<Result, Failure> ReadConfig(const Ini& Config, const Resolve& Exists)
{
	if (!Config.section_exist(ZoneSection))
	{
		return std::unexpected(Failure{Error::MissingZone});
	}
	u32 Count = 1;
	if (const auto ValueText = Value(Config, ZoneSection, "layers_count"); ValueText && (!ReadNumber(*ValueText, Count) || Count == 0))
	{
		return std::unexpected(Failure{Error::LayerCount});
	}

	Result Zone;
	for (u32 Offset = 0; Offset < Count; ++Offset)
	{
		const u32 Index = Offset + 1;
		char Section[sizeof("layer_4294967295")];
		std::snprintf(Section, sizeof(Section), "layer_%u", static_cast<unsigned>(Index));
		auto Layer = ReadLayer<Result>(Config, Section, Index, Count > 1, Exists);
		if (!Layer)
		{
			return std::unexpected(Layer.error());
		}
		Zone.Layers.push_back(std::move(*Layer));
	}
	return Zone;
}
}

// The result owns its names. The supplied INI reader resolves any section inheritance.
template <class Result, class Ini, class Load, class Resolve>
[[nodiscard]] std::expected<Result, Failure> Read(const Ini& SpawnIni, Load Open, Resolve Exists)
{
	const auto File = Detail::Value(SpawnIni, Detail::ZoneSection, "cfg").value_or("");
	if (File.empty())
	{
		return Detail::ReadConfig<Result>(SpawnIni, Exists);
	}
	auto Config = Open(File);
	if (!Config)
	{
		return std::unexpected(Failure{Error::MissingConfig});
	}
	return Detail::ReadConfig<Result>(*Config, Exists);
}
}
