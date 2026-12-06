//////////////////////////////////////////////////////////////////////
// ExplosiveRocket.cpp:	ракета, которой стреляет RocketLauncher 
//						взрывается при столкновении
//////////////////////////////////////////////////////////////////////

#include "StdAfx.h"
#include "../Include/xrRender/Kinematics.h"
#include "ExplosiveRocket.h"
#include "PhysicsShellHolder.h"
#include "Level.h"
#include "xrServer.h"
#include "Multiplayer/PerceptionClock.h"
#include "../xrPhysics/PhysicsShell.h"

DLL_Pure* CExplosiveRocket::_construct()
{
	CCustomRocket::_construct();
	CInventoryItem::_construct();
	return this;
}

void CExplosiveRocket::Load(const char* section)
{
	inherited::Load(section);
	CInventoryItem::Load(section);
	CExplosive::Load(section);
}

bool CExplosiveRocket::net_Spawn(CSE_Abstract* DC)
{
	WorkerFlight = {};
	bool result = inherited::net_Spawn(DC);
	result = result && CInventoryItem::net_Spawn(DC);
	Fvector box; BoundingBox().getsize(box);
	float max_size = std::max(std::max(box.x, box.y), box.z);
	box.set(max_size, max_size, max_size);
	box.mul(3.0f);
	CExplosive::SetExplosionSize(box);

	return result;
}

bool CExplosiveRocket::CanContact(const CGameObject* Other) const
{
	const auto& Launch = WorkerFlight.GetLaunch();
	if (!Launch)
	{
		return inherited::CanContact(Other);
	}
	auto* Server = Level().Server;
	const auto* Authority = Server ? Server->WorkerTickAuthority() : nullptr;
	if (!Authority || !WorkerFlight.CanRecordImpact(*Authority, Launch->Projectile))
	{
		return false;
	}
	if (!Other || Other->ID() != Launch->Shooter.Id)
	{
		return true;
	}
	const auto Life = Server->WorkerCombatantAt(Other->ID(), u64(-1));
	return !Life || !WorkerFlight.IgnoresContactWith(*Life);
}

void CExplosiveRocket::Contact(const Fvector& pos, const Fvector& normal)
{
	if (const auto& Launch = WorkerFlight.GetLaunch())
	{
		auto* Server = Level().Server;
		const auto* Authority = Server ? Server->WorkerTickAuthority() : nullptr;
		if (Authority)
		{
			(void)WorkerFlight.RecordImpact(*Authority, Launch->Projectile,
				{{pos.x, pos.y, pos.z}, {normal.x, normal.y, normal.z}});
		}
		return;
	}
	if (eCollide == m_eState)
	{
		return;
	}

	if (m_bLaunched)
	{
		CExplosive::GenExplodeEvent(pos, normal);
	}

	inherited::Contact(pos, normal);
}

void CExplosiveRocket::net_Destroy()
{
	CInventoryItem::net_Destroy();
	CExplosive::net_Destroy();
	inherited::net_Destroy();
}

void CExplosiveRocket::OnH_A_Independent()
{
	inherited::OnH_A_Independent();
	SetCanTake(false);
}

void CExplosiveRocket::OnH_B_Independent(bool just_before_destroy)
{
	CInventoryItem::OnH_B_Independent(just_before_destroy);
	inherited::OnH_B_Independent(just_before_destroy);
}

void CExplosiveRocket::SetWorkerLaunchParams(const Fmatrix& Pose, const Fvector& Velocity)
{
	SetLaunchParams(Pose, Velocity, Fvector().set(0.f, 0.f, 0.f));
	// Managed projectile deadlines are measured in simulation ticks.
	m_time_to_explode = std::numeric_limits<float>::max();
}

Multiplayer::Coop::WorkerProjectileImpact CExplosiveRocket::SampleWorkerFuse()
{
	Fmatrix Solved = XFORM();
	if (auto* Shell = PPhysicsShell())
	{
		Shell->GetGlobalTransformDynamic(&Solved);
	}
	return {{Solved.c.x, Solved.c.y, Solved.c.z}, {Solved.k.x, Solved.k.y, Solved.k.z}};
}

