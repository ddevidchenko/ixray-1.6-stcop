#pragma once

#ifdef XR_MP_BUILD
#include "../../xrCore/_matrix.h"

class CActor;
class IRenderVisual;

namespace Multiplayer::Coop
{
class CoopWeaponPresentation
{
public:
	CoopWeaponPresentation() = default;
	~CoopWeaponPresentation();
	CoopWeaponPresentation(const CoopWeaponPresentation&) = delete;
	CoopWeaponPresentation& operator=(const CoopWeaponPresentation&) = delete;

	void SetProfile(u32 Profile);
	void Reset() noexcept;
	void RenderFor(CActor& Actor);
	[[nodiscard]] u32 AnimationSlot() const noexcept { return Slot; }

private:
	u32 Profile = 0;
	u32 Slot = 0;
	bool SingleHand = false;
	IRenderVisual* Model = nullptr;
	Fmatrix Offset;
	Fmatrix Transform;
};
}
#endif
