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
	// Reads the effector section a view cue names from this game's config. Empty when the config lacks the section or
	// one of its lines, since the cue came over the network.
	[[nodiscard]] static std::optional<MonsterViewEffect> Find(const Multiplayer::Coop::EffectorSection& Section);

	// The local player sees the effect at once. A survivor on a worker records it as a view cue for its client, unless
	// the section name falls outside the cue charset. Scale weakens the shake and the post-process.
	void Present(CActor& Target, float Scale = 1.f) const;
	// Plays the effect on the cameras of the actor the player views through.
	void Play(CActor& Viewer, float Scale) const;

private:
	void Read(const char* Name);

	SAttackEffector Effector{};
	std::optional<Multiplayer::Coop::EffectorSection> Cue;
};
