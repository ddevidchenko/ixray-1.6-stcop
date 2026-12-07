#include "StdAfx.h"
#include "CoopActorInput.h"
#include "../../xrEngine/xr_level_controller.h"
#ifdef XR_MP_BUILD
#include "../ui/UIGameCustom.h"
#endif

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
#ifdef XR_MP_BUILD
	if (auto* Ui = CurrentGameUI(); Ui &&
		(Ui->IR_UIOnKeyboardPress(Key) || (is_binded(kINVENTORY, Key) && Ui->ShowActorMenu())))
	{
		HeldKeys.reset();
		return;
	}
#endif
	IR_OnKeyboardHold(Key);
}

void ActorInputReceiver::IR_OnKeyboardRelease(int Key)
{
	if (Key > 0 && static_cast<std::size_t>(Key) < HeldKeys.size())
	{
		HeldKeys.reset(Key);
	}
#ifdef XR_MP_BUILD
	if (auto* Ui = CurrentGameUI())
	{
		Ui->IR_UIOnKeyboardRelease(Key);
	}
#endif
}

void ActorInputReceiver::IR_OnKeyboardHold(int Key)
{
#ifdef XR_MP_BUILD
	if (auto* Ui = CurrentGameUI(); Ui && Ui->TopInputReceiver())
	{
		Ui->IR_UIOnKeyboardHold(Key);
		return;
	}
#endif
	if (Key > 0 && static_cast<std::size_t>(Key) < HeldKeys.size())
	{
		HeldKeys.set(Key);
	}
}

void ActorInputReceiver::IR_OnMouseMove(int X, int Y)
{
#ifdef XR_MP_BUILD
	if (auto* Ui = CurrentGameUI(); Ui && Ui->TopInputReceiver())
	{
		Ui->IR_UIOnMouseMove(X, Y);
		return;
	}
#endif
	const f32 Scale = psMouseSens * psMouseSensScale / 50.f;
	SetLook(LookYaw - Scale * static_cast<f32>(X),
		LookPitch + (psMouseInvert ? -1.f : 1.f) * Scale * .75f * static_cast<f32>(Y));
}

#ifdef XR_MP_BUILD
void ActorInputReceiver::IR_OnMousePress(int Button)
{
	if (Button >= 0 && Button <= MOUSE_5 - MOUSE_1)
	{
		IR_OnKeyboardPress(MOUSE_1 + Button);
	}
}

void ActorInputReceiver::IR_OnMouseRelease(int Button)
{
	if (Button >= 0 && Button <= MOUSE_5 - MOUSE_1)
	{
		IR_OnKeyboardRelease(MOUSE_1 + Button);
	}
}

void ActorInputReceiver::IR_OnMouseWheel(int Direction)
{
	if (auto* Ui = CurrentGameUI())
	{
		Ui->IR_UIOnMouseWheel(Direction);
	}
}

void ActorInputReceiver::IR_GamepadKeyPress(int Key)
{
	if (auto* Ui = CurrentGameUI(); Ui &&
		(Ui->IR_UIOnGamepadKeyPress(Key) || (is_binded(kINVENTORY, Key) && Ui->ShowActorMenu())))
	{
		HeldKeys.reset();
	}
}
#endif

void ActorInputReceiver::SetLook(f32 AimYaw, f32 AimPitch) noexcept
{
	constexpr f32 Pi = std::numbers::pi_v<f32>;
	LookYaw = std::fmod(AimYaw, 2.f * Pi);
	LookPitch = std::clamp(AimPitch, -.5f * Pi, .5f * Pi);
}

ActorIntent ActorInputReceiver::Intent() const
{
#ifdef XR_MP_BUILD
	if (auto* Ui = CurrentGameUI(); Ui && Ui->TopInputReceiver())
	{
		return {};
	}
#endif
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
