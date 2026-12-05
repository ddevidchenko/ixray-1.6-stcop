#include "StdAfx.h"
#include "Level.h"
#include "../xrEngine/x_ray.h"
#include "../xrEngine/XR_IOConsole.h"

bool CLevel::RunRenderedMapProbe()
{
	Msg("COOP-003 rendered map probe: map=%s phase=missing", m_caClientOptions.c_str());
	pApp->LoadEnd();
	Console->Execute("quit");
	return true;
}
