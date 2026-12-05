#pragma once

namespace Multiplayer
{
template <class World, class Clocks, class Environment, class Weather, class Emission>
bool RunWorkerBoundary(World ApplyWorld, Clocks AdvanceClocks, Environment SampleWeather, Weather UpdateWeather, Emission UpdateEmission)
{
	if (!ApplyWorld())
	{
		return false;
	}
	AdvanceClocks();
	SampleWeather();
	UpdateWeather();
	UpdateEmission();
	return true;
}
} // namespace Multiplayer
