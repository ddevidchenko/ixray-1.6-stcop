#pragma once

#include "CoopActorControls.h"
#include "../../xrEngine/IInputReceiver.h"
#include "../../xrEngine/xr_input.h"

#include <bitset>

namespace Multiplayer::Coop
{
// The level captures this receiver after readiness. It never routes input to a CActor.
class ActorInputReceiver final : public IInputReceiver
{
public:
	void IR_OnActivate() override;
	void IR_OnDeactivate() override;
	void IR_OnKeyboardPress(int Key) override;
	void IR_OnKeyboardRelease(int Key) override;
	void IR_OnKeyboardHold(int Key) override;
	void IR_OnMouseMove(int X, int Y) override;
#ifdef XR_MP_BUILD
	void IR_OnMousePress(int Button) override;
	void IR_OnMouseRelease(int Button) override;
	void IR_OnMouseWheel(int Direction) override;
	void IR_GamepadKeyPress(int Key) override;
#endif

	void SetLook(f32 AimYaw, f32 AimPitch) noexcept;
	[[nodiscard]] ActorIntent Intent() const;
	[[nodiscard]] f32 Yaw() const noexcept { return LookYaw; }
	[[nodiscard]] f32 Pitch() const noexcept { return LookPitch; }

private:
	std::bitset<SDL_SCANCODE_COUNT> HeldKeys;
	f32 LookYaw = 0.f;
	f32 LookPitch = 0.f;
};
}
