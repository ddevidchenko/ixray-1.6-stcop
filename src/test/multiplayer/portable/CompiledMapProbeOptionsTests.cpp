#include "../../../xrEngine/CompiledMapProbeOptions.h"

#include <cstdio>

int main()
{
	using CompiledMapProbe::RequestedMap;
	constexpr xr_string_view ValidCordon = "xrEngine.exe -r4 -compiled_map_probe=l01_escape -autotest";
	constexpr xr_string_view ValidMarsh = "xrEngine.exe	-compiled_map_probe=k00_marsh -autotest";
	bool Passed = RequestedMap(ValidCordon) == std::optional<xr_string_view>{"l01_escape"} &&
		RequestedMap(ValidMarsh) == std::optional<xr_string_view>{"k00_marsh"} &&
		!RequestedMap("xrEngine.exe -start server(l01_escape/single/alife/new)") &&
		!RequestedMap("\"C:/example -compiled_map_probe=k00_marsh/test.exe\" -r4") &&
		!RequestedMap("-other=-compiled_map_probe=k00_marsh") &&
		!RequestedMap("-compiled_map_probe_extra=k00_marsh");

	for (const xr_string_view Input : {
		"-compiled_map_probe",
		"-compiled_map_probe=",
		"-compiled_map_probe=../k00_marsh",
		"-compiled_map_probe=CORDON",
		"-compiled_map_probe=k00_marsh -compiled_map_probe=l01_escape",
		"-compiled_map_probe=l01_escape -start server(l01_escape/single/alife/new)",
		"-load save -compiled_map_probe=l01_escape",
		"-compiled_map_probe=l01_escape -autotest_cmd help",
		"-compiled_map_probe=l01_escape -autotest_post_cmd save probe",
		"-compiled_map_probe=abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyzabcdefghijkl"
	})
	{
		const auto Map = RequestedMap(Input);
		if (!Map || !Map->empty())
		{
			std::fprintf(stderr, "Expected invalid preview request: %.*s\n", int(Input.size()), Input.data());
			Passed = false;
		}
	}

	if (!Passed)
	{
		std::fputs("Compiled map preview option contract failed\n", stderr);
		return 1;
	}
	std::puts("Compiled map preview option checks passed");
	return 0;
}

