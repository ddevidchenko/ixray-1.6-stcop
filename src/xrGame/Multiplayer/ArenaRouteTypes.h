#pragma once

#include "ArenaLadderTraversal.h"

#include <optional>

namespace Multiplayer::ArenaNavigation
{
enum class RoutePose
{
	Standing,
	Crouching
};

enum class RouteAction
{
	Start,
	Walk,
	Crouch,
	Stand,
	Ladder
};

struct RouteRequest
{
	u32 Start;
	u32 Goal;
	RoutePose StartPose = RoutePose::Standing;
	std::optional<RoutePose> GoalPose{};
	bool CanCrouch = false;
};

struct RouteStep
{
	u32 Vertex;
	RoutePose Pose = RoutePose::Standing;
	RouteAction Action = RouteAction::Start;
	u32 Link = ArenaLadders::NoLink;
	bool operator==(const RouteStep&) const = default;
};
} // namespace Multiplayer::ArenaNavigation

