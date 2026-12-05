#include "../../../xrGame/Multiplayer/WorkerEmissionShelter.h"
#include "../../../xrCore/ScalarTypes.h"

#include <cstdio>
#include <limits>
#include <set>
#include <vector>

namespace
{
using Multiplayer::WorkerEmissionShelter::Allows;
using Multiplayer::WorkerEmissionShelter::Contains;

struct Point
{
	float x;
	float y;
	float z = 0;
};

struct Object
{
	u16 Id;
	xr_string_view Name;
	Point Center;
	float Radius;
	bool Restrictor = true;
	bool Destroying = false;

	u16 ID() const { return Id; }
	xr_string_view cName() const { return Name; }
	bool getDestroy() const { return Destroying; }
};

struct MapObjects
{
	std::vector<Object*> Objects;
	std::vector<Object*> Registered;

	u32 o_count() const { return static_cast<u32>(Objects.size()); }
	Object* o_get_by_iterator(u32 Index) const { return Objects[Index]; }
	Object* net_Find(u16 Id) const
	{
		for (auto* Entry : Registered)
		{
			if (Entry->ID() == Id)
			{
				return Entry;
			}
		}
		return nullptr;
	}
};

bool ContainsShape(const Object& Entry, const Point& Position)
{
	const float X = Entry.Center.x - Position.x;
	const float Y = Entry.Center.y - Position.y;
	const float Z = Entry.Center.z - Position.z;
	return Entry.Restrictor && X * X + Y * Y + Z * Z <= Entry.Radius * Entry.Radius;
}

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

bool CheckCatalogRules()
{
	bool Passed = Expect("a listed shelter without a rule is eligible", Allows(std::nullopt));
	Passed &= Expect("an explicitly unconditional shelter is eligible", Allows(xr_string_view{"true"}));
	Passed &= Expect("an explicitly unavailable shelter is excluded", !Allows(xr_string_view{"false"}));
	Passed &= Expect("a story condition with a true fallback is excluded", !Allows(xr_string_view{"{=squad_exist(squad)} false,true"}));
	Passed &= Expect("an effectful rule is excluded", !Allows(xr_string_view{"true %=set_story_flag%"}));
	Passed &= Expect("a supplied empty rule is excluded", !Allows(xr_string_view{}));
	return Passed;
}

bool CheckMembership()
{
	const std::set<xr_string_view> Names{"small", "large", "prop"};
	Object Small{1, "small", {0, 0}, 1};
	Object Large{2, "large", {3, 0}, 4};
	Object Unlisted{3, "unlisted", {20, 0}, 2};
	Object Prop{4, "prop", {25, 0}, 2, false};
	MapObjects Map{{&Small, &Large, &Unlisted, &Prop}, {&Small, &Large, &Unlisted, &Prop}};

	bool Passed = Expect("a point inside the larger shelter qualifies even though the smaller shelter is nearer",
		Contains(Map, Names, Point{0, 2}, ContainsShape));
	Passed &= Expect("a second resident can be exposed on the same map", !Contains(Map, Names, Point{14, 0}, ContainsShape));
	Passed &= Expect("an unlisted volume does not qualify", !Contains(Map, Names, Point{20, 0}, ContainsShape));
	Passed &= Expect("a listed object without restrictor geometry does not qualify", !Contains(Map, Names, Point{25, 0}, ContainsShape));
	Passed &= Expect("the native containment decision includes the shape boundary", Contains(Map, Names, Point{7, 0}, ContainsShape));
	Passed &= Expect("an earlier query does not change the result at the first position", Contains(Map, Names, Point{0, 2}, ContainsShape));

	int Probes = 0;
	auto CountProbe = [&](const Object&, const Point&)
	{
		++Probes;
		return false;
	};
	Passed &= Expect("a point with non-finite coordinates is unavailable",
		!Contains(Map, Names, Point{0, 0, std::numeric_limits<float>::quiet_NaN()}, CountProbe));
	Passed &= Expect("a map without a configured catalog has no shelters",
		!Contains(Map, std::set<xr_string_view>{}, Point{0, 0}, CountProbe));
	Passed &= Expect("invalid positions and empty catalogs never probe geometry", Probes == 0);
	return Passed;
}

bool CheckLiveMapMembership()
{
	const std::set<xr_string_view> Names{"shelter"};
	Object Retired{7, "shelter", {0, 0}, 2};
	Object Replacement{7, "shelter", {10, 0}, 2};
	Object OtherMapShelter{7, "shelter", {30, 0}, 2};
	MapObjects Map{{&Retired}, {&Retired}};
	bool Passed = Expect("a registered shelter is live", Contains(Map, Names, Point{0, 0}, ContainsShape));
	Retired.Destroying = true;
	Passed &= Expect("a still-registered shelter pending destruction is unavailable", !Contains(Map, Names, Point{0, 0}, ContainsShape));

	Retired.Destroying = false;
	Map.Objects.push_back(&Replacement);
	Map.Registered = {&Replacement};
	Passed &= Expect("a stale object with a reused ID and name does not shelter its old position",
		!Contains(Map, Names, Point{0, 0}, ContainsShape));
	Passed &= Expect("a replacement with the same name uses its own shape", Contains(Map, Names, Point{10, 0}, ContainsShape));
	Object Unrelated{7, "unrelated", {0, 0}, 2};
	Map.Objects.back() = &Unrelated;
	Map.Registered = {&Unrelated};
	Passed &= Expect("a replacement with an unlisted name does not inherit shelter eligibility",
		!Contains(Map, Names, Point{0, 0}, ContainsShape));
	Map.Objects.back() = &Replacement;
	Map.Registered = {&Replacement};
	MapObjects OtherMap{{&OtherMapShelter}, {&OtherMapShelter}};
	Passed &= Expect("maps with the same name and ID have independent geometry",
		Contains(Map, Names, Point{10, 0}, ContainsShape) &&
		!Contains(OtherMap, Names, Point{10, 0}, ContainsShape) && Contains(OtherMap, Names, Point{30, 0}, ContainsShape));

	Map.Objects.clear();
	Map.Registered.clear();
	Passed &= Expect("unloading a map discards its shelter geometry", !Contains(Map, Names, Point{10, 0}, ContainsShape));
	Passed &= Expect("unloading a different map leaves the active map's shelter available",
		Contains(OtherMap, Names, Point{30, 0}, ContainsShape));
	return Passed;
}
}

int main()
{
	bool Passed = CheckCatalogRules();
	Passed &= CheckMembership();
	Passed &= CheckLiveMapMembership();
	return Passed ? 0 : 1;
}
