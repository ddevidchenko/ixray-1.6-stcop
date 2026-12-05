#pragma once

namespace Multiplayer
{
template <class World, class Clocks, class Environment, class Weather>
bool RunWorkerBoundary(World ApplyWorld, Clocks AdvanceClocks, Environment SampleWeather, Weather UpdateWeather)
{
	if (!ApplyWorld())
	{
		return false;
	}
	AdvanceClocks();
	SampleWeather();
	UpdateWeather();
	return true;
}
} // namespace Multiplayer
