#pragma once

#include "../../xrUI/Widgets/UIDialogWnd.h"

#ifdef XR_MP_BUILD
#include <optional>

namespace Multiplayer::Coop
{
struct OwnerInventoryRevision;
}

class CUIScrollView;

class CUICoopInventory final : public CUIDialogWnd
{
public:
	CUICoopInventory();
	void ShowRevision(const Multiplayer::Coop::OwnerInventoryRevision*);
	bool OnKeyboardAction(int Key, EUIMessages Action) override;
	bool OnGamepadKeyAction(int Key, EUIMessages Action) override;

private:
	bool HandleInput(int Key, EUIMessages Action);

	CUIScrollView* Rows;
	std::optional<u32> DisplayedRevision;
	bool HasDisplayed = false;
};
#endif
