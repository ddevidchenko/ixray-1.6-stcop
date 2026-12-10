#include "StdAfx.h"
#include "Level.h"

#ifdef XR_MP_BUILD
#include "GamePersistent.h"
#include "ui/UILoadingScreen.h"
#include "Actor.h"
#include "CharacterPhysicsSupport.h"
#include "PHMovementControl.h"
#include "ai_space.h"
#include "ai/monsters/MonsterViewEffect.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include "../xrEngine/x_ray.h"
#include "../xrPhysics/phvalide.h"

#include <SDL3/SDL_timer.h>

#include <algorithm>
#include <cmath>
#include <cstring>

using namespace Multiplayer;

namespace
{
bool ValidCoopPose(const Wire::PublicCombatantState& State) noexcept
{
	Fvector Position;
	Position.set(State.Position[0], State.Position[1], State.Position[2]);
	return State.Body.IsAssigned() && State.BodyProfileId != 0 &&
		_valid(Position) && valid_pos(Position) &&
		std::ranges::all_of(State.Velocity, [](f32 Value) { return std::isfinite(Value); }) &&
		State.AimPitch >= -16384 && State.AimPitch <= 16384 &&
		(State.Stance == Wire::SnapshotStance::Standing || State.Stance == Wire::SnapshotStance::Crouched);
}
}

CoopLanClient::CoopLanClient(CLevel& Level) noexcept : Level(&Level), Session(*this), Presentation(*this)
{
}

CoopLanClient::~CoopLanClient()
{
	Close();
}

bool CoopLanClient::Start(const Coop::RenderedCoopJoin& Join) noexcept
{
	StalkerProbe = std::strstr(Core.Params, "-coop_rendered_stalker_probe") != nullptr;
	MutantProbe = std::strstr(Core.Params, "-coop_rendered_mutant_probe") != nullptr;
	Probe = StalkerProbe || MutantProbe || std::strstr(Core.Params, "-coop_rendered_lan_probe") != nullptr;
	if (!Transport.Open(Join.IPv4, Join.Port) || !Session.Start(Join.Key, SDL_GetTicks(), Join.Content))
	{
		return false;
	}
	QueueLoading();
	return true;
}

bool CoopLanClient::Tick() noexcept
{
	const auto Now = SDL_GetTicks();
	if (!Session.PumpOutput(*this, Now) ||
		!Transport.Poll([](void* Context, xr_span<const u8> Packet) noexcept {
			auto& Client = *static_cast<CoopLanClient*>(Context);
			return Client.Session.Receive(Packet, SDL_GetTicks());
		}, this))
	{
		const auto Rejection = Session.Rejection();
		if (Rejection == Wire::AdmissionRejectReason::IncompatibleContent)
		{
			Msg("! Co-op join rejected. Use the same content pack and content ID as the host.");
		}
		else if (Rejection == Wire::AdmissionRejectReason::IncompatibleRules)
		{
			Msg("! Co-op join rejected. Check that the host supports this co-op admission version.");
		}
		return false;
	}
	if (Session.HasPendingMap() && !IsLoading())
	{
		QueueLoading();
		return true;
	}
	constexpr u64 InputIntervalMs = 25;
	if (Session.State() == Coop::RenderedCoopState::Active && !Device.Paused() && Now - LastInputAt >= InputIntervalMs)
	{
		LastInputAt = Now;
		if (const auto Input = Level->CaptureCoopActorInput(*Session.CatchUpState(), Device.dwFrame))
		{
			return Session.SendInput(*this, *Input);
		}
	}
	return true;
}

std::optional<f32> CoopLanClient::HealthFor(EntityRef Body) const noexcept
{
	return Body == OwnBody ? Session.OwnHealth() : std::nullopt;
}

std::optional<Coop::SurvivorConditions> CoopLanClient::ConditionsFor(EntityRef Body) const noexcept
{
	return Body == OwnBody ? Session.OwnConditions() : std::nullopt;
}

std::optional<Coop::SurvivorEquipment> CoopLanClient::EquipmentFor(EntityRef Body) const noexcept
{
	return Body == OwnBody ? Session.OwnEquipment() : std::nullopt;
}

