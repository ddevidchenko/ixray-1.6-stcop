#pragma once

#include "../../xrCore/ScalarTypes.h"

namespace Multiplayer::AuthoredAnomaly
{
enum class Reference { Field, Artefact, Patrol };
enum class Error { MissingZone, MissingConfig, LayerCount, Layer, Limits, Force, Fields, Mines, Artefacts, Weights, Patrols };

struct Failure
{
	Error Code;
	u32 Layer = 0;
	bool operator==(const Failure&) const = default;
};

template <class Text, template <class> class List>
struct Definition
{
	using Name = Text;

	struct Artefact
	{
		Text Section;
		u32 Weight = 1;
	};

	struct Layer
	{
		u32 RespawnTries = 2;
		u32 MaxArtefacts = 3;
		f32 ForceXZ = 200.f;
		f32 ForceY = 400.f;
		List<Text> Fields;
		List<Text> Mines;
		List<Artefact> Artefacts;
		List<Text> StartArtefacts;
		List<Text> Patrols;
	};

	List<Layer> Layers;
};
}
