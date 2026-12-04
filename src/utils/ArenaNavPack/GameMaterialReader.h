#pragma once

#include "CFormReader.h"

#include <map>

namespace Multiplayer::ArenaCollision
{
struct Material
{
	f32 Visibility;
	bool Dynamic;
	bool Passable = false;
	bool ActorObstacle = false;
};

using MaterialTable = std::map<u32, Material>;

enum class MaterialError
{
	InvalidChunks,
	UnsupportedVersion,
	UnsupportedCompression,
	InvalidRecord,
	DuplicateId
};

[[nodiscard]] std::expected<MaterialTable, MaterialError> ReadGameMaterials(Bytes Data);
const char* Describe(MaterialError Code);
} // namespace Multiplayer::ArenaCollision

