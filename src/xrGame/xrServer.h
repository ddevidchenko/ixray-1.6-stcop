#pragma once

#include "Multiplayer/LocalBotSpawns.h"
#include "../xrNetServer/NET_Server.h"
#include "game_sv_base.h"
#include "id_generator.h"
#include "secure_messaging.h"
#include "xrServer_updates_compressor.h"
#include "Multiplayer/AuthoritativeMap.h"
#include "Multiplayer/WorkerLocalEvents.h"
#include "Multiplayer/WorkerCombatScores.h"
#include "Multiplayer/WorkerProjectileLifecycle.h"
#include "Multiplayer/WorkerStalkerSight.h"
#include "Multiplayer/WorkerNpcCapture.h"
#include "Multiplayer/WorkerStalkerCombatProbe.h"
#include "Multiplayer/WorkerMutantMeleeProbe.h"
#include "Multiplayer/WorkerGrenadeProbe.h"
#include "Multiplayer/WorkerAnomalyDamageProbe.h"
#include "Multiplayer/WorkerEncounter.h"
#include "Multiplayer/WorkerMonsterTicks.h"
#include "Multiplayer/WorkerSoundPlayback.h"
#include "Multiplayer/WorkerTargetHistory.h"
#include "Multiplayer/WorkerDynamicObstacleDecisions.h"
#include "Multiplayer/WorkerObjectRole.h"
#include "Multiplayer/WorkerAnomalyAssets.h"
#include "Multiplayer/WorkerAnomalyState.h"
#include "Multiplayer/FixedTickPlayerInput.h"
#include "Multiplayer/WorkerPlayerFirearm.h"
#include "../xrNetServer/Multiplayer/WorkerSurvivorSnapshot.h"
#include "../xrNetServer/Multiplayer/CoopWorkerEndpoint.h"
#include "xrClientsPool.h"
#include "FreeMP/ScriptEvents.h"

class CSE_Abstract;
class CSE_ALifeCreatureActor;
class CActor;
class CAI_Stalker;
class CBaseMonster;
class CCreature;
class CGameObject;
class CWeaponMagazined;
class CExplosiveRocket;
class CRocketLauncher;
const u32 NET_Latency = 50; // time in (ms)

// t-defs
using xrS_entities = xr_hash_map<u16, CSE_Abstract*>;

class xrClientData :
	public IClient
{
public:
	CSE_Abstract*			owner;
	bool					net_Ready;
	bool					net_Accepted;
	
	bool					net_PassUpdates;
	u32						net_LastMoveUpdateTime;
	
	game_PlayerState*		ps;
	struct{
		u8						m_maxPingWarnings;
		u32						m_dwLastMaxPingWarningTime;
	}m_ping_warn;
	struct{
		bool					m_has_admin_rights;
		u32						m_dwLoginTime;
	}m_admin_rights;

	shared_str					m_cdkey_digest;
	secure_messaging::key_t		m_secret_key;
	s32							m_last_key_sync_request_seed;


	u32 m_last_update_time_15 = 0;
	u32 m_last_update_time_10 = 0;
	u32 m_last_update_time_05 = 0;
	u32 m_last_update_time_5 = 0;
	u32 m_last_update_time_1 = 0;

							xrClientData			();
	virtual					~xrClientData			();
	virtual void			Clear					();
};

// main
struct svs_respawn
{
	u32 timestamp;
	u16 phantom;
};
IC bool operator < (const svs_respawn& A, const svs_respawn& B)	{ return A.timestamp<B.timestamp; }

struct CheaterToKick
{
	shared_str	reason;
	ClientID	cheater_id;
};
typedef xr_vector<CheaterToKick> cheaters_t;

namespace file_transfer
{
	class server_site;
};//namespace file_transfer

class clientdata_proxy;
class server_info_uploader;