const Coop::OwnerInventoryRevision* CoopLanClient::InventoryFor(EntityRef Body) const noexcept
{
	return Body == OwnBody ? Session.OwnInventory() : nullptr;
}

bool CoopLanClient::OpenMap(const Coop::LanMapAssignment& Assignment) noexcept
{
	if (MountedBefore)
	{
		// The loading queue runs outside the old level and the render worker.
		pApp->DestroyGameLevel();
		GamePersistent().ReleaseLevelPresentation();
		Level = static_cast<CLevel*>(pApp->CreateGameLevel());
		if (!Level)
		{
			return false;
		}
		Level->CoopLanStartup = true;
	}
	const xr_string Name(Assignment.MapName.data(), static_cast<u32>(Assignment.MapName.size()));
	const xr_string Version(Assignment.MapVersion.data(), static_cast<u32>(Assignment.MapVersion.size()));
	if (!pSettings->line_exist("mp_actor", "class") ||
		Level->OpenClientMap({Name.c_str(), Version.c_str()}, {}) != ClientMapOpenResult::Opened)
	{
		ai().StopArenaNavigation();
		return false;
	}
	if (!Level->PrepareClientMapRendering() || !Level->AttachClientMapPresentation(false))
	{
		CloseMap();
		return false;
	}
	OwnBody = Assignment.Body;
	Identity = Assignment.Peer();
	const auto Lease = Assignment.Grant.Lease;
	MountedBefore = true;
	Profile = Assignment.Grant.Survivor.Profile;
	Msg("COOP-003 rendered LAN phase=loaded map=%s version=%s profile=%llu epoch=%u body=%u generation=%u lease=%llu world=%llu world_epoch=%u worker=%u incarnation=%llu",
		Name.c_str(), Version.c_str(), static_cast<unsigned long long>(Profile), Identity.ConnectionEpoch,
		static_cast<unsigned>(OwnBody.ObjectId), OwnBody.Generation, static_cast<unsigned long long>(Lease.Generation),
		static_cast<unsigned long long>(Identity.ServerSession), Identity.WorldEpoch, Lease.Worker.Map,
		static_cast<unsigned long long>(Lease.Worker.Incarnation));
	return true;
}

void CoopLanClient::CloseMap() noexcept
{
	Npcs.Reset();
	Presentation.Clear();
	if (Level && Level->CloseClientMap())
	{
		ai().StopArenaNavigation();
	}
	LastInputAt = 0;
	Rendered = false;
}

bool CoopLanClient::CanPresent(const Wire::CombatantSnapshot& Snapshot, bool Existing) noexcept
{
	const auto& State = Wire::GetPublicCombatantState(Snapshot);
	if (!Level || !ValidCoopPose(State))
	{
		return false;
	}
	if (!std::holds_alternative<Wire::HumanCombatantSnapshot>(Snapshot))
	{
		return Npcs.CanPresent(Snapshot);
	}
	return State.BodyProfileId == Coop::CoopSurvivorBodyProfile && Coop::IsCoopSurvivorProfile(State.Participant.Value) &&
		(!Existing || Level->FindCoopReplica(State.Body));
}

