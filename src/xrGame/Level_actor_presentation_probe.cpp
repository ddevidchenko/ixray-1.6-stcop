#include "StdAfx.h"
#include "Level.h"
#include "Actor.h"
#include "CharacterPhysicsSupport.h"
#include "ai_space.h"
#include "level_graph.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include "../xrEngine/x_ray.h"
#include "../xrEngine/XR_IOConsole.h"
#include "../xrEngine/xr_input.h"
#include "../xrEngine/xr_level_controller.h"
#include "../xrNetServer/Multiplayer/CombatantSnapshot.h"

bool CLevel::RunActorPresentationProbe()
{
	using namespace Multiplayer;
	using namespace Multiplayer::Coop;
	const xr_string_view Map = m_caClientOptions.c_str();
	const auto Finish = [&](const char* Phase) {
		(void)CloseClientMap();
		Msg("COOP-003 actor presentation: map=%s phase=%s", m_caClientOptions.c_str(), Phase);
		xrLogger::FlushLog();
		pApp->LoadEnd();
		Console->Execute("quit");
		return true;
	};
	if (Map.empty() || Map.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") != xr_string_view::npos ||
		OpenClientMap({m_caClientOptions.c_str(), "1.0"}, {}) != ClientMapOpenResult::Opened ||
		!PrepareClientMapRendering() || !AttachClientMapPresentation(false) || !pSettings->line_exist("mp_actor", "class"))
	{
		return Finish("failed");
	}
	const auto* Grid = ai().get_level_graph();
	if (!Grid || !Grid->valid_vertex_id(2))
	{
		return Finish("failed");
	}

	constexpr ActorAssignment Assignment{{42, 1, 3}, {{0, 1}, 1}, {11, 5, 1}};
	constexpr EntityRef OtherBody{12, 6, 1};
	constexpr BaselineBoundary Baseline{1, 8, 0};
	constexpr JoinBarrier Barrier{1, 2, 9, 0};
	ClientCatchUp CatchUp(Assignment.Peer, Baseline);
	const auto PositionAt = [&](u32 Node) {
		Fvector Position = Grid->vertex_position(Node);
		Position.y += .25f;
		return Position;
	};
	const auto Stage = [&](EntityRef Body, Fvector Position) {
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
		Actor->ID = Body.ObjectId;
		Actor->ID_Parent = u16(-1);
		Actor->s_RP = 0xfe; // Use the fixture's navigation position.
		Actor->o_Position = Position;
		Actor->o_Angle.set(0.f, 0.f, 0.f);
		Actor->o_torso = SRotation{};
		Actor->set_health(1.f);
		return SpawnCoopActorReplica(*Actor, Body);
	};
	if (!SelectCoopActor(Assignment, Baseline.BaselineId) ||
		!CatchUp.ApplyBaseline(Assignment.Peer, Baseline, [&]() noexcept {
			if (!Stage(Assignment.Body, PositionAt(0)))
			{
				return false;
			}
			if (Stage(OtherBody, PositionAt(1)))
			{
				return true;
			}
			(void)RemoveCoopActorReplica(Assignment.Body);
			Objects.FlushDestroyedObjects();
			return false;
		}) ||
		!CatchUp.DeclareBarrier(Assignment.Peer, Barrier) ||
		BindCoopActor(Assignment, Barrier, CatchUp) || CaptureCoopActorInput(CatchUp, 9) ||
		CurrentEntity() || CurrentViewEntity() || CurrentControlEntity() || pInput->CurrentIR() == &CoopInput)
	{
		return Finish("failed");
	}
	const auto IsPresentationOnly = [](CActor* Actor) {
		return Actor && Actor->Visual() && Actor->getVisible() && !Actor->Local() && !Actor->net_Relevant() &&
			!Actor->character_physics_support()->movement()->CharacterExist();
	};
	auto* First = FindCoopReplica(Assignment.Body);
	auto* Second = FindCoopReplica(OtherBody);
	if (!IsPresentationOnly(First) || !IsPresentationOnly(Second) || First == Second)
	{
		return Finish("failed");
	}
	Msg("COOP-003 actor presentation: map=%s phase=staged first=%u second=%u", m_caClientOptions.c_str(),
		static_cast<unsigned>(First->ID()), static_cast<unsigned>(Second->ID()));

	const Fvector Source = First->Position();
	const Fvector OtherPosition = Second->Position();
	const auto Pose = [](EntityRef Body, Fvector Position) {
		Wire::PublicCombatantState State{};
		State.Body = Body;
		State.Position = {Position.x, Position.y, Position.z};
		State.Stance = Wire::SnapshotStance::Standing;
		return State;
	};
	if (!CatchUp.CompleteBarrier(Assignment.Peer, Barrier, 1, [&]() noexcept {
			return ApplyCoopActorPose(Pose(Assignment.Body, Source)) && ApplyCoopActorPose(Pose(OtherBody, OtherPosition));
		}) ||
		!BindCoopActor(Assignment, Barrier, CatchUp) || CurrentViewEntity() != First || CurrentControlEntity() ||
		pInput->CurrentIR() != &CoopInput)
	{
		return Finish("failed");
	}
	Msg("COOP-003 actor presentation: map=%s phase=bound body=%u", m_caClientOptions.c_str(), static_cast<unsigned>(First->ID()));
	const int Forward = get_action_dik(kFWD);
	if (Forward <= 0 || Forward >= SDL_SCANCODE_COUNT)
	{
		return Finish("failed");
	}
	pInput->CurrentIR()->IR_OnKeyboardPress(Forward);
	const auto Input = CaptureCoopActorInput(CatchUp, 10);
	pInput->CurrentIR()->IR_OnKeyboardRelease(Forward);
	const auto Neutral = CaptureCoopActorInput(CatchUp, 11);
	Objects.Update(true);
	const auto Destination = PositionAt(2);
	if (!Input || Input->Assignment != Assignment || Input->Command.Sequence != 0 || Input->Command.Forward != 127 ||
		!Neutral || Neutral->Command.Sequence != 1 || Neutral->Command.Forward != 0 ||
		!First->Position().similar(Source) || !Second->Position().similar(OtherPosition) ||
		Destination.similar(Source) || !ApplyCoopActorPose(Pose(Assignment.Body, Destination)) ||
		!First->Position().similar(Destination) || !Second->Position().similar(OtherPosition))
	{
		return Finish("failed");
	}
	Msg("COOP-003 actor presentation: map=%s phase=pose-applied body=%u", m_caClientOptions.c_str(),
		static_cast<unsigned>(First->ID()));
	if (!RemoveCoopActorReplica(Assignment.Body) || CurrentViewEntity() || pInput->CurrentIR() == &CoopInput ||
		CaptureCoopActorInput(CatchUp, 12) || !CloseClientMap() || Objects.o_count())
	{
		return Finish("failed");
	}
	return Finish("cleared");
}