class xrServer :
	public IPureServer  
{
private:
	friend class CExplosiveRocket;
	Multiplayer::AuthoritativeMap MapLifecycle;
	GameDescriptionData PreparedMapDescription{};
	bool InitializeMapState(shared_str& Options);
	void AdvanceMapRules();
	void PublishClientUpdates();
	bool StandaloneMapWorker = false;
	xr_hash_set<u16> WorkerActorIds;
	Multiplayer::WorkerObjectRole WorkerRole(const CSE_Abstract& Record) const;
	xr_vector<u16> RetiredWorkerIds;
	xrCriticalSection WorkerEventLock;
	Multiplayer::WorkerLocalEvents WorkerEvents;
	Multiplayer::WorkerCombatScores WorkerCombat;
	template <class Key, class Value>
	using WorkerAnomalyTable = xr_hash_map<Key, Value>;
	Multiplayer::WorkerAnomalyState<Multiplayer::WorkerAnomalyDefinition, WorkerAnomalyTable> WorkerAnomalies;
	struct WorkerLoadedProjectile
	{
		Multiplayer::Coop::WorkerProjectileLaunch Launch;
		CSE_Abstract& LauncherRecord;
		CSE_Abstract& ProjectileRecord;
		CRocketLauncher& Launcher;
		CExplosiveRocket& Rocket;
	};
	xr_vector<Multiplayer::WorkerCombatant> WorkerFlights;
	[[nodiscard]] std::optional<WorkerLoadedProjectile> FindWorkerLoadedProjectile(CWeaponMagazined& Weapon, u64 Tick);
	void ResolveWorkerProjectiles();
	// Detonates due grenade fuses and advances their explosions, in object ID order.
	[[nodiscard]] bool ResolveWorkerGrenades();
	xr_vector<Multiplayer::WorkerCombatant> WorkerGrenades;
	// Advances anomaly zones one tick in ID order, after poses are solved and before combat is applied.
	void AdvanceWorkerZones();
	xr_vector<Multiplayer::WorkerCombatant> WorkerZones;
	[[nodiscard]] bool QueueWorkerEmissionImpact();
	std::optional<Multiplayer::WorkerCombatant> WorkerCombatantAt(u16 Id, u64 Watermark);
	void ApplyWorkerHit(CSE_Abstract& Target, const Multiplayer::WorkerLocalEvent& Event);
	void ApplyWorkerDeath(CSE_Abstract& Target, const Multiplayer::WorkerLocalEvent& Event);
	void FinalizeWorkerCreatureDeath(CSE_Abstract& Target, Multiplayer::WorkerCombatant Victim,
		std::optional<Multiplayer::WorkerCombatant> Attacker);
	[[nodiscard]] bool ApplyWorkerEmissionRecovery(u64 Emission, u64 Watermark);
	bool ApplyWorkerEventBatch(Multiplayer::WorkerLocalEventLane Lane);
	void ApplyWorkerLocalEvent(const Multiplayer::WorkerLocalEvent& Event);
	CSE_Abstract* WorkerEventEntity(u16 Id, u64 Watermark);
	bool AttachWorkerObject(u16 Child, u16 Parent);
	bool LinkWorkerChild(CSE_Abstract& Parent, CSE_Abstract& Child);
	bool UnlinkWorkerChild(CSE_Abstract& Parent, CSE_Abstract& Child);
	bool RegisterWorkerRecord(CSE_Abstract& Record, bool Survivor);
	CActor* FindWorkerSurvivor(Multiplayer::WorkerCombatant Actor, CSE_ALifeCreatureActor*& Record);
	CActor* FindLiveWorkerSurvivor(Multiplayer::WorkerCombatant Actor, CSE_ALifeCreatureActor*& Record);
	void RegisterServerEntity(CSE_Abstract* Entity);
	CSE_Abstract* ProcessSpawnPacket(NET_Packet& Packet, xrClientData* Client, bool AttachToPlayer,
		CSE_Abstract* Existing, const Multiplayer::WorkerLocalEvent* LocalEvent = nullptr);
	bool ReconcileWorkerObjects(bool Unloading = false);
	void RegisterWorkerAnomalyZones();
	bool SeedWorkerProbe();
	bool PrepareWorkerProbeTick();
	std::optional<u64> LastWorkerProbeTick;
	bool TickWorkerProbe(u64 CompletedTick);
	bool TickWorkerEventProbe();
	bool SeedWorkerCombatProbe(bool Autonomous);
	bool TickWorkerCombatProbe();
	void ObserveWorkerStalkerWeapons();
	bool PublishWorkerStalkerProbe(u64 Tick);
	bool SeedWorkerMutantMeleeProbe();
	bool PublishWorkerMutantMeleeProbe(u64 Tick);
	bool SeedWorkerGrenadeProbe();
	bool ArmWorkerGrenadeProbe(const Multiplayer::AuthoritativeMap& Authority);
	bool PublishWorkerGrenadeProbe(u64 Tick);
	bool SeedWorkerAnomalyDamageProbe();
	bool PublishWorkerAnomalyDamageProbe(u64 Tick);
	[[nodiscard]] std::optional<bool> CaptureWorkerEncounterSpawn(xr_span<const u8> Packet);
	bool AdvanceWorkerEncounterBoundary();
	bool ReportWorkerEncounter(u64 Tick, Multiplayer::WorkerEncounter::Mark Evidence);
	bool FinishWorkerEncounterTick(u64 Tick);
	bool SeedWorkerActorProbe();
	bool TickWorkerActorProbe();
	bool TickWorkerSnapshotProbe();
	bool MutateWorkerTransferProbe(Multiplayer::WorkerCombatant Actor);
	struct WorkerStalkerEquipment
	{
		CAI_Stalker& Shooter;
		CWeaponMagazined& Weapon;
		Multiplayer::Coop::WorkerFirearmBinding Binding;
	};
	struct WorkerStalkerTurn
	{
		Multiplayer::WorkerCombatant Life;
		u32 Elapsed;
	};
	xr_vector<WorkerStalkerTurn> WorkerStalkerTurns;
	bool WorkerCollectingStalkerTurns = false;
	xr_vector<Multiplayer::WorkerCombatant> WorkerStalkers;
	Multiplayer::WorkerStalkerSight WorkerStalkerSight;
	Multiplayer::WorkerTargetHistory WorkerTargetHistory;
	Multiplayer::WorkerDynamicObstacleDecisions WorkerStalkerObstacles;
	[[nodiscard]] CAI_Stalker* FindWorkerStalker(Multiplayer::WorkerCombatant Life) noexcept;
	[[nodiscard]] std::optional<WorkerStalkerEquipment> FindWorkerStalkerEquipment(Multiplayer::WorkerCombatant Life) noexcept;
	void PrepareWorkerStalkerMovement() noexcept;
	void CaptureWorkerStalkerPoses(u64 Tick) noexcept;
	Multiplayer::Coop::WorkerNpcCapture WorkerPublicNpcs;
	[[nodiscard]] bool PublishWorkerNpcs(u64 Completed) noexcept;
	xr_vector<Multiplayer::WorkerCombatant> WorkerMonsters;
	Multiplayer::WorkerMonsterTicks WorkerMonsterTicks;
	[[nodiscard]] CBaseMonster* FindWorkerMonster(Multiplayer::WorkerCombatant Life) noexcept;
	void PrepareWorkerMonsterMovement() noexcept;
	void PublishWorkerMonsterPoses(u64 Tick) noexcept;
	void FireWorkerMonsterEvents(u64 Tick) noexcept;
	struct WorkerLiftedWeapon
	{
		CWeaponMagazined& Weapon;
		Multiplayer::Coop::WorkerFirearmBinding Binding;
	};
	// Weapons that worker-owned monsters hold by telekinesis, in monster ID order and then hold order.
	[[nodiscard]] xr_vector<WorkerLiftedWeapon> FindWorkerLiftedWeapons() noexcept;
	void CaptureWorkerLiftedMuzzles(u64 Tick) noexcept;
	void RunWorkerLiftedWeapons() noexcept;
	xr_vector<Multiplayer::WorkerCombatant> WorkerSoundLives;
	Multiplayer::WorkerCreatureSoundPass WorkerCreatureSounds;
	[[nodiscard]] CCreature* FindWorkerCreature(Multiplayer::WorkerCombatant Life) noexcept;
	void UpdateWorkerCreatureSounds(u64 Tick) noexcept;
	void CaptureWorkerTargetPositions(const Multiplayer::AuthoritativeMap& Authority, u64 Tick) noexcept;
	void RunWorkerStalkerWeapons() noexcept;
	class WorkerSurvivors final : public Multiplayer::Coop::Ipc::IWorkerSurvivors
	{
	public:
		explicit WorkerSurvivors(xrServer& Server) : Server(Server) {}
		bool Restore(const Multiplayer::Coop::WorkerCommand& Command, xr_span<const u8> Payload) noexcept override;
		bool CanFence(const Multiplayer::Coop::WorkerCommand& Command) noexcept override;
		std::optional<Multiplayer::Coop::Ipc::SnapshotPayload> CaptureAndRemove(
			const Multiplayer::Coop::WorkerCommand& Command) noexcept override;
		std::optional<Multiplayer::EntityRef> BodyFor(const Multiplayer::Coop::WorkerCommand& Command) noexcept override;
		bool ReplyInventory(CActor&, Multiplayer::Coop::Ipc::GameplayReply&) noexcept;
		bool ApplyGameplay(const Multiplayer::Coop::Ipc::GameplayRequest& Request,
			Multiplayer::Coop::Ipc::GameplayReply& Reply) noexcept override;
		std::optional<u32> CompletedGameplayTick() const noexcept override { return Tick; }
		xr_span<const Multiplayer::Wire::StalkerCombatantSnapshot> ReadPublicStalkers(u32 Completed) const noexcept override;
		xr_span<const Multiplayer::Wire::MutantCombatantSnapshot> ReadPublicMutants(u32 Completed) const noexcept override;
		std::optional<Multiplayer::Coop::PortalName> TakePortalEntry(const Multiplayer::Coop::Ipc::GameplayAddress&) noexcept override;
		Multiplayer::Coop::ViewCues TakeViewCues(const Multiplayer::Coop::Ipc::GameplayAddress&) noexcept override;
		void StageAction(const Multiplayer::Coop::Ipc::MapActionInput&) noexcept override;
		std::optional<Multiplayer::Coop::ActionResultSubmission> PeekActionResult(
			const Multiplayer::Coop::Ipc::MapActor&, u32 Epoch) noexcept override;
		void ConfirmActionResult(const Multiplayer::Coop::Ipc::MapActor&,
			const Multiplayer::Coop::ActionResultSubmission&) noexcept override;
		void PrepareMovement() noexcept;
		void CapturePoses(u64 Tick) noexcept;
		void RunWeapons() noexcept;
		void PublishTick(u64 Completed) noexcept;
		[[nodiscard]] bool HasBody(Multiplayer::EntityRef Body) const noexcept;

	private:
		struct ResidentControls
		{
			ResidentControls(const Multiplayer::AuthoritativeMap& Authority,
				Multiplayer::Coop::Ipc::MapActor Actor, u32 Epoch) noexcept
				: Movement(Authority, Actor, Epoch), Firearm(Authority, Actor, Epoch, ActionLifetimeTicks) {}

			static constexpr u32 ActionLifetimeTicks =
				static_cast<u32>(std::chrono::seconds{1} / Multiplayer::FixedStepClock::Period);
			Multiplayer::Coop::FixedTickPlayerInput Movement;
			Multiplayer::Coop::WorkerPlayerFirearm Firearm;
		};
		struct Resident
		{
			Multiplayer::Coop::TransferSubject Subject;
			Multiplayer::Coop::MapLease Lease;
			Multiplayer::WorkerCombatant Body;
			Multiplayer::Coop::PortalEntryTracker PortalEntry;
			xr_unique_ptr<ResidentControls> Controls;

			[[nodiscard]] Multiplayer::Coop::Ipc::MapActor Address() const noexcept
			{
				return {Subject.Profile, Lease.Generation, {Body.Id, static_cast<u32>(Body.Birth), Subject.Life}};
			}
		};
		struct EquippedFirearm
		{
			Multiplayer::Coop::WorkerFirearmBinding Binding;
			CActor& Shooter;
			CWeaponMagazined& Weapon;
		};
		[[nodiscard]] Multiplayer::Coop::WorkerPlayerFirearm* FirearmFor(const Multiplayer::Coop::Ipc::MapActor&) noexcept;
		[[nodiscard]] std::optional<EquippedFirearm> FindEquippedFirearm(const Resident&) noexcept;
		void ReleaseFirearm(Resident&) noexcept;
		template <class Visit> void ForEachLiveActor(Visit VisitActor) noexcept;
		xrServer& Server;
		xr_vector<Resident> Residents;
		u32 Tick = 0;
	} WorkerIpcSurvivors{*this};
	void ObserveWorkerStalkerHit(Multiplayer::WorkerCombatant Attacker, Multiplayer::WorkerCombatant Victim,
		const CObject& Source, CObject& Weapon);
	enum class CombatProbePhase { Inactive, Initial, Hit, Death, Stable, Complete };
	struct
	{
		CombatProbePhase Phase = CombatProbePhase::Inactive;
		u16 Attacker = u16(-1);
		u16 Victim = u16(-1);
		u32 Tick = 0;
		float StartingHealth = 0;
		u64 DeathTime = 0;
	} WorkerCombatProbe;

	std::optional<Multiplayer::WorkerStalkerCombatProbe> WorkerStalkerProbe;
	std::optional<Multiplayer::WorkerMutantMeleeProbe> WorkerMutantMeleeProbe;
	std::optional<Multiplayer::WorkerGrenadeProbe> GrenadeProbe;
	std::optional<Multiplayer::WorkerAnomalyDamageProbe> AnomalyDamageProbe;
	struct EncounterFixture
	{
		Multiplayer::WorkerEncounter Progress;
		xr_array<xr_vector<u8>, Multiplayer::WorkerEncounter::FixtureNames.size()> Spawns;
		xr_array<std::optional<Multiplayer::WorkerCombatant>, Multiplayer::WorkerEncounter::ObjectsPerStage> Active;
	};
	std::optional<EncounterFixture> Encounter;

	enum class ActorProbePhase { Inactive, Registered, Spawned, Ticked, FirstHit, SecondHit, Removed, Surviving, Continued, Complete };
	struct
	{
		ActorProbePhase Phase = ActorProbePhase::Inactive;
		u16 Bodies[2]{u16(-1), u16(-1)};
		Multiplayer::WorkerCombatant Lives[2]{};
		float Health[2]{};
		u32 Tick = 0;
	} WorkerActorProbe;

	enum class SnapshotProbePhase { Inactive, QueueItems, Prepare, Capture, Restore, Verify, Complete };
	struct
	{
		SnapshotProbePhase Phase = SnapshotProbePhase::Inactive;
		Multiplayer::SurvivorSnapshotBytes Bytes;
		xr_vector<u16> OriginalItems;
		u32 Tick = 0;
	} WorkerSnapshotProbe;

	enum class WorkerProbePhase { Inactive, Initial, Physics, Removal, Continued, EventSpawn, EventDrop, EventTake, EventDestroy, Complete };
	struct
	{
		WorkerProbePhase Phase = WorkerProbePhase::Inactive;
		u16 Box = u16(-1);
		u16 Item = u16(-1);
		u16 SpawnedItem = u16(-1);
		bool LocalEvents = false;
		u32 Tick = 0;
		u64 FirstPhysicsStep = 0;
	} WorkerProbe;

	xrS_entities				entities;
	xr_multiset<svs_respawn>	q_respawn;
	xr_unique_ptr<Multiplayer::LocalBotMatch::Spawns> LocalBots;
	xr_vector<u16>				conn_spawned_ids;
	cheaters_t					m_cheaters;
	
	file_transfer::server_site*	m_file_transfers;
	clientdata_proxy*			m_screenshot_proxies[MAX_PLAYERS_COUNT*2];
	void	initialize_screenshot_proxies();
	void	deinitialize_screenshot_proxies();
	
	typedef server_updates_compressor::send_ready_updates_t::const_iterator update_iterator_t;
	update_iterator_t			m_update_begin;
	update_iterator_t			m_update_end;
	server_updates_compressor	m_updator;
	
	void						MakeUpdatePackets			();
	void						SendUpdatePacketsToAll		();
	u32							m_last_updates_size;
	u32							m_last_update_time;
	
	
	void						SendServerInfoToClient		(ClientID const & new_client);
	server_info_uploader&		GetServerInfoUploader		();

	void						LoadServerInfo				();
	
	typedef xr_vector<server_info_uploader*>	info_uploaders_t;

	info_uploaders_t			m_info_uploaders;
	IReader*					m_server_logo;
	IReader*					m_server_rules;

	xr_deque<ScriptEvent>		script_server_events;
	
	struct UpdatePacket
	{
		CSE_Abstract* Entity = nullptr;
		NET_Packet	  Packet;
	};

	xr_vector<UpdatePacket> m_update_packets;

	struct DelayedPacket
	{
		ClientID		SenderID;
		NET_Packet		Packet;
		bool operator == (const DelayedPacket& other)
		{
			return SenderID == other.SenderID;
		}
	};

	xrCriticalSection			DelayedPackestCS;
	xr_deque<DelayedPacket>		m_aDelayedPackets;
	void						ProceedDelayedPackets	();
	void						AddDelayedPacket		(NET_Packet& Packet, ClientID Sender);
	u32							OnDelayedMessage		(NET_Packet& P, ClientID sender);			// Non-Zero means broadcasting with "flags" as returned

	void						SendUpdatesToAll		();
	void						SendGameUpdateTo		(IClient* client);
private:
	typedef 
		CID_Generator<
			u32,		// time identifier type
			u8,			// compressed id type 
			u16,		// id type
			u8,			// block id type
			u16,		// chunk id type
			0,			// min value
			u16(-2),	// max value
			256,		// block size
			u16(-1)		// invalid id
		> id_generator_type;

private:
	id_generator_type					m_tID_Generator;
	secure_messaging::seed_generator	m_seed_generator;

protected:
	virtual void OnClientAdmissionOpened(const shared_str&) {}
	void					Server_Client_Check				(IClient* CL);
	void					PerformCheckClientsForMaxPing	();
public:
	game_sv_GameState*		game = nullptr;

	void					Export_game_type		(IClient* CL);
	void					Perform_game_export		();
	
	IC void					clear_ids				()
	{
		m_tID_Generator		= id_generator_type();
	}
	IC u16					PerformIDgen			(u16 ID)
	{
		return				(m_tID_Generator.tfGetID(ID));
	}
	IC void					FreeID					(u16 ID, u32 time)
	{
		return				(m_tID_Generator.vfFreeID(ID, time));
	}

	void					Perform_connect_spawn	(CSE_Abstract* E, xrClientData* to, NET_Packet& P);
	void					Perform_transfer		(NET_Packet &PR, NET_Packet &PT, CSE_Abstract* what, CSE_Abstract* from, CSE_Abstract* to);
	void					Perform_reject			(CSE_Abstract* what, CSE_Abstract* from, int delta);
	void					Perform_destroy			(CSE_Abstract* tpSE_Abstract, u32 mode);

	CSE_Abstract*			Process_spawn			(NET_Packet& P, ClientID sender, bool bSpawnWithClientsMainEntityAsParent=false, CSE_Abstract* tpExistedEntity=0);
	void					Process_update			(NET_Packet& P, ClientID sender);
	void					Process_save			(NET_Packet& P, ClientID sender);
	void					Process_event			(NET_Packet& P, ClientID sender);
	void					Process_event_ownership	(NET_Packet& P, ClientID sender, u32 time, u16 ID, bool bForced = false);
	bool					Process_event_reject	(NET_Packet& P, const ClientID sender, const u32 time, const u16 id_parent, const u16 id_entity, bool send_message = true);
	void					Process_event_destroy	(NET_Packet& P, ClientID sender, u32 time, u16 ID, NET_Packet* pEPack);
	void					Process_event_activate	(NET_Packet& P, const ClientID sender, const u32 time, const u16 id_parent, const u16 id_entity, bool send_message = true);
	
	void					SendConnectResult		(IClient* CL, u8 res, u8 res1, char* ResultStr);
	void			SendConfigFinished		(ClientID const & clientId);
	void					SendProfileCreationError(IClient* CL, char const * reason);
	void					AttachNewClient			(IClient* CL);
	virtual void			OnBuildVersionRespond				(IClient* CL, NET_Packet& P);
protected:
	xrClientsPool			m_disconnected_clients;
	bool					CheckAdminRights		(const shared_str& user, const shared_str& pass, string512& reason);
	virtual IClient*		new_client				( SClientConnectData* cl_data );
	
	virtual bool			Check_ServerAccess( IClient* CL, string512& reason )	{ return true; }

	virtual bool			NeedToCheckClient_GameSpy_CDKey		(IClient* CL)	{ return false; }
	virtual void			Check_GameSpy_CDKey_Success			(IClient* CL);
			void			RequestClientDigest					(IClient* CL);
			void			ProcessClientDigest					(xrClientData* xrCL, NET_Packet* P);
			void			KickCheaters						();
	
	virtual bool			NeedToCheckClient_BuildVersion		(IClient* CL);
	virtual void			Check_BuildVersion_Success			(IClient* CL);

	void					SendConnectionData		(IClient* CL);
	void					OnChatMessage			(NET_Packet* P, xrClientData* CL);
	void					OnVoiceMessage			(NET_Packet& P, ClientID sender);
	void					OnProcessClientMapData	(NET_Packet& P, ClientID const & clientID);

private:
	void					PerformSecretKeysSync				(xrClientData* xrCL);
	void					PerformSecretKeysSyncAck			(xrClientData* xrCL, NET_Packet & P);
protected:
	void					OnSecureMessage						(NET_Packet & P, xrClientData* xrClSender);

public:
	// constr / destr
	xrServer				();
	virtual ~xrServer		();

	// extended functionality
	virtual u32				OnMessage			(NET_Packet& P, ClientID sender);	// Non-Zero means broadcasting with "flags" as returned
			u32				OnMessageSync		(NET_Packet& P, ClientID sender);
	virtual void			OnCL_Connected		(IClient* CL);
	virtual void			OnCL_Disconnected	(IClient* CL);
	virtual bool			OnCL_QueryHost		();
	virtual void			SendTo_LL			(ClientID ID, void* data, u32 size, u32 dwFlags=DPNSEND_GUARANTEED, u32 dwTimeout=0);
			void			SecureSendTo		(xrClientData* xrCL, NET_Packet& P, u32 dwFlags=DPNSEND_GUARANTEED, u32 dwTimeout=0);
	virtual	void			SendBroadcast		(ClientID exclude, NET_Packet& P, u32 dwFlags=DPNSEND_GUARANTEED);
			void			GetPooledState			(xrClientData* xrCL);
			void			ClearDisconnectedPool	() { m_disconnected_clients.Clear(); };

	virtual IClient*		client_Create		();								// create client info
	virtual IClient*		client_Find_Get		(ClientID ID);					// Find earlier disconnected client
	virtual void			client_Destroy		(IClient* C);					// destroy client info

	// utilities
	CSE_Abstract*			entity_Create		(const char* name);
	void					entity_Destroy		(CSE_Abstract *&P);
	u32						GetEntitiesNum		()			{ return (u32)entities.size(); };
	CSE_Abstract*			GetEntity			(u32 Num);
	u32 LivingStalkerCount() const;
	Multiplayer::LocalBotMatch::BotSettings LocalBotSettings() const { return LocalBots ? LocalBots->Bots() : Multiplayer::LocalBotMatch::BotSettings{}; }
	u32 const				GetLastUpdatesSize	() const { return m_last_updates_size; };

	xrClientData*			ID_to_client		(ClientID ID, bool ScanAll = false ) { return (xrClientData*)(IPureServer::ID_to_client( ID, ScanAll)); }
	CSE_Abstract*			ID_to_entity		(u16 ID);

	// main
	[[nodiscard]] EConnect InitializeMap(shared_str& Options);
	[[nodiscard]] EConnect OpenClientAdmission();
	[[nodiscard]] bool TickAuthoritativeMap();
	[[nodiscard]] bool PrepareWorkerFrame(u64 CompletedTick);
	[[nodiscard]] bool ApplyWorkerBoundary();
	[[nodiscard]] bool QueueWorkerEmissionRecovery(u64 Emission);
	[[nodiscard]] bool CollectWorkerStalkerTurns();
	[[nodiscard]] bool QueueWorkerStalkerTurn(u16 Id, u32 Elapsed);
	void DistributeWorkerSquadEnemies(u64 Tick);
	void PlanWorkerStalkerTurns();
	void DecideWorkerStalkerWeapons();
	[[nodiscard]] const Multiplayer::AuthoritativeMap* WorkerTickAuthority() const noexcept;
	void PrepareWorkerMovement() noexcept;
	void CaptureWorkerPoses(u64 Tick) noexcept;
	[[nodiscard]] std::optional<Fvector> WorkerTargetLead(const CGameObject& Target) noexcept;
	void RunWorkerWeapons() noexcept;
	[[nodiscard]] bool ResolveWorkerCombat(bool EmissionImpact);
	[[nodiscard]] std::optional<Multiplayer::Coop::WorkerProjectileLaunch> SampleWorkerProjectile(CWeaponMagazined& Weapon, u64 Tick);
	[[nodiscard]] bool CommitWorkerProjectile(CWeaponMagazined& Weapon, const Multiplayer::Coop::WorkerProjectileLaunch& Sample,
		const Fvector& Origin, const Fvector& Direction);
	[[nodiscard]] bool PublishWorkerTick(u64 Completed) noexcept;
	[[nodiscard]] bool IsWorkerFirearmBindingCurrent(const Multiplayer::Coop::WorkerFirearmBinding&) noexcept;
	// A lifted weapon has no parent, and its binding names the lifting monster.
	[[nodiscard]] bool IsWorkerLiftBindingCurrent(const Multiplayer::Coop::WorkerFirearmBinding&) noexcept;
	[[nodiscard]] Multiplayer::Coop::Ipc::WorkerPoll PollWorkerIpc() noexcept;
	// On success the worker registry takes ownership of the supplied actor record.
	[[nodiscard]] bool RegisterWorkerActor(CSE_ALifeCreatureActor& Record);
	[[nodiscard]] bool RemoveWorkerActor(Multiplayer::WorkerCombatant Actor);
	// Call on the authoritative map lane. Restoration requires a fresh actor.
	[[nodiscard]] std::optional<Multiplayer::SurvivorSnapshotBytes> CaptureWorkerSurvivor(Multiplayer::WorkerCombatant Actor);
	[[nodiscard]] bool RestoreWorkerSurvivor(Multiplayer::WorkerCombatant Actor, xr_span<const u8> Bytes);
	bool QueueWorkerLocalEvent(const NET_Packet& Packet);
	virtual EConnect		Connect				(shared_str& session_name, GameDescriptionData & game_descr);
	virtual void			Disconnect			();
	virtual void			Update				();
	bool					SLS_Default			();
	void					SLS_Clear			();
	void					SLS_Save			(IWriter&	fs);
	void					SLS_Load			(IReader&	fs);	
			shared_str		level_name			(const shared_str &server_options) const;
			shared_str		level_version		(const shared_str &server_options) const;
	static	const char*			get_map_download_url(const char* level_name, const char* level_version);

	void					create_direct_client();
	bool					IsDedicated			() const	{return m_bDedicated;};

	virtual void			Assign_ServerType	( string512& res ) {};
	virtual bool			HasPassword			()	{ return false; }
	virtual bool			HasProtected		()	{ return false; }
			void			AddCheater			(shared_str const & reason, ClientID const & cheaterID);
			void			MakeScreenshot		(ClientID const & admin_id, ClientID const & cheater_id);
			void			MakeConfigDump		(ClientID const & admin_id, ClientID const & cheater_id);

	virtual void			GetServerInfo		( CServerInfo* si );
			void			SendPlayersInfo		(ClientID const & to_client);
			void OnScriptEvent(NET_Packet& P, ClientID sender);
			ScriptEvent* GetFrontServerScriptEvent();
			void PopFrontServerScriptEvent();
			ScriptEvent* GetLastServerScriptEvent();
			void PopLastServerScriptEvent();
			u32 GetSizeServerScriptEvent();
public:
	xr_string				ent_name_safe		(u16 eid);
#ifdef DEBUG
			bool			verify_entities		() const;
			void			verify_entity		(const CSE_Abstract *entity) const;
#endif
};

#ifdef DEBUG_DRAW
enum e_dbg_net_Draw_Flags
{
	dbg_draw_actor_alive			=(1<<0),	
	dbg_draw_actor_dead				=(1<<1),	
	dbg_draw_customzone				=(1<<2),	
	dbg_draw_teamzone				=(1<<3),	
	dbg_draw_invitem				=(1<<4),	
	dbg_draw_actor_phys				=(1<<5),	
	dbg_draw_customdetector			=(1<<6),	
	dbg_destroy						=(1<<7),	
	dbg_draw_autopickupbox			=(1<<8),	
	dbg_draw_rp						=(1<<9),	
	dbg_draw_climbable				=(1<<10),
	dbg_draw_skeleton				=(1<<11),
	dbg_draw_lchangers				=(1<<12)
};
extern Flags32 dbg_net_Draw_Flags;
#endif

//this is a response tag that server puts in the first byte of response packet.
enum MapSyncResponse
{
	SuccessSync = 0,		// in this case, all is OK :)
	InvalidChecksum = 1,		// in this case, client has corrupted map geometry (checksum error)
	YouHaveOtherMap = 2			// in this case, client has other map
}; //enum MapSyncResponse