bool CoopLanClient::SpawnPresentation(const Wire::CombatantSnapshot& Snapshot) noexcept
{
	const auto* Human = std::get_if<Wire::HumanCombatantSnapshot>(&Snapshot);
	if (!Human)
	{
		return Npcs.Spawn(Snapshot);
	}
	const auto& State = Human->State;
	auto* Record = F_entity_Create("mp_actor");
	if (!Record)
	{
		return false;
	}
	const xr_scope_exit ReleaseRecord([&] { F_entity_Destroy(Record); });
	auto* Actor = smart_cast<CSE_ALifeCreatureActor*>(Record);
	if (!Actor)
	{
		return false;
	}
	Actor->ID = State.Body.ObjectId;
	Actor->ID_Parent = u16(-1);
	Actor->s_RP = 0xfe; // The worker supplies the authoritative position.
	Actor->o_Position.set(State.Position[0], State.Position[1], State.Position[2]);
	Actor->o_Angle.set(0.f, 0.f, 0.f);
	Actor->o_torso = SRotation{};
	Actor->set_health(1.f);
	if (!Level->SpawnCoopActorReplica(*Actor, State.Body))
	{
		return false;
	}
	if (!Level->ApplyCoopActorPose(State))
	{
		(void)Level->RemoveCoopActorReplica(State.Body);
		Level->Objects.FlushDestroyedObjects();
		return false;
	}
	if (MutantProbe)
	{
		const auto* Replica = Level->FindCoopReplica(State.Body);
		if (Replica && Replica->Name()[0])
		{
			const auto SpecificCharacter = Replica->CharacterInfo().GetSpecificCharacterId();
			const auto* ReplacementName = Record->name_replace();
			const bool HasCharacter = Replica->character_physics_support()->movement()->CharacterExist();
			Msg("COOP-005a survivor replica owner=%llu body=%u generation=%u profile=%s legacy_name=%u physics=%u",
				static_cast<unsigned long long>(Profile), static_cast<unsigned>(State.Body.ObjectId), State.Body.Generation,
				SpecificCharacter.c_str(), static_cast<unsigned>(ReplacementName != nullptr), static_cast<unsigned>(HasCharacter));
		}
	}
	return true;
}

bool CoopLanClient::ApplyPresentation(const Wire::CombatantSnapshot& Snapshot) noexcept
{
	const auto* Human = std::get_if<Wire::HumanCombatantSnapshot>(&Snapshot);
	return Human ? Level->ApplyCoopActorPose(Human->State) : Npcs.Apply(Snapshot);
}

bool CoopLanClient::RetirePresentation(EntityRef Body, Coop::CoopReplicaKind Kind) noexcept
{
	if (Kind != Coop::CoopReplicaKind::Survivor)
	{
		Npcs.Retire(Body);
		return true;
	}
	if (!Level->RemoveCoopActorReplica(Body))
	{
		return false;
	}
	Level->Objects.FlushDestroyedObjects();
	return true;
}

bool CoopLanClient::Spawn(const Wire::CombatantSnapshot& Snapshot) noexcept
{
	if (!Presentation.Spawn(Snapshot))
	{
		return false;
	}
	if (Probe && Session.State() == Coop::RenderedCoopState::Active)
	{
		const auto Body = Wire::GetPublicCombatantState(Snapshot).Body;
		Msg("COOP-003 rendered LAN phase=spawn owner=%llu epoch=%u body=%u generation=%u",
			static_cast<unsigned long long>(Profile), Identity.ConnectionEpoch, static_cast<unsigned>(Body.ObjectId), Body.Generation);
		xrLogger::FlushLog();
	}
	return true;
}

bool CoopLanClient::Retire(EntityRef Body) noexcept
{
	if (!Presentation.Retire(Body))
	{
		return false;
	}
	if (Probe && Session.State() == Coop::RenderedCoopState::Active)
	{
		Msg("COOP-003 rendered LAN phase=retire owner=%llu epoch=%u body=%u generation=%u",
			static_cast<unsigned long long>(Profile), Identity.ConnectionEpoch, static_cast<unsigned>(Body.ObjectId), Body.Generation);
		xrLogger::FlushLog();
	}
	return true;
}

