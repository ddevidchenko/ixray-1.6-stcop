#include "StdAfx.h"
#include "Actor.h"
#include "xrServer.h"
#include "Inventory.h"
#include "WeaponMagazined.h"
#include "Level.h"
#include "ai_space.h"
#include "level_graph.h"
#include "level_changer.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include "../xrNetServer/CoopWorkerTransport.h"
#include "../xrPhysics/phvalide.h"

#include <algorithm>
#include <limits>

Multiplayer::Coop::Ipc::WorkerPoll xrServer::PollWorkerIpc() noexcept
{
	using namespace Multiplayer::Coop::Ipc;
	const auto* Grid = ai().get_level_graph();
	if (!StandaloneMapWorker || !Grid || GetClientsCount())
	{
		return WorkerPoll::Failed;
	}

	// The autonomous combat checkpoint also exercises the reference-only fixture leases.
	auto* Survivors = WorkerStalkerProbe.Phase == StalkerProbePhase::Inactive ? &WorkerIpcSurvivors : nullptr;
	return PollNativeWorkerTransport(Grid->header().vertex_count(), Survivors);
}

const Multiplayer::AuthoritativeMap* xrServer::WorkerTickAuthority() const noexcept
{
	const auto& Driver = Level().WorkerTicks;
	return Driver && Driver->IsReady() ? &Driver->Authority() : nullptr;
}

void xrServer::CaptureWorkerFirearmPoses(u64 Tick) noexcept
{
	WorkerIpcSurvivors.CaptureFirearmPoses(Tick);
}

void xrServer::RunWorkerWeapons() noexcept
{
	WorkerIpcSurvivors.RunWeapons();
}

bool xrServer::IsWorkerFirearmBindingCurrent(const Multiplayer::Coop::WorkerFirearmBinding& Binding) noexcept
{
	if (!StandaloneMapWorker || !Binding.IsBound())
	{
		return false;
	}
	const auto* Weapon = ID_to_entity(Binding.WeaponId);
	if (!Weapon || Weapon->ID_Parent != Binding.Shooter.ObjectId ||
		(WorkerActorIds.contains(Binding.Shooter.ObjectId) && !WorkerIpcSurvivors.HasBody(Binding.Shooter)))
	{
		return false;
	}
	xrCriticalSectionGuard Guard(WorkerEventLock);
	return WorkerEvents.Birth(Binding.Shooter.ObjectId, u64(-1)) == Binding.Shooter.Generation &&
		WorkerEvents.Birth(Binding.WeaponId, u64(-1)) == Binding.WeaponBirth;
}

bool xrServer::WorkerSurvivors::HasBody(Multiplayer::EntityRef Body) const noexcept
{
	return std::ranges::any_of(Residents, [&](const Resident& Entry) {
		return Entry.Body.Id == Body.ObjectId && Entry.Body.Birth == Body.Generation && Entry.Subject.Life == Body.LifeId;
	});
}

