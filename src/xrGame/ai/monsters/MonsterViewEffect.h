#pragma once

#include "ai_monster_defs.h"
#include "../../../xrNetServer/Multiplayer/CoopViewCue.h"

#include <optional>

class CActor;

// A monster's view effector: a camera shake and a screen post-process that one config section describes.
class MonsterViewEffect
{
public:
	// Reads the effector section that Line names in the monster's Section.
	void Load(const char* Section, const char* Line);
	// The local player sees the effect at once. A survivor on a worker records it as a view cue for its client, unless
	// the section name falls outside the cue charset. Scale weakens the shake and the post-process.
	void Present(CActor& Target, float Scale = 1.f) const;

private:
	SAttackEffector Effector{};
	std::optional<Multiplayer::Coop::EffectorSection> Cue;
};
