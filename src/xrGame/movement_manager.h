////////////////////////////////////////////////////////////////////////////
//	Module 		: movement_manager.h
//	Created 	: 02.10.2001
//  Modified 	: 12.11.2003
//	Author		: Dmitriy Iassenev
//	Description : Movement manager
////////////////////////////////////////////////////////////////////////////

#pragma once

#include "Multiplayer/ArenaLadderTraversal.h"
#include "Multiplayer/ArenaStalkerPose.h"
#include "Multiplayer/ArenaStanceMovement.h"
#include "Multiplayer/WorkerRouteRetry.h"

#include "ai_monster_space.h"
#include "graph_engine_space.h"
#include "game_graph_space.h"
#include "movement_manager_space.h"
#include "detail_path_manager_space.h"

template 
<
	typename _Graph,
	typename _VertexEvaluator,
	typename _vertex_id_type
>
class CBaseLocationSelector;

template 
<
	typename _Graph,
	typename _VertexEvaluator,
	typename _vertex_id_type,
	typename _index_type
>
class CBasePathManager;

template 
<
	typename _dist_type,
	typename _index_type,
	typename _iteration_type
>
struct SVertexType;

template 
<
	typename _dist_type,
	typename _index_type,
	typename _iteration_type
>
struct SBaseParameters;
struct SGameVertex;

class CEnemyLocationPredictor;
class CPatrolPathManager;
class CDetailPathManager;
class CPHMovementControl;
class CGameGraph;
class CLevelGraph;
class CRestrictedObject;
class CLocationManager;
class CCreature;

namespace steering_behaviour { class manager; }

namespace DetailPathManager {
	struct STravelPathPoint;
};

class CLevelPathBuilder;
class CDetailPathBuilder;

class obstacles_query;

class CMovementManager 
{
	friend class CLevelPathBuilder;
	friend class CDetailPathBuilder;

protected:
	typedef MonsterSpace::SBoneRotation			CBoneRotation;
	typedef MovementManager::EPathType			EPathType;
	typedef DetailPathManager::STravelPathPoint	CTravelPathPoint;
	typedef GraphEngineSpace::CBaseParameters 	CBaseParameters;

	typedef CBaseLocationSelector<
				IGameGraph,
				SGameVertex,
				u32
			>		CGameLocationSelector;

	typedef CBasePathManager<
				IGameGraph,
				SGameVertex,
				u32,
				u32
			>		CGamePathManager;
	typedef CBasePathManager<
				ILevelGraph,
				SBaseParameters<
					float,
					u32,
					u32
				>,
				u32,
				u32
			>		CLevelPathManager;

private:
	enum EPathState {
		ePathStateSelectGameVertex = u32(0),
		ePathStateBuildGamePath,
		ePathStateContinueGamePath,
		
		ePathStateSelectPatrolPoint,

		ePathStateBuildLevelPath,
		ePathStateContinueLevelPath,

		ePathStateBuildDetailPath,
		
		ePathStatePathVerification,
		
		ePathStatePathCompleted,

		ePathStateTeleport,
		
		ePathStateDummy = u32(-1),
	};
protected:
	xr_vector<ISpatialShared>	m_nearest_objects;

protected:
	float					m_speed;

public:
	CBoneRotation			m_body;

protected:
	bool					m_path_actuality;
	bool					m_extrapolate_path;
	bool					m_build_at_once;
	bool					m_wait_for_distributed_computation = false;

private:
	EPathState				m_path_state;
	EPathType				m_path_type;
	bool					m_enabled;
	Fvector					m_on_disable_object_position;
	float					m_old_desirable_speed;

public:
	SGameVertex				*m_base_game_selector;
	CBaseParameters			*m_base_level_selector;
	CGameLocationSelector	*m_game_location_selector;
	CGamePathManager		*m_game_path_manager;
	CLevelPathManager		*m_level_path_manager;
	CDetailPathManager		*m_detail_path_manager;
	CPatrolPathManager		*m_patrol_path_manager;
	CRestrictedObject		*m_restricted_object;
	CLocationManager		*m_location_manager;
	CLevelPathBuilder		*m_level_path_builder = nullptr;
	CDetailPathBuilder		*m_detail_path_builder = nullptr;
	CCreature			*m_object;

private:
	struct ArenaLadderState
	{
		Multiplayer::ArenaLadders::Traversal Motor;
		u32 NextLink = Multiplayer::ArenaLadders::NoLink;
		u64 ReleasedOnStep = 0;
		u64 MapGeneration = 0;
		u32 LadderRevision = 0;
		bool Recovering = false;
		Fvector Mount{};
		Fvector End{};
		Fvector Exit{};
		Fvector Facing{};
		Fvector PhaseStart{};
		Multiplayer::ArenaStalkerPose::Pose Presentation;
	};
	ArenaLadderState ArenaLadder;
	Multiplayer::WorkerRouteRetry WorkerRoute;
	bool WorkerRouteDoorReady = false;
	[[nodiscard]] bool WorkerRouteReady() const;
	u64 WorkerRouteRevision = 0;
	u64 WorkerPatrolRevision = 0;
	std::optional<u32> WorkerLevelGoal;
	std::optional<u32> WorkerGameGoal;
	std::optional<Fvector> WorkerGoalPosition;
	void ObserveWorkerPatrolRequest();
	void InvalidateWorkerRouteRequest();