bool CoopLanClient::ApplyRoster(xr_span<const Wire::CombatantSnapshot> Records, bool Initial) noexcept
{
	if (!Presentation.ApplyRoster(Records, Initial))
	{
		return false;
	}

	if (Initial)
	{
		for (const auto& Record : Records)
		{
			const auto& State = Wire::GetPublicCombatantState(Record);
			Msg("COOP-003 rendered LAN phase=baseline-body owner=%llu body=%u generation=%u x=%.3f z=%.3f",
				static_cast<unsigned long long>(Profile), static_cast<unsigned>(State.Body.ObjectId),
				State.Body.Generation, State.Position[0], State.Position[2]);
			const auto* Stalker = std::get_if<Wire::StalkerCombatantSnapshot>(&Record);
			const auto* Mutant = std::get_if<Wire::MutantCombatantSnapshot>(&Record);
			if ((StalkerProbe && Stalker) || (MutantProbe && Mutant))
			{
				const bool Dead = Stalker ? Stalker->IsDead() : Mutant->IsDead();
				Msg("COOP-005a %s baseline owner=%llu epoch=%u body=%u generation=%u life=%u dead=%u", Stalker ? "stalker" : "mutant",
					static_cast<unsigned long long>(Profile), Identity.ConnectionEpoch, static_cast<unsigned>(State.Body.ObjectId),
					State.Body.Generation, State.Body.LifeId, static_cast<unsigned>(Dead));
			}
		}
	}
	return true;
}

bool CoopLanClient::ApplyPose(const Wire::SnapshotBatchHeader& Header, const Wire::CombatantSnapshot& Snapshot) noexcept
{
	if (!Presentation.ApplyPose(Snapshot))
	{
		return false;
	}
	const auto& State = Wire::GetPublicCombatantState(Snapshot);
	if ((StalkerProbe && std::holds_alternative<Wire::StalkerCombatantSnapshot>(Snapshot)) ||
		(MutantProbe && std::holds_alternative<Wire::MutantCombatantSnapshot>(Snapshot)))
	{
		Npcs.ProbeDraw(Snapshot, Profile, Identity.ConnectionEpoch, Header.ServerTick);
	}
	if (Probe && Presentation.NoteMovement(State.Body, State.Position))
	{
		Msg("COOP-003 rendered LAN phase=motion owner=%llu body=%u generation=%u tick=%u",
			static_cast<unsigned long long>(Profile), static_cast<unsigned>(State.Body.ObjectId), State.Body.Generation, Header.ServerTick);
		xrLogger::FlushLog();
	}
	return true;
}

bool CoopLanClient::EnableControls(Coop::ActorAssignment Assignment, JoinBarrier Barrier, const ClientCatchUp& CatchUp) noexcept
{
	if (!Level->SelectCoopActor(Assignment, Barrier.BaselineId) || !Level->BindCoopActor(Assignment, Barrier, CatchUp))
	{
		return false;
	}
	Msg("COOP-003 rendered LAN phase=ready profile=%llu epoch=%u body=%u generation=%u baseline=%u barrier=%u tick=%u",
		static_cast<unsigned long long>(Profile), Identity.ConnectionEpoch, static_cast<unsigned>(OwnBody.ObjectId),
		OwnBody.Generation, Barrier.BaselineId, Barrier.BarrierId, Barrier.SnapshotTick);
	xrLogger::FlushLog();
	return true;
}

void CoopLanClient::PresentViewCues(EntityRef Body, const Coop::ViewCues& Cues) noexcept
{
	auto* Viewer = Level->FindCoopReplica(Body);
	if (!Viewer || Level->CurrentViewEntity() != Viewer)
	{
		return;
	}
	for (const auto& Cue : Cues.View())
	{
		if (const auto Effect = MonsterViewEffect::Find(Cue.Effector))
		{
			Effect->Play(*Viewer, Cue.Scale);
		}
	}
}

ReliableSendAttempt CoopLanClient::SendControl(xr_span<const u8> Packet) noexcept
{
	return Transport.Send(Packet, true);
}

ReliableSendAttempt CoopLanClient::SendCommand(xr_span<const u8> Packet) noexcept
{
	return Transport.Send(Packet, false);
}

void CoopLanClient::NoteRendered() noexcept
{
	if (!Rendered && Session.State() == Coop::RenderedCoopState::Active)
	{
		Rendered = true;
		Msg("COOP-003 rendered LAN phase=presenting profile=%llu", static_cast<unsigned long long>(Profile));
		xrLogger::FlushLog();
	}
}

void CoopLanClient::QueueLoading()
{
	Loading = LoadState::Queued;
	g_loading_events.emplace_back(this, &CoopLanClient::PollLoading);
}

