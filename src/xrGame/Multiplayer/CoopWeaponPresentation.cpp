#include "StdAfx.h"
#include "CoopWeaponPresentation.h"

#ifdef XR_MP_BUILD
#include "../Actor.h"
#include "../Level.h"
#include "../actor_anim_defs.h"
#include "../inventory_item.h"
#include "../../Include/xrRender/Kinematics.h"
#include "../../xrCore/Platform/Platform.h"
#include "../../xrEngine/Render.h"
#include "../../xrNetServer/Multiplayer/CoopWeaponProfile.h"
#include "../../xrPhysics/phvalide.h"

namespace Multiplayer::Coop
{
namespace
{
bool ModelExists(const char* Name)
{
	if (!Name || !*Name)
	{
		return false;
	}
	const xr_string Path = Platform::ValidPath(Name);
	xr_string Mesh = Path;
	if (!strext(Mesh.c_str()))
	{
		Mesh += ".ogf";
	}
	string_path Resolved;
	return FS.exist(Path.c_str()) || FS.exist(Resolved, "$level$", Mesh.c_str()) ||
		FS.exist(Resolved, _game_meshes_, Mesh.c_str());
}
}

CoopWeaponPresentation::~CoopWeaponPresentation()
{
	Reset();
}

void CoopWeaponPresentation::Reset() noexcept
{
	if (Model)
	{
		::Render->model_Delete(Model);
	}
	Profile = 0;
	Slot = 0;
}

void CoopWeaponPresentation::SetProfile(u32 NextProfile)
{
	if (NextProfile == Profile)
	{
		return;
	}
	Reset();
	Profile = NextProfile;
	if (!Profile || !pSettings)
	{
		return;
	}
	const auto Section = FindCoopWeaponSection(Profile, pSettings->sections(), [](const CInifile::Sect& Entry) {
		return EquipmentSection::Parse(Entry.Name.c_str());
	});
	if (!Section)
	{
		return;
	}
	const char* Name = Section->View().data();
	const u32 Animation = READ_IF_EXISTS(pSettings, r_u32, Name, "animation_slot", 0);
	const s32 Hands = READ_IF_EXISTS(pSettings, r_s32, Name, "hand_dependence", hdNone);
	const char* Mesh = READ_IF_EXISTS(pSettings, r_string, Name, "visual", nullptr);
	if (!Animation || Animation > _total_anim_slots_ || (Hands != hd1Hand && Hands != hd2Hand) || !ModelExists(Mesh))
	{
		return;
	}
	const Fvector Position = READ_IF_EXISTS(pSettings, r_fvector3, Name, "position", Fvector{});
	Fvector Rotation = READ_IF_EXISTS(pSettings, r_fvector3, Name, "orientation", Fvector{});
	if (!_valid(Position) || !_valid(Rotation))
	{
		return;
	}
	Rotation.mul(PI / 180.f);
	Offset.setHPB(Rotation.x, Rotation.y, Rotation.z);
	Offset.translate_over(Position);
	Model = ::Render->model_Create(Mesh);
	if (Model)
	{
		SingleHand = Hands == hd1Hand;
		Slot = Animation;
	}
}

void CoopWeaponPresentation::RenderFor(CActor& Actor)
{
	if (!Model || ::Render->get_HUD() || Level().CurrentViewEntity() == &Actor)
	{
		return;
	}
	auto* Skeleton = PKinematics(Actor.Visual());
	if (!Skeleton)
	{
		return;
	}
	u16 Left, Right, Finger;
	Actor.g_WeaponBones(Left, Right, Finger);
	if (SingleHand)
	{
		Left = Finger;
	}
	if (Left >= Skeleton->LL_BoneCount() || Right >= Skeleton->LL_BoneCount())
	{
		return;
	}
	Fmatrix LeftBone, RightBone;
	Skeleton->Bone_GetAnimPos(LeftBone, Left, u8(-1), false);
	Skeleton->Bone_GetAnimPos(RightBone, Right, u8(-1), false);

	Fmatrix Grip = RightBone;
	Fvector Forward;
	Forward.sub(LeftBone.c, RightBone.c);
	if (!fis_zero(Forward.magnitude()))
	{
		Forward.normalize();
		Fvector Across;
		Across.crossproduct(RightBone.j, Forward);
		if (!fis_zero(Across.magnitude()))
		{
			Across.normalize();
			Fvector Up;
			Up.crossproduct(Forward, Across);
			Grip.set(Across, Up, Forward, RightBone.c);
		}
	}
	Grip.mulA_43(Actor.XFORM());
	Transform.mul_43(Grip, Offset);
	if (!_valid(Transform))
	{
		return;
	}
	::Render->set_Transform(&Transform);
	::Render->add_Visual(Model);
	::Render->set_Transform(&Actor.XFORM());
}
}
#endif
