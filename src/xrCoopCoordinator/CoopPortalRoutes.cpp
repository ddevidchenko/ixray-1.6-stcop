#include "CoopPortalRoutes.h"
#include "CoopLanAdmission.h"

#include <algorithm>
#include <charconv>
#include <cstdio>

namespace Multiplayer::Coop
{
bool PortalRoutes::Add(xr_string_view Specification, xr_span<const std::string> Maps)
{
	xr_array<xr_string_view, 3> Fields;
	for (auto& Field : Fields)
	{
		const auto Separator = Specification.find(':');
		if (Separator == Specification.npos)
		{
			return false;
		}
		Field = Specification.substr(0, Separator);
		Specification.remove_prefix(Separator + 1);
	}
	const auto Source = std::ranges::find(Maps, Fields[0]);
	const auto Portal = PortalName::Parse(Fields[1]);
	const auto Destination = std::ranges::find(Maps, Fields[2]);
	u32 Arrival = 0;
	const auto Number = std::from_chars(Specification.data(), Specification.data() + Specification.size(), Arrival);
	if (Source == Maps.end() || Destination == Maps.end() || Source == Destination || !Portal ||
		Number.ec != std::errc{} || Number.ptr != Specification.data() + Specification.size() || !Arrival)
	{
		return false;
	}
	const auto SourceMap = static_cast<u32>(Source - Maps.begin());
	if (std::ranges::any_of(Routes, [&](const Route& Entry) { return Entry.Source == SourceMap && Entry.Portal == *Portal; }))
	{
		return false;
	}
	Routes.push_back({SourceMap, *Portal, static_cast<u32>(Destination - Maps.begin()), Arrival});
	return true;
}

std::size_t PortalRoutes::Dispatch(const Ipc::MapGameplayReply& Reply, xr_span<const MapWorker> Available,
	LanAdmissions& Admissions) const noexcept
{
	const auto Source = Reply.Key.Worker;
	if (!Reply.Capture || Reply.Capture->Count > Ipc::MaxWorkerSurvivors ||
		std::ranges::find(Available, Source) == Available.end())
	{
		return 0;
	}
	std::size_t Accepted = 0;
	for (const auto& Sample : Reply.Capture->Actors())
	{
		if (!Sample.Portal || !Sample.State.Alive)
		{
			continue;
		}
		const auto Route = std::ranges::find_if(Routes, [&](const auto& Entry) {
			return Entry.Source == Source.Map && Entry.Portal == *Sample.Portal;
		});
		if (Route == Routes.end())
		{
			continue;
		}
		const auto Target = std::ranges::find(Available, Route->Destination, &MapWorker::Map);
		const auto& Actor = Sample.Actor;
		const TransferSubject Survivor{Reply.Key.World, Actor.Profile, Actor.Body.LifeId};
		if (Target != Available.end() && Admissions.BeginTransfer(Survivor, {Source, Actor.LeaseGeneration}, Actor.Body, *Target, Route->Arrival))
		{
			++Accepted;
			std::printf("COOP-003 coordinator phase=portal-requested source=%u destination=%u arrival=%u profile=%llu\n",
				Source.Map, Target->Map, Route->Arrival, static_cast<unsigned long long>(Actor.Profile));
			std::fflush(stdout);
		}
	}
	return Accepted;
}
}