	Multiplayer::ArenaMovement::WalkController ArenaWalker;
	Multiplayer::ArenaMovement::StanceTransition ArenaStance;
	std::optional<Multiplayer::ArenaNavigation::RoutePose> ArenaPose;
	Multiplayer::ArenaMovement::Recovery ArenaRecovery;
	u32 ArenaNextWaypoint = 0;
	bool ArenaWalkFinished = false;
	u64 LastArenaWalkSample = 0;
	Fvector LastArenaWalkFeet{};
	u32 LastArenaWalkTrace = 0;
	u64 LastArenaDirectPlacementGeneration = 0;

	void TraceArenaWalk(bool DirectPlacement);
	void ProcessArenaLevelPath();
	bool MoveArenaStance(CPHMovementControl& Physics, Fvector& Position);
	bool MoveArenaLadder(CPHMovementControl& Physics, Fvector& Position);
	void MoveArenaWalk(CPHMovementControl& Physics, Fvector& Position);
	void ReplanArenaRoute(Multiplayer::ArenaMovement::Segment Blocked = {});
	void InvalidateArenaRoute();

			void	process_game_path		();
			void	process_level_path		();
			void	process_patrol_path		();
#ifdef USE_FREE_IN_RESTRICTIONS
			void	verify_detail_path		();
#endif // USE_FREE_IN_RESTRICTIONS
			void	apply_collision_hit		(CPHMovementControl *movement_control);

protected:
	bool UsesArenaMovement() const;
	[[nodiscard]] bool UsesWorkerRoutePreparation() const;
	[[nodiscard]] bool WorkerRoutePreparing() const { return WorkerRoute.Preparing(); }
	void TrackWorkerRoutePosition(const Fvector* Position);
	void RecordWorkerRouteFailure();
	bool WorkerRouteSpeculative = false;
	virtual void OnArenaStanceChanged() {}
	virtual float ArenaCrouchSpeed() const { return 0.f; }
	// Turns the head with the body while a ladder phase holds the facing.
	virtual void FaceArenaClimbHead(float) {}
	virtual bool RouteDoorReady(float) { return true; }
	virtual bool CanFollowRoute(CPHMovementControl&, u32, const obstacles_query* = nullptr) { return true; }
	[[nodiscard]] bool WorkerDoorOpenedForRoute() const { return WorkerRouteDoorReady; }
	virtual void	teleport				(u32 game_vertex_id);

public:

					CMovementManager		(CCreature *object);
	virtual			~CMovementManager		();
	virtual void	Load					(const char* caSection);
	virtual void	reinit					();
	virtual void	reload					(const char* caSection);
	virtual bool	net_Spawn				(CSE_Abstract* data);
	virtual void	net_Destroy				();
	void CancelArenaLadder(CPHMovementControl* Physics);
	// Opens this tick's route attempt unless a failed request is waiting out its retry delay. Paths requested inside it build at once.
	void BeginWorkerRoute(const Multiplayer::AuthoritativeMap& Authority);
	// Builds the route of this tick's attempt, beginning it if needed. Requests made since it began belong to it.
	[[nodiscard]] bool StageWorkerRoute(const Multiplayer::AuthoritativeMap& Authority);
	[[nodiscard]] bool FinishWorkerRoute(CPHMovementControl& Physics, const Multiplayer::AuthoritativeMap& Authority,
		const obstacles_query* DynamicCandidates);
	void CancelWorkerRouteAttempt() noexcept { WorkerRoute.Cancel(); }
	[[nodiscard]] bool CanPredictWorkerRoute() const;
	[[nodiscard]] Fvector PredictWorkerRoute(f32 Seconds) const;
	[[nodiscard]] Fvector WorkerRouteVelocity(CPHMovementControl& Physics);
	void ApplyWorkerSteering(CPHMovementControl& Physics, const Fvector& Velocity);
	// A creature without a body, such as a hidden poltergeist, that this manager flies along its route.
	[[nodiscard]] virtual bool FliesWithoutBody() const { return false; }
	// Flies one worker tick along the route, or hovers when the route cannot be followed.
	virtual void FlyWorkerRoute(bool) {}
	// Where the flight leaves the creature; PoseHistory publishes it.
	[[nodiscard]] virtual Fvector FlightPosition() const;
	std::optional<Multiplayer::ArenaNavigation::RoutePose> ArenaRoutePose() const;
	Multiplayer::ArenaStalkerPose::Pose ArenaClimbPose() const { return ArenaLadder.Presentation; }
	virtual	void	on_frame				(CPHMovementControl *movement_control, Fvector &dest_position);
	IC		bool	actual					() const;
			bool	actual_all				() const;
			void	set_path_type			(EPathType path_type);
			void	set_game_dest_vertex	(const GameGraph::_GRAPH_ID &game_vertex_id);
	virtual	void	set_level_dest_vertex	(u32 const& level_vertex_id);
	IC		void	set_build_path_at_once	();
			void	enable_movement			(bool enabled);
			EPathType path_type				() const;
			GameGraph::_GRAPH_ID game_dest_vertex_id	() const;
			u32		level_dest_vertex_id	() const;
	IC		bool	enabled					() const;
	IC		bool	path_completed			() const;
	IC		const float	&old_desirable_speed() const;
	IC		void	set_desirable_speed		(float speed);
			const xr_vector<CTravelPathPoint>	&path	() const;
	IC		void	set_body_orientation	(const MonsterSpace::SBoneRotation &orientation);
	IC		const CBoneRotation &body_orientation() const;
			void	update_path				();
	virtual	void	move_along_path			(CPHMovementControl *movement_control, Fvector &dest_position, float time_delta);

	IC		float	speed					() const;
			float	speed					(CPHMovementControl *movement_control) const;

	virtual void	on_travel_point_change	(const u32 &previous_travel_point_index);
	virtual void	on_build_path			() {}

	template <typename T>
	IC		bool	accessible				(T position_or_vertex_id, float radius = EPS_L) const;

	IC		void	extrapolate_path		(bool value);
	IC		bool	extrapolate_path		() const;

			bool	distance_to_destination_greater	(const float &distance_to_check) const;

	IC		bool	wait_for_distributed_computation			() const;
	virtual	bool	can_use_distributed_computations			() const;
			
			void	clear_path				();

public:
	IC		SGameVertex				*base_game_params			() const;
	IC		CBaseParameters			*base_level_params			() const;
	IC		CGameLocationSelector	&game_selector				() const;
	IC		CGamePathManager		&game_path					() const;
	IC		CLevelPathManager		&level_path					() const;
	IC		CDetailPathManager		&detail						() const;
	IC		CPatrolPathManager		&patrol						() const;
	IC		CRestrictedObject		&restrictions				() const;
	IC		CLocationManager		&locations					() const;
	IC		CCreature			&object						() const;
	IC		CLevelPathBuilder		&level_path_builder			() const;
	IC		CDetailPathBuilder		&detail_path_builder		() const;

public:
	virtual	void					on_restrictions_change		();

protected:
	u32 WalkDestinationVertex() const;
	void RefreshPathForMovement();

			bool					move_along_path				() const;

protected:
			Fvector					path_position				(const float &time_to_check);
			Fvector					path_position				(const float &velocity, const Fvector &position, const float &time_delta, u32 &current_travel_point, float &dist, float &dist_to_target, Fvector &dir_to_target);

protected:
	virtual	CRestrictedObject		*create_restricted_object	();
			xr_vector<u32>			&level_path_path			();

public:
	virtual	void					build_level_path			();

private:
			void					show_game_path_info			();

public:
	virtual	const float				&prediction_speed			() const;
			Fvector					predict_position			(const float &time_delta, const Fvector &position, u32 &current_travel_point, const float &prediction_speed) const;
			Fvector					predict_position			(const float &time_delta) const;
			Fvector					target_position				() const;
};

#include "movement_manager_inline.h"