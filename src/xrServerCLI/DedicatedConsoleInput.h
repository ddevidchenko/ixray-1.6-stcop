#pragma once

namespace DedicatedConsoleInput
{
	void Start(bool QuitOnInputClose = false);
	void Stop();
	void HandleLogLine(const xr_string& utf8Text, u32 originalLength);
}

