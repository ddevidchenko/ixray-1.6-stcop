#include "../../../xrGame/Multiplayer/AuthoredAnomalyTypes.h"
#include "../../../xrGame/Multiplayer/WorkerAnomalyRegistration.h"
#include "../../../xrGame/Multiplayer/WorkerAnomalyState.h"
#include "../../../xrGame/Multiplayer/WorkerPatrolFile.h"

#include <bit>
#include <cstdio>
#include <limits>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace
{
using namespace Multiplayer;
namespace Patrol = WorkerPatrolFile;
using Bytes = std::vector<u8>;

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

template <class Word>
void Put(Bytes& Out, Word Value)
{
	for (std::size_t Index = 0; Index < sizeof(Word); ++Index)
	{
		Out.push_back(u8(Value >> (Index * 8)));
	}
}

void ZString(Bytes& Out, xr_string_view Text)
{
	Out.insert(Out.end(), Text.begin(), Text.end());
	Out.push_back(0);
}

void Chunk(Bytes& Out, u32 Id, const Bytes& Contents)
{
	Put(Out, Id);
	Put(Out, static_cast<u32>(Contents.size()));
	Out.insert(Out.end(), Contents.begin(), Contents.end());
}

struct PathInput
{
	xr_string_view Name = "authored_way";
	bool BadVersion = false;
	bool MissingNameTerminator = false;
	bool MissingPointTerminator = false;
	bool NonFinitePoint = false;
	bool OutsideLink = false;
	f32 LinkWeight = 1.f;
	bool DuplicateLink = false;
	bool DuplicateNameChunk = false;
	bool OmitLinks = false;
};

Bytes MakePath(PathInput Input = {})
{
	Bytes Raw;
	Bytes Version;
	Put(Version, u16(Input.BadVersion ? 1 : 0x0013));
	Chunk(Raw, 1, Version);
	Bytes Name;
	ZString(Name, Input.Name);
	if (Input.MissingNameTerminator)
	{
		Name.pop_back();
	}
	Chunk(Raw, 5, Name);
	if (Input.DuplicateNameChunk)
	{
		Chunk(Raw, 5, Name);
	}
	Bytes Points;
	Put(Points, u16(2));
	for (u32 Index = 0; Index < 2; ++Index)
	{
		Put(Points, std::bit_cast<u32>(Input.NonFinitePoint ? std::numeric_limits<f32>::infinity() : f32(Index)));
		Put(Points, u32(0));
		Put(Points, u32(0));
		Put(Points, u32(0));
		ZString(Points, Index == 0 ? "entry" : "exit");
	}
	if (Input.MissingPointTerminator)
	{
		Points.pop_back();
	}
	Chunk(Raw, 2, Points);
	if (!Input.OmitLinks)
	{
		Bytes Links;
		const u16 Count = Input.DuplicateLink ? 2 : 1;
		Put(Links, Count);
		for (u16 Index = 0; Index < Count; ++Index)
		{
			Put(Links, u16(0));
			Put(Links, u16(Input.OutsideLink ? 2 : 1));
			Put(Links, std::bit_cast<u32>(Input.LinkWeight));
		}
		Chunk(Raw, 3, Links);
	}
	return Raw;
}

Bytes LevelGame(const Bytes& Path)
{
	Bytes Group;
	Chunk(Group, 0, Path);
	Bytes File;
	Chunk(File, 0x2000, {1, 2, 3});
	Chunk(File, 0x1000, Group);
	return File;
}

Patrol::Status Validate(const Bytes& File)
{
	return Patrol::Validate<std::unordered_set<xr_string_view>, std::unordered_set<u32>>(File);
}

bool CheckPatrolFile()
{
	Bytes NoPaths;
	Chunk(NoPaths, 0x2000, {1, 2, 3});
	bool Passed = Expect("maps containing only respawn data have no patrol group", Validate(NoPaths) == Patrol::Status::Absent);
	Bytes Empty;
	Chunk(Empty, 0x1000, {});
	Passed &= Expect("an editor-exported empty patrol group is valid", Validate(Empty) == Patrol::Status::Ready);
	const Bytes Valid = LevelGame(MakePath());
	Bytes Unrelated = Valid;
	Chunk(Unrelated, 0x80002001, {1, 2, 3});
	Passed &= Expect("unrelated level.game chunks are skipped, including compressed chunks outside the patrol group",
		Validate(Unrelated) == Patrol::Status::Ready);
	Bytes RepeatedRegistry = Valid;
	Chunk(RepeatedRegistry, 0x1000, {});
	Passed &= Expect("a second registry cannot hide behind an otherwise valid registry", Validate(RepeatedRegistry) == Patrol::Status::Invalid);
	Bytes Truncated = Valid;
	Truncated.pop_back();
	Passed &= Expect("a truncated outer chunk fails validation", Validate(Truncated) == Patrol::Status::Invalid);
	Passed &= Expect("a path requires its native version, terminated names, finite points, and links",
		Validate(LevelGame(MakePath({.BadVersion = true}))) == Patrol::Status::Invalid &&
		Validate(LevelGame(MakePath({.MissingNameTerminator = true}))) == Patrol::Status::Invalid &&
		Validate(LevelGame(MakePath({.MissingPointTerminator = true}))) == Patrol::Status::Invalid &&
		Validate(LevelGame(MakePath({.NonFinitePoint = true}))) == Patrol::Status::Invalid &&
		Validate(LevelGame(MakePath({.OmitLinks = true}))) == Patrol::Status::Invalid);
	Passed &= Expect("links require valid endpoints, finite nonnegative weights, and unique directed edges",
		Validate(LevelGame(MakePath({.OutsideLink = true}))) == Patrol::Status::Invalid &&
		Validate(LevelGame(MakePath({.LinkWeight = std::numeric_limits<f32>::quiet_NaN()}))) == Patrol::Status::Invalid &&
		Validate(LevelGame(MakePath({.LinkWeight = -1.f}))) == Patrol::Status::Invalid &&
		Validate(LevelGame(MakePath({.DuplicateLink = true}))) == Patrol::Status::Invalid);
	Passed &= Expect("duplicates inside a path cannot hide a valid first occurrence",
		Validate(LevelGame(MakePath({.DuplicateNameChunk = true}))) == Patrol::Status::Invalid);
	Bytes Duplicate;
	Bytes Group;
	Chunk(Group, 0, MakePath());
	Chunk(Group, 1, MakePath());
	Chunk(Duplicate, 0x1000, Group);
	Passed &= Expect("duplicate patrol names cannot overwrite one another", Validate(Duplicate) == Patrol::Status::Invalid);
	Bytes Compressed;
	Chunk(Compressed, 0x80001000, {0, 0, 0});
	Passed &= Expect("a compressed patrol chunk is identified before touching the payload", Validate(Compressed) == Patrol::Status::Compressed);
	return Passed;
}

template <class T>
using List = std::vector<T>;
template <class Key, class Value>
using Table = std::unordered_map<Key, Value>;
using Definition = AuthoredAnomaly::Definition<std::string, List>;

bool CheckRegistration()
{
	constexpr WorkerObjectLifetime Valid{8, 11};
	constexpr WorkerObjectLifetime Waiting{9, 12};
	constexpr WorkerObjectLifetime Replacement{8, 13};
	constexpr WorkerObjectLifetime Invalid{12, 0};
	WorkerAnomalyState<Definition, Table> Owner;
	std::vector<WorkerObjectLifetime> Reads;
	bool PatrolAvailable = false;
	bool Replaced = false;
	const auto IsCurrent = [&](WorkerObjectLifetime Zone) { return Zone != (Replaced ? Valid : Replacement); };
	const auto Read = [&](WorkerObjectLifetime Zone) -> std::optional<Definition> {
		Reads.push_back(Zone);
		if (Zone == Waiting && !PatrolAvailable)
		{
			return std::nullopt;
		}
		Definition Result;
		Result.Layers.resize(2);
		Result.Layers[0].Patrols.push_back("authored_way");
		return Result;
	};
	const xr_array Initial{Valid, Waiting, Invalid, Replacement, Valid};
	bool Passed = Expect("only current validated lives register at the first authored layer",
		RegisterWorkerAnomalyZones(Owner, Initial, IsCurrent, Read) == 1 && Reads == List<WorkerObjectLifetime>{Valid, Waiting} &&
		Owner.Status(Valid) == WorkerAnomalyZoneStatus{0, 0, 0} && !Owner.Status(Waiting) && !Owner.Status(Replacement));
	Passed &= Expect("a subsequent valid read registers only the formerly incomplete zone", Owner.SetActiveLayer(Valid, 1));
	PatrolAvailable = true;
	Reads.clear();
	Passed &= Expect("registration retries missing references without resetting an existing active layer",
		RegisterWorkerAnomalyZones(Owner, Initial, IsCurrent, Read) == 1 && Reads == List<WorkerObjectLifetime>{Waiting} &&
		Owner.Status(Valid) == WorkerAnomalyZoneStatus{1, 0, 0} && Owner.Status(Waiting) == WorkerAnomalyZoneStatus{0, 0, 0});
	Owner.RetireObject(Valid);
	Replaced = true;
	Reads.clear();
	Passed &= Expect("a replacement ID gets a fresh definition and delayed old-birth work is skipped",
		RegisterWorkerAnomalyZones(Owner, Initial, IsCurrent, Read) == 1 && Reads == List<WorkerObjectLifetime>{Replacement} &&
		!Owner.Status(Valid) && Owner.Status(Replacement) == WorkerAnomalyZoneStatus{0, 0, 0});
	return Passed;
}
}

int main()
{
	bool Passed = CheckPatrolFile();
	Passed &= CheckRegistration();
	return Passed ? 0 : 1;
}
