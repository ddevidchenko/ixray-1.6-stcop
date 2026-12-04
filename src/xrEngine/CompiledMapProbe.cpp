#include "stdafx.h"
#include "CompiledMapProbe.h"
#include "Autotest.h"
#include "CustomHUD.h"
#include "GameMtlLib.h"
#include "IGame_Level.h"
#include "IGame_Persistent.h"
#include "XR_IOConsole.h"
#include "x_ray.h"

extern bool quiting;

namespace CompiledMapProbe
{
namespace
{
constexpr float PreviewDayTime = 12.f * 60.f * 60.f;

// The engine's frame loop expects a menu and the renderer expects a HUD.
class PreviewMenu final : public IMainMenu
{
	void Activate(bool) override {}
	bool IsActive() override { return false; }
	bool CanSkipSceneRendering() override { return false; }
	void DestroyInternal(bool) override {}
	void RegisterPPDraw(CUIWindow*) override {}
	void UnregisterPPDraw(CUIWindow*) override {}
	CDialogHolder* GetDialogHolder() override { return nullptr; }
	void ReloadLegend() override {}
};

class PreviewHud final : public CCustomHUD
{
	void OnDisconnected() override {}
	void OnConnected() override {}
	void RenderActiveItemUI() override {}
	bool RenderActiveItemUIQuery() override { return false; }
	void net_Relcase(CObject*) override {}
	void OnScreenResolutionChanged() override {}
};

class PreviewLevel final : public IGame_Level
{
public:
	explicit PreviewLevel(const shared_str& Map) : Map(Map) {}

	[[nodiscard]] bool Open(u32 LevelId)
	{
		CReaderGuarded Stream(OpenCompiledMap(LevelId));
		if (!Stream || !FindView())
		{
			return false;
		}

		LoadCompiledMapRender(*Stream);
		Device.seqRender.Add(this);
		return true;
	}

	void ApplyView(float FarPlane) const
	{
		Device.vCameraPosition = Eye;
		Device.vCameraDirection = Direction;
		Device.vCameraRight.crossproduct(Fvector().set(0.f, 1.f, 0.f), Direction).normalize();
		Device.vCameraTop.crossproduct(Direction, Device.vCameraRight).normalize();
		Device.mView.build_camera_dir(Eye, Direction, Device.vCameraTop);
		Device.fFOV = 67.f;
		Device.fASPECT = float(Device.TargetHeight) / float(Device.TargetWidth);
		Device.mProject.build_projection(deg2rad(Device.fFOV), Device.fASPECT, Device.fViewportNear, FarPlane);
		Device.CalculateTransforms();
	}

	void LogView() const
	{
		Msg("COOP-002 preview camera: map=%s eye=(%.2f,%.2f,%.2f) direction=(%.2f,%.2f,%.2f)",
			Map.c_str(), Eye.x, Eye.y, Eye.z, Direction.x, Direction.y, Direction.z);
	}

private:
	[[nodiscard]] bool FindView()
	{
		const Fbox& Bounds = ObjectSpace.GetBoundingVolume();
		const Fvector Span = Fvector().sub(Bounds.max, Bounds.min);
		if (!_valid(Span) || Span.x <= 0.f || Span.z <= 0.f || Span.y < 0.f)
		{
			return false;
		}

		constexpr xr_array<float, 5> Fractions{0.5f, 0.35f, 0.65f, 0.2f, 0.8f};
		const xr_array<Fvector, 4> Headings{
			Fvector().set(0.f, -0.12f, 1.f).normalize(),
			Fvector().set(1.f, -0.12f, 0.f).normalize(),
			Fvector().set(0.f, -0.12f, -1.f).normalize(),
			Fvector().set(-1.f, -0.12f, 0.f).normalize()
		};
		const Fvector Down = Fvector().set(0.f, -1.f, 0.f);
		constexpr float ViewRange = 80.f;
		float BestDistance = 0.f;
		for (const float X : Fractions)
		{
			for (const float Z : Fractions)
			{
				Fvector Point = Fvector().set(Bounds.min.x + X * Span.x, Bounds.max.y + 2.f, Bounds.min.z + Z * Span.z);
				collide::rq_result Hit{};
				if (!ObjectSpace.RayPick(Point, Down, Span.y + 4.f, collide::rqtStatic, Hit, nullptr))
				{
					continue;
				}
				Point.y += 2.f - Hit.range;
				for (const Fvector& Heading : Headings)
				{
					const float Distance = ObjectSpace.RayPick(Point, Heading, ViewRange, collide::rqtStatic, Hit, nullptr)
						? Hit.range : ViewRange;
					if (Distance > BestDistance)
					{
						BestDistance = Distance;
						Eye = Point;
						Direction = Heading;
					}
				}
				if (BestDistance >= ViewRange)
				{
					return true;
				}
			}
		}
		return BestDistance > 0.f;
	}