bool xrServer::WorkerSurvivors::Restore(const Multiplayer::Coop::WorkerCommand& Command, xr_span<const u8> Payload) noexcept
{
	const auto Snapshot = Multiplayer::DecodeSurvivorSnapshot(Payload);
	if (!Snapshot ||
		std::ranges::find(Residents, Command.Subject, &Resident::Subject) != Residents.end() ||
		!pSettings->line_exist("mp_actor", "class"))
	{
		return false;
	}

	Fvector Position;
	SRotation Orientation;
	// A committed destination uses its arrival even if the snapshot came from another map.
	if (!Command.Arrival && Snapshot->Pose)
	{
		const auto& Pose = *Snapshot->Pose;
		Position.set(Pose.X, Pose.Y, Pose.Z);
		Orientation = SRotation(Pose.Yaw, Pose.Pitch, Pose.Roll);
		if (!_valid(Position) || !valid_pos(Position))
		{
			return false;
		}
	}
	else
	{
		const auto* Grid = ai().get_level_graph();
		const u32 Node = Command.Arrival ? Command.Arrival - 1 : 0;
		if (!Grid || !Grid->valid_vertex_id(Node))
		{
			return false;
		}
		Position = Grid->vertex_position(Node);
		Position.y += .25f;
	}

	auto* Record = Server.entity_Create("mp_actor");
	auto* Actor = Record ? smart_cast<CSE_ALifeCreatureActor*>(Record) : nullptr;
	if (!Actor)
	{
		if (Record)
		{
			F_entity_Destroy(Record);
		}
		return false;
	}

	Actor->m_gameType.m_GameType.assign(static_cast<u16>(Server.game->Type()));
	Actor->o_Position = Position;
	Actor->o_Angle.set(0.f, Orientation.yaw, 0.f);
	Actor->o_torso = Orientation;
	Actor->set_health(1.f);
	if (!Server.RegisterWorkerActor(*Actor))
	{
		F_entity_Destroy(Record);
		return false;
	}
	const u16 Id = Actor->ID;
	xr_scope_exit RemoveFailedActor([&] {
		Server.Perform_destroy(Record, net_flags(true, true));
		CHECK_OR_EXIT(Server.ReconcileWorkerObjects(), "Failed to clean up a rejected IPC survivor");
	});

	const auto Life = Server.WorkerCombatantAt(Id, u64(-1));
	if (!Life || Life->Birth > std::numeric_limits<u32>::max() || !Server.ReconcileWorkerObjects() || !Server.RestoreWorkerSurvivor(*Life, Payload))
	{
		return false;
	}
	if (!Command.Transfer && strstr(Core.Params, "-coop_map_worker_transfer_probe") &&
		!Server.MutateWorkerTransferProbe(*Life))
	{
		return false;
	}

	Residents.push_back({Command.Subject, Command.Lease, *Life});
	RemoveFailedActor.release();
	Msg("COOP-003 worker survivor restored: map=%u profile=%llu life=%u lease=%llu body=%u clients=%u",
		Command.Lease.Worker.Map, static_cast<unsigned long long>(Command.Subject.Profile), Command.Subject.Life,
		static_cast<unsigned long long>(Command.Lease.Generation), static_cast<unsigned>(Id), Server.GetClientsCount());
	return true;
}

void xrServer::WorkerSurvivors::PublishTick(u64 Completed) noexcept
{
	Tick = static_cast<u32>(Completed);
	for (auto& Entry : Residents)
	{
		CSE_ALifeCreatureActor* Record = nullptr;
		auto* Actor = Server.FindLiveWorkerSurvivor(Entry.Body, Record);
		Entry.PortalEntry.Observe(Actor != nullptr, Actor ? CLevelChanger::WorkerContact(*Actor) : Multiplayer::Coop::PortalContact{});
	}
}

std::optional<Multiplayer::Coop::PortalName> xrServer::WorkerSurvivors::TakePortalEntry(
	const Multiplayer::Coop::Ipc::GameplayAddress& Address) noexcept
{
	const auto Entry = std::ranges::find(Residents, Address.Subject, &Resident::Subject);
	if (Entry == Residents.end() || Entry->Lease != Address.Lease ||
		Entry->Body.Id != Address.Body.ObjectId || Entry->Body.Birth != Address.Body.Generation)
	{
		return {};
	}
	return Entry->PortalEntry.Take();
}

bool xrServer::WorkerSurvivors::CanFence(const Multiplayer::Coop::WorkerCommand& Command) noexcept
{
	const auto Entry = std::ranges::find(Residents, Command.Subject, &Resident::Subject);
	CSE_ALifeCreatureActor* Record = nullptr;
	return Entry != Residents.end() && Entry->Lease == Command.Lease && Server.FindLiveWorkerSurvivor(Entry->Body, Record);
}