void CExplosiveRocket::ResolveWorkerFlight(const Multiplayer::AuthoritativeMap& Authority,
	Multiplayer::WorkerCombatant Life, u16 Initiator)
{
	SetInitiator(Initiator);
	const auto Impact = WorkerFlight.Resolve(Authority, Life, [this] { return SampleWorkerFuse(); });
	if (Impact)
	{
		const auto Position = Fvector().set(Impact->Position[0], Impact->Position[1], Impact->Position[2]);
		const auto Normal = Fvector().set(Impact->Normal[0], Impact->Normal[1], Impact->Normal[2]);
		CCustomRocket::Contact(Position, Normal);
		PlayContact();

		NET_Packet Packet;
		Packet.write_start();
		Packet.w_u16(Initiator);
		Packet.w_vec3(Position);
		Packet.w_vec3(Normal);
		Packet.read_start();
		CExplosive::OnEvent(Packet, GE_GRENADE_EXPLODE);
	}
	if (WorkerFlight.HasResolved())
	{
		AdvanceExplosion(Multiplayer::WorkerFixedTickDriver::TickSeconds, Level().WorkerPerceptionClock().WrappedTime());
	}
}

void CExplosiveRocket::UpdateCL()
{
	if (eCollide == m_eState && !WorkerFlight.GetLaunch())
	{
		CExplosive::UpdateCL();
		inherited::UpdateCL();
	}
	else
	{
		inherited::UpdateCL();
	}
}

void CExplosiveRocket::OnEvent(NET_Packet& P, u16 type)
{
	CExplosive::OnEvent(P, type);
	inherited::OnEvent(P, type);
}

void CExplosiveRocket::make_Interpolation()
{
	inherited::make_Interpolation();
}

void CExplosiveRocket::PH_B_CrPr()
{
	inherited::PH_B_CrPr();
}

void CExplosiveRocket::PH_I_CrPr()
{
	inherited::PH_I_CrPr();
}

void CExplosiveRocket::PH_A_CrPr()
{
	if (m_just_after_spawn)
	{
		CPhysicsShellHolder& obj = CInventoryItem::object();
		VERIFY(obj.Visual());
		IKinematics* K = obj.Visual()->dcast_PKinematics();
		VERIFY(K);

		if (!obj.PPhysicsShell())
		{
			Msg("! ERROR: PhysicsShell is nullptr, object [%s][%d]", obj.cName().c_str(), obj.ID());
			return;
		}

		if (!obj.PPhysicsShell()->isFullActive())
		{
			K->CalculateBones_Invalidate();
			K->CalculateBones(true);
		}
		obj.PPhysicsShell()->GetGlobalTransformDynamic(&obj.XFORM());
		K->CalculateBones_Invalidate();
		K->CalculateBones(true);
		obj.spatial_move();
		m_just_after_spawn = false;
	}
}

#ifdef DEBUG
void CExplosiveRocket::PH_Ch_CrPr()
{
	inherited::PH_Ch_CrPr();
}
#endif
#ifdef DEBUG_DRAW
void CExplosiveRocket::OnRender()
{
	inherited::OnRender();
}
#endif

void CExplosiveRocket::reinit()
{
	inherited::reinit();
	CInventoryItem::reinit();
}

void CExplosiveRocket::reload(const char* section)
{
	inherited::reload(section);
	CInventoryItem::reload(section);
}

void CExplosiveRocket::activate_physic_shell()
{
	inherited::activate_physic_shell();
}

void CExplosiveRocket::on_activate_physic_shell()
{
	CCustomRocket::activate_physic_shell();
}

void CExplosiveRocket::setup_physic_shell()
{
	inherited::setup_physic_shell();
}

void CExplosiveRocket::create_physic_shell()
{
	inherited::create_physic_shell();
}

bool CExplosiveRocket::Useful() const
{
	return inherited::Useful();
}
void CExplosiveRocket::net_Relcase(CObject* O)
{
	CExplosive::net_Relcase(O);
	inherited::net_Relcase(O);
}