	shared_str name() const override { return Map; }
	void GetLevelInfo(CServerInfo*) override {}
	bool net_Start(const char*, const char*) override { return false; }
	void net_Save(const char*) override {}
	void net_Update() override {}
	shared_str OpenDemoFile(const char*) override { return {}; }
	void net_StartPlayDemo() override {}
	float GetEnvironmentGameDayTimeSec() const override { return PreviewDayTime; }
	void SetEnvironmentGameTimeFactor(const u64&, const float&) override {}
	float GetEnvironmentTimeFactor() const override { return 1.f; }
	void SetEnvironmentTimeFactor(float) override {}
	u64 GetEnvironmentGameTime() const override { return u64(PreviewDayTime * 1000.f); }
	void SpawnItem(const char*, const Fvector&, u32, u16) override {}
	IGame_Patrol* CreatePatrol(const char*) override { return nullptr; }
	void OnEvent(EVENT, u64, u64) override {}

	shared_str Map;
	Fvector Eye{};
	Fvector Direction{};
};

class PreviewSession final : public IGame_Persistent
{
public:
	explicit PreviewSession(xr_string_view RequestedMap)
		: Map(RequestedMap.empty() ? "" : xr_string(RequestedMap.data(), u32(RequestedMap.size())).c_str())
	{
		m_game_params.m_e_game_type = eGameIDNoGame;
		m_pMainMenu = &Menu;
	}

private:
	void OnAppStart() override
	{
		Console->Hide();
		if (!Map.size() || g_dedicated_server || !Autotest::Active() || Engine.External.GetAPI() != ERHI_API_LAYER::D3D11)
		{
			Fail("a map name, -r4 and -autotest are required");
			return;
		}

		g_loading_events.emplace_back(this, &PreviewSession::LoadPreview);
	}

	bool LoadPreview()
	{
		GMLib.Load();
		if (GMLib.GetMaterialID("default") == GAMEMTL_NONE_ID)
		{
			GMLib.Unload();
			Fail("material library is missing its default material");
			return true;
		}
		Environment().load();
		EnvironmentLoaded = true;
		const int LevelId = pApp->Level_ID(Map.c_str(), "1.0", false);
		if (LevelId < 0)
		{
			Fail("compiled map not found");
			return true;
		}

		Hud = xr_make_unique<PreviewHud>();
		Level = xr_make_unique<PreviewLevel>(Map);
		pApp->LoadBegin();
		const bool Loaded = Level->Open(u32(LevelId));
		pApp->LoadEnd();
		if (!Loaded)
		{
			Fail("compiled map or camera collision load failed");
			return true;
		}
		Device.m_pRender->DeferredLoad(false);
		Device.m_pRender->ResourcesDeferredUpload();
		Environment().mods_load();
		Environment().SetGameTime(PreviewDayTime, 1.f);
		OnFrame();
		Level->LogView();
		Msg("COOP-002 preview: status=ready map=%s renderer=r4", Map.c_str());
		return true;
	}

	void OnAppEnd() override
	{
		Level.reset();
		g_pGameLevel = nullptr;
		Hud.reset();
		if (EnvironmentLoaded)
		{
			Environment().unload();
			GMLib.Unload();
		}
	}

	void OnFrame() override
	{
		if (Level)
		{
			Level->ApplyView(Environment().CurrentEnv->far_plane);
			IGame_Persistent::OnFrame();
		}
	}

	void Fail(const char* Reason)
	{
		Msg("COOP-002 preview: status=failed map=%s reason=%s", Map.size() ? Map.c_str() : "<invalid>", Reason);
		quiting = true;
	}

	shared_str Map;
	PreviewMenu Menu;
	xr_unique_ptr<PreviewHud> Hud;
	xr_unique_ptr<PreviewLevel> Level;
	bool EnvironmentLoaded = false;
};
}

IGame_Persistent* CreateSession(xr_string_view Map)
{
	return new PreviewSession(Map);
}
}