bool CoopLanClient::PollLoading()
{
	// Let the pending engine event end the session before mounting another map.
	if (g_pEventManager->Event.Peek("KERNEL:disconnect") || g_pEventManager->Event.Peek("KERNEL:quit"))
	{
		FinishLoading();
		return true;
	}
	if (Loading == LoadState::Queued)
	{
		if (MountedBefore)
		{
			pApp->SetLoadingScreen(new UILoadingScreen());
		}
		pApp->LoadBegin();
		Loading = LoadState::Started;
	}
	if (Tick() && (!Session.HasPendingMap() || Session.LoadPendingMap(SDL_GetTicks())))
	{
		if (!Session.HasMap())
		{
			return false;
		}
		FinishLoading();
		return true;
	}
	Msg("! COOP-003 rendered LAN phase=load-failed");
	// The loading queue removes this callback after it returns.
	FinishLoading();
	Close();
	g_pEventManager->Event.Defer("KERNEL:disconnect");
	return true;
}

void CoopLanClient::FinishLoading()
{
	if (Loading == LoadState::Started)
	{
		pApp->LoadEnd();
	}
	Loading = LoadState::Idle;
	pApp->DestroyLoadingScreen();
}

void CoopLanClient::DetachLevel(CLevel& OldLevel) noexcept
{
	if (Level == &OldLevel)
	{
		CloseMap();
		Level = nullptr;
	}
}

void CoopLanClient::Close() noexcept
{
	if (IsLoading())
	{
		g_loading_events.remove(LOADING_EVENT(this, &CoopLanClient::PollLoading));
		FinishLoading();
	}
	Transport.Close();
	Session.Close();
}

bool CLevel::StartCoopLanClient(const char* Options)
{
	CoopLanStartup = true;
	auto& Client = GamePersistent().CoopClient;
	const auto Join = Coop::ParseRenderedCoopJoin(Options);
	if (Join && !Client)
	{
		Client = xr_make_unique<CoopLanClient>(*this);
		if (Client->Start(*Join))
		{
			return true;
		}
		Client.reset();
	}
	Msg("! COOP-003 rendered LAN phase=connect-failed");
	pApp->DestroyLoadingScreen();
	g_pEventManager->Event.Defer("KERNEL:disconnect");
	return false;
}

std::optional<f32> CLevel::CoopHudHealth(EntityRef Body) const noexcept
{
	if (CoopLanStartup && GamePersistent().CoopClient)
	{
		return GamePersistent().CoopClient->HealthFor(Body);
	}
	return {};
}

std::optional<Coop::SurvivorConditions> CLevel::CoopHudConditions(EntityRef Body) const noexcept
{
	if (CoopLanStartup && GamePersistent().CoopClient)
	{
		return GamePersistent().CoopClient->ConditionsFor(Body);
	}
	return {};
}

std::optional<Coop::SurvivorEquipment> CLevel::CoopHudEquipment(EntityRef Body) const noexcept
{
	if (CoopLanStartup && GamePersistent().CoopClient)
	{
		return GamePersistent().CoopClient->EquipmentFor(Body);
	}
	return {};
}

const Coop::OwnerInventoryRevision* CLevel::CoopInventoryFor(EntityRef Body) const noexcept
{
	const auto& Client = GamePersistent().CoopClient;
	return CoopLanStartup && Client ? Client->InventoryFor(Body) : nullptr;
}

void CLevel::FrameCoopLanClient()
{
	const auto& Client = GamePersistent().CoopClient;
	if (!Client || !Client->Tick())
	{
		Msg("COOP-003 rendered LAN phase=disconnected");
		g_pEventManager->Event.Defer("KERNEL:disconnect");
		return;
	}
	if (!Client->IsLoading())
	{
		psDeviceFlags.set(rsDisableObjectsAsCrows, true);
		UpdateLiveObjects();
	}
}

void CLevel::DetachCoopLanClient()
{
	if (CoopLanStartup && g_pGamePersistent)
	{
		if (const auto& Client = GamePersistent().CoopClient)
		{
			Client->DetachLevel(*this);
		}
	}
}
#endif
