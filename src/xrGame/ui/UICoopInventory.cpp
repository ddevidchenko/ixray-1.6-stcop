#include "StdAfx.h"
#include "UICoopInventory.h"

#ifdef XR_MP_BUILD
#include "../../xrEngine/string_table.h"
#include "../../xrNetServer/Multiplayer/CoopOwnerInventory.h"
#include "../../xrUI/ui_base.h"
#include "../../xrUI/Widgets/UIScrollView.h"
#include "../../xrUI/Widgets/UIStatic.h"
#include "../../xrUI/ui_defs.h"
#include "../../xrEngine/xr_level_controller.h"

namespace
{
CUIStatic* InventoryText(const char* Text, const Frect& Rect, u32 Color)
{
	auto* Label = new CUIStatic();
	Label->SetWndRect(Rect);
	Label->SetFont(UI().Font().pFontSystem16);
	Label->SetTextColor(Color);
	Label->SetText(Text);
	return Label;
}
}

CUICoopInventory::CUICoopInventory()
{
	constexpr float Width = 660.f;
	constexpr float Height = 516.f;
	SetWndRect(Frect().set((UI_BASE_WIDTH - Width) / 2.f, (UI_BASE_HEIGHT - Height) / 2.f, Width, Height));

	auto* Background = new CUIStatic();
	Background->SetWndRect(Frect().set(0.f, 0.f, Width, Height));
	Background->InitTexture("ui\\ui_noise");
	Background->SetStretchTexture(true);
	Background->SetTextureColor(color_argb(250, 32, 36, 40));
	Background->SetAutoDelete(true);
	AttachChild(Background);

	auto* Title = InventoryText("Co-op inventory (read-only)", Frect().set(22.f, 18.f, Width - 44.f, 20.f), 0xfff0ece1);
	Title->SetAutoDelete(true);
	AttachChild(Title);

	Rows = new CUIScrollView();
	Rows->SetWndRect(Frect().set(22.f, 53.f, Width - 44.f, Height - 73.f));
	Rows->SetAutoDelete(true);
	AttachChild(Rows);
	Rows->InitScrollView();
}

void CUICoopInventory::ShowRevision(const Multiplayer::Coop::OwnerInventoryRevision* Inventory)
{
	const auto Revision = Inventory ? std::optional(Inventory->Revision) : std::nullopt;
	if (HasDisplayed && Revision == DisplayedRevision)
	{
		return;
	}
	HasDisplayed = true;
	DisplayedRevision = Revision;
	const int Scroll = Inventory ? Rows->GetCurrentScrollPos() : 0;
	Rows->Clear();
	const auto AddRow = [&](const char* Text) {
		auto* Label = InventoryText(Text, Frect().set(0.f, 0.f, Rows->GetDesiredChildWidth(), 24.f), 0xffddd8cc);
		Label->SetTextComplexMode(true);
		Label->AdjustHeightToText();
		Rows->AddWindow(Label, true);
	};
	if (!Inventory || Inventory->Items.empty())
	{
		AddRow(Inventory ? "Inventory is empty." : "Waiting for inventory.");
	}
	else
	{
		using Multiplayer::InventoryPlace;
		for (const auto& Item : Inventory->Items)
		{
			const char* Section = Item.Section.View().data();
			const shared_str Name = g_pStringTable && pSettings->line_exist(Section, "inv_name")
				? g_pStringTable->translate(pSettings->r_string(Section, "inv_name")) : shared_str(Section);
			string32 Placement{};
			switch (Item.Place)
			{
			case InventoryPlace::Slot:
				xr_sprintf(Placement, "Slot %u", static_cast<unsigned>(Item.Slot));
				break;
			case InventoryPlace::Belt:
				xr_strcpy(Placement, "Belt");
				break;
			case InventoryPlace::Ruck:
				xr_strcpy(Placement, "Rucksack");
				break;
			}
			string64 Detail;
			xr_sprintf(Detail, "  |  %s  |  %u%%%s", Placement,
				static_cast<unsigned>(Item.Condition * 100.f + .5f), Item.Upgraded ? "  |  Upgraded" : "");
			xr_string Row = Name.c_str();
			Row += Detail;
			AddRow(Row.c_str());
		}
	}
	Rows->ForceUpdate();
	Rows->SetScrollPos(Scroll);
}

bool CUICoopInventory::HandleInput(int Key, EUIMessages Action)
{
	if (is_binded(kINVENTORY, Key) || is_binded(kQUIT, Key))
	{
		if (Action == WINDOW_KEY_PRESSED)
		{
			HideDialog();
		}
		return true;
	}
	const auto Direction = get_binded_action(Key, agUIGeneral);
	if (Direction != kUI_UP && Direction != kUI_DOWN)
	{
		return false;
	}
	if (Action == WINDOW_KEY_PRESSED)
	{
		Rows->SetScrollPos(Rows->GetCurrentScrollPos() + (Direction == kUI_UP ? -24 : 24));
	}
	return true;
}

bool CUICoopInventory::OnKeyboardAction(int Key, EUIMessages Action)
{
	return HandleInput(Key, Action) || CUIDialogWnd::OnKeyboardAction(Key, Action);
}

bool CUICoopInventory::OnGamepadKeyAction(int Key, EUIMessages Action)
{
	return HandleInput(Key, Action) || CUIDialogWnd::OnGamepadKeyAction(Key, Action);
}
#endif
