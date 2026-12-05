#include "StdAfx.h"
#include "Level.h"
#include "../xrEngine/x_ray.h"
#include "../xrEngine/XR_IOConsole.h"

bool CLevel::RunActorPresentationProbe()
{
	Msg("COOP-003 actor presentation: map=%s phase=missing", m_caClientOptions.c_str());
	xrLogger::FlushLog();
	pApp->LoadEnd();
	Console->Execute("quit");
	return true;
}