std::optional<Multiplayer::Coop::Ipc::SnapshotPayload> xrServer::WorkerSurvivors::CaptureAndRemove(
	const Multiplayer::Coop::WorkerCommand& Command) noexcept
{
	const auto Resident = std::ranges::find(Residents, Command.Subject, &Resident::Subject);
	if (Resident == Residents.end() || Resident->Lease != Command.Lease)
	{
		return {};
	}
	auto Bytes = Server.CaptureWorkerSurvivor(Resident->Body);
	const auto* Record = Server.ID_to_entity(Resident->Body.Id);
	if (!Record || !Bytes || Bytes->size() > Multiplayer::Coop::Ipc::MaxSnapshotPayload)
	{
		return {};
	}
	const auto InventoryIds = Record->children;
	if (!Server.RemoveWorkerActor(Resident->Body) || !Server.ReconcileWorkerObjects())
	{
		return {};
	}
	const auto Exists = [&](u16 Id) { return Server.ID_to_entity(Id) || Level().Objects.net_Find(Id); };
	if (Exists(Resident->Body.Id) || std::ranges::any_of(InventoryIds, Exists))
	{
		return {};
	}
	Residents.erase(Resident);
	return Bytes;
}

std::optional<Multiplayer::EntityRef> xrServer::WorkerSurvivors::BodyFor(const Multiplayer::Coop::WorkerCommand& Command) noexcept
{
	const auto Resident = std::ranges::find(Residents, Command.Subject, &Resident::Subject);
	if (Resident == Residents.end() || Resident->Lease != Command.Lease)
	{
		return {};
	}
	return Resident->Address().Body;
}

bool xrServer::WorkerSurvivors::ApplyGameplay(const Multiplayer::Coop::Ipc::GameplayRequest& Request,
	Multiplayer::Coop::Ipc::GameplayReply& Reply) noexcept
{
	using namespace Multiplayer::Coop::Ipc;
	const auto& Address = Request.Address;
	const auto Resident = std::ranges::find(Residents, Address.Subject, &Resident::Subject);
	if (Resident == Residents.end() || Resident->Lease != Address.Lease ||
		Resident->Body.Id != Address.Body.ObjectId || Resident->Body.Birth != Address.Body.Generation)
	{
		return false;
	}
	CSE_ALifeCreatureActor* Record = nullptr;
	auto* Actor = Server.FindWorkerSurvivor(Resident->Body, Record);
	if (!Actor)
	{
		return false;
	}
	switch (Address.Operation)
	{
	case GameplayOperation::BindInput:
	{
		const auto* Authority = Server.WorkerTickAuthority();
		if (!Authority || !Actor->BindWorkerInput(Address.ConnectionEpoch))
		{
			return false;
		}
		if (!Resident->Firearm || Resident->Firearm->Epoch() != Address.ConnectionEpoch)
		{
			ReleaseFirearm(*Resident);
			constexpr auto ActionLifetime = std::chrono::seconds{1} / Multiplayer::FixedStepClock::Period;
			Resident->Firearm = xr_make_unique<Multiplayer::Coop::WorkerPlayerFirearm>(*Authority, Resident->Address(),
				Address.ConnectionEpoch, static_cast<u32>(ActionLifetime));
		}
		return true;
	}
	case GameplayOperation::SubmitInput:
		if (!Resident->Firearm || !Actor->StageWorkerInput(Address.ConnectionEpoch, Request.Input))
		{
			return false;
		}
		(void)Resident->Firearm->StageInput({Resident->Address(), Address.ConnectionEpoch, Request.Input});
		return true;
	case GameplayOperation::ReadActor:
		Reply.Snapshot = Actor->SampleWorkerActor(Tick);
		return true;
	}
	return false;
}

Multiplayer::Coop::WorkerPlayerFirearm* xrServer::WorkerSurvivors::FirearmFor(const Multiplayer::Coop::Ipc::MapActor& Actor) noexcept
{
	const auto Entry = std::ranges::find(Residents, Actor, &Resident::Address);
	return Entry == Residents.end() ? nullptr : Entry->Firearm.get();
}

void xrServer::WorkerSurvivors::StageAction(const Multiplayer::Coop::Ipc::MapActionInput& Input) noexcept
{
	if (auto* Firearm = FirearmFor(Input.Actor))
	{
		(void)Firearm->StageAction(Input);
	}
}

std::optional<Multiplayer::Coop::ActionResultSubmission> xrServer::WorkerSurvivors::PeekActionResult(
	const Multiplayer::Coop::Ipc::MapActor& Actor, u32 Epoch) noexcept
{
	const auto* Firearm = FirearmFor(Actor);
	return Firearm ? Firearm->PeekSubmission(Epoch) : std::nullopt;
}

