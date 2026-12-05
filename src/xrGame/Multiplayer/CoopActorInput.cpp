#include "../StdAfx.h"
#include "CoopActorInput.h"
#include "../../xrEngine/xr_level_controller.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace Multiplayer::Coop
{
void ActorInputReceiver::IR_OnActivate()
{
	HeldKeys.reset();
}

void ActorInputReceiver::IR_OnDeactivate()
{
	HeldKeys.reset();
}

void ActorInputReceiver::IR_OnKeyboardPress(int Key)
{
	if (Key > 0 && static_cast<std::size_t>(Key) < HeldKeys.size())
	{
		HeldKeys.set(Key);
	}
}

void ActorInputReceiver::IR_OnKeyboardRelease(int Key)
{
	if (Key > 0 && static_cast<std::size_t>(Key) < HeldKeys.size())
	{
		HeldKeys.reset(Key);
	}
}

void ActorInputReceiver::IR_OnKeyboardHold(int Key)
{
	IR_OnKeyboardPress(Key);
}

void ActorInputReceiver::IR_OnMouseMove(int X, int Y)
{
	const f32 Scale = psMouseSens * psMouseSensScale / 50.f;
	SetLook(LookYaw - Scale * static_cast<f32>(X),
		LookPitch + (psMouseInvert ? -1.f : 1.f) * Scale * .75f * static_cast<f32>(Y));
}

void ActorInputReceiver::SetLook(f32 AimYaw, f32 AimPitch) noexcept
{
	constexpr f32 Pi = std::numbers::pi_v<f32>;
	LookYaw = std::fmod(AimYaw, 2.f * Pi);
	LookPitch = std::clamp(AimPitch, -.5f * Pi, .5f * Pi);
}

ActorIntent ActorInputReceiver::Intent() const
{
	const auto Held = [&](EGameActions Action) {
		for (int Slot : {0, 1})
		{
			const int Key = get_action_dik(Action, Slot);
			if (Key > 0 && static_cast<std::size_t>(Key) < HeldKeys.size() && HeldKeys.test(Key))
			{
				return true;
			}
		}
		return false;
	};
	const int Forward = int(Held(kFWD)) - int(Held(kBACK));
	const int Right = int(Held(kR_STRAFE)) - int(Held(kL_STRAFE));
	const auto Button = [&](EGameActions Action, HeldButton Button) -> u16 {
		return Held(Action) ? static_cast<u16>(Button) : 0;
	};
	const u16 Buttons = Button(kCROUCH, HeldButton::Crouch) | Button(kACCEL, HeldButton::Walk);
	return {static_cast<s8>(Forward * 127), static_cast<s8>(Right * 127), Buttons};
}
}
