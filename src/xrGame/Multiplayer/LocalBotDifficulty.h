#pragma once

#include "../../xrCore/ScalarTypes.h"
#include "../../xrCore/_stl_extensions_nonalloc.h"

#include <optional>

namespace Multiplayer::LocalBotMatch
{
enum class Difficulty : u32
{
	Legacy,
	Easy,
	Normal,
	Hard
};

inline constexpr Difficulty DefaultDifficulty = Difficulty::Normal;

struct Skill
{
	Difficulty Level;
	xr_string_view Token;
	const char* Label;
	u32 ReactionMs;
};

inline constexpr Skill Skills[]{
	{Difficulty::Easy, "easy", "st_local_bots_easy", 450},
	{Difficulty::Normal, "normal", "st_local_bots_normal", 250},
	{Difficulty::Hard, "hard", "st_local_bots_hard", 100}
};

inline constexpr const Skill* Profile(Difficulty Level)
{
	for (const auto& Skill : Skills)
	{
		if (Skill.Level == Level)
		{
			return &Skill;
		}
	}
	return nullptr;
}

inline constexpr Difficulty ParseDifficulty(xr_string_view Token)
{
	for (const auto& Skill : Skills)
	{
		if (Skill.Token == Token)
		{
			return Skill.Level;
		}
	}
	return Difficulty::Legacy;
}

class FireReaction
{
	u32 ReactionMs = 0;
	std::optional<u16> Target;
	u32 AcquiredAt = 0;
	bool Visible = false;
	bool Settled = false;

public:
	void Reset(Difficulty Level)
	{
		*this = {};
		if (const auto* Skill = Profile(Level))
		{
			ReactionMs = Skill->ReactionMs;
		}
	}

	bool Configured() const { return ReactionMs != 0; }
	bool AllowsFire() const { return !Configured() || Settled; }

	void Observe(u32 Now, std::optional<u16> Selected, bool CurrentlyVisible)
	{
		if (Selected != Target)
		{
			Target = Selected;
			Visible = Settled = false;
		}
		if (Target && CurrentlyVisible)
		{
			if (!Visible)
			{
				AcquiredAt = Now;
				Settled = false;
			}
			else if (Now - AcquiredAt >= ReactionMs)
			{
				Settled = true;
			}
			Visible = true;
		}
		else
		{
			// A settled target may still be suppressed using existing sight memory.
			Visible = false;
		}
	}
};
} // namespace Multiplayer::LocalBotMatch

