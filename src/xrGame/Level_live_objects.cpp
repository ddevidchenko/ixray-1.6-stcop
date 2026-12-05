#include "StdAfx.h"
#include "Level.h"
#include "xrServer_Objects_ALife_All.h"
#include "../xrEngine/CustomHUD.h"

const char* CLevel::ProbeLiveObjects()
{
	constexpr u16 BoxId = 0xfffd;
	constexpr u16 ItemId = 0xfffe;
	if (game || g_hud || Objects.o_count() != 0 || !physics_world() || Server->GetClientsCount() != 0 ||
		Server->ID_to_entity(BoxId) || Server->ID_to_entity(ItemId) ||
		!pSettings->line_exist("inventory_box", "class") || !pSettings->line_exist("bandage", "class"))
	{
		return "fixture_error";
	}

	auto* BoxRecord = F_entity_Create("inventory_box");
	auto* ItemRecord = F_entity_Create("bandage");
	const xr_scope_exit ReleaseFixture([&] {
		if (ItemRecord)
		{
			F_entity_Destroy(ItemRecord);
		}
		if (BoxRecord)
		{
			F_entity_Destroy(BoxRecord);
		}
	});
	if (!BoxRecord || !ItemRecord || !smart_cast<CSE_ALifeInventoryBox*>(BoxRecord) || !ItemRecord->cast_inventory_item())
	{
		return "fixture_error";
	}

	BoxRecord->ID = BoxId;
	ItemRecord->ID = ItemId;
	ObjectSpace.GetBoundingVolume().getcenter(BoxRecord->o_Position);
	ItemRecord->o_Position = BoxRecord->o_Position;
	return Objects.net_Find(BoxId) || Objects.net_Find(ItemId) ? "failed" : "missing";
}