void xrServer::WorkerSurvivors::ConfirmActionResult(const Multiplayer::Coop::Ipc::MapActor& Actor,
	const Multiplayer::Coop::ActionResultSubmission& Receipt) noexcept
{
	if (auto* Firearm = FirearmFor(Actor))
	{
		(void)Firearm->ConfirmSubmission(Receipt);
	}
}

std::optional<xrServer::WorkerSurvivors::EquippedFirearm> xrServer::WorkerSurvivors::FindEquippedFirearm(const Resident& Entry) noexcept
{
	CSE_ALifeCreatureActor* Record = nullptr;
	auto* Shooter = Server.FindLiveWorkerSurvivor(Entry.Body, Record);
	auto* Item = Shooter ? Shooter->inventory().ActiveItem() : nullptr;
	auto* Weapon = Item ? Item->cast_weapon_magazined() : nullptr;
	if (!Weapon)
	{
		return {};
	}
	const auto Life = Server.WorkerCombatantAt(Weapon->ID(), u64(-1));
	if (!Life)
	{
		return {};
	}
	const Multiplayer::Coop::WorkerFirearmBinding Binding{Entry.Address().Body, Life->Id, Life->Birth};
	if (!Server.IsWorkerFirearmBindingCurrent(Binding))
	{
		return {};
	}
	return EquippedFirearm{Binding, *Shooter, *Weapon};
}

void xrServer::WorkerSurvivors::ReleaseFirearm(Resident& Entry) noexcept
{
	if (!Entry.Firearm)
	{
		return;
	}
	const auto Binding = Entry.Firearm->WeaponBinding();
	Entry.Firearm->ForgetWeapon();
	if (!Binding || Server.WorkerCombatantAt(Binding->WeaponId, u64(-1)) !=
		Multiplayer::WorkerCombatant{Binding->WeaponId, Binding->WeaponBirth})
	{
		return;
	}
	auto* Object = Level().Objects.net_Find(Binding->WeaponId);
	auto* GameObject = Object ? Object->cast_game_object() : nullptr;
	if (auto* Weapon = GameObject ? GameObject->cast_weapon_magazined() : nullptr)
	{
		Weapon->ReleaseWorkerFirearm(*Binding);
	}
}

void xrServer::WorkerSurvivors::CaptureFirearmPoses(u64 Tick) noexcept
{
	for (auto& Entry : Residents)
	{
		if (!Entry.Firearm)
		{
			continue;
		}
		const auto Equipped = FindEquippedFirearm(Entry);
		if (!Equipped || Entry.Firearm->WeaponBinding() != Equipped->Binding)
		{
			ReleaseFirearm(Entry);
		}
		if (!Equipped)
		{
			continue;
		}
		if (!Equipped->Weapon.BindWorkerFirearm(Equipped->Binding))
		{
			ReleaseFirearm(Entry);
			continue;
		}
		if (!Entry.Firearm->BindWeapon(Equipped->Binding, Equipped->Weapon))
		{
			Equipped->Weapon.ReleaseWorkerFirearm(Equipped->Binding);
			continue;
		}
		Fvector Origin, Direction;
		if (Equipped->Shooter.SampleWorkerMuzzle(Equipped->Weapon, Origin, Direction))
		{
			(void)Entry.Firearm->CapturePose({Tick, Equipped->Binding,
				{Origin.x, Origin.y, Origin.z}, {Direction.x, Direction.y, Direction.z}});
		}
	}
}

void xrServer::WorkerSurvivors::RunWeapons() noexcept
{
	for (auto& Entry : Residents)
	{
		if (!Entry.Firearm)
		{
			continue;
		}
		const auto Equipped = FindEquippedFirearm(Entry);
		const auto Current = Equipped ? std::optional{Equipped->Binding} : std::nullopt;
		if (Entry.Firearm->WeaponBinding() != Current)
		{
			ReleaseFirearm(Entry);
		}
		Entry.Firearm->RunWeapons(Current);
	}
}

