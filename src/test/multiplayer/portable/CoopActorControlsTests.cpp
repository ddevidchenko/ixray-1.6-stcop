#include "../../../xrGame/Multiplayer/CoopActorControls.h"

#include <cstdio>
#include <limits>
#include <numbers>

namespace CoopActorControlsTests
{
namespace
{
using namespace Multiplayer;
using namespace Multiplayer::Coop;

constexpr ActorAssignment Assignment{{42, 3, 5}, {{0, 2}, 7}, {11, 6, 2}};
constexpr BaselineBoundary Baseline{8, 24, 0};
constexpr JoinBarrier Barrier{8, 9, 25, 0};
constexpr f32 Pi = std::numbers::pi_v<f32>;

bool Expect(const char* Step, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Step);
	}
	return Passed;
}

bool ApplyReady(ClientCatchUp& CatchUp, JoinIdentity Peer, BaselineBoundary Capture, JoinBarrier Ready)
{
	return CatchUp.ConfirmBaselineApplied(Peer, Capture) && CatchUp.DeclareBarrier(Peer, Ready) &&
		CatchUp.CompleteBarrier(Peer, Ready, 1, []() noexcept { return true; });
}

bool CheckReadiness()
{
	ActorControls Controls;
	ClientCatchUp CatchUp(Assignment.Peer, Baseline);
	bool Ok = Expect("selecting a body does not enable input", Controls.Select(Assignment, Baseline.BaselineId) &&
		!Controls.IsBound() && !Controls.Bind(Assignment, Barrier, CatchUp) && !Controls.Capture(CatchUp, 3, {127}, 0, 0));
	Ok &= Expect("a baseline and a declared barrier do not grant control before the barrier is applied",
		CatchUp.ConfirmBaselineApplied(Assignment.Peer, Baseline) && CatchUp.DeclareBarrier(Assignment.Peer, Barrier) &&
		!Controls.Bind(Assignment, Barrier, CatchUp) &&
		!CatchUp.CompleteBarrier(Assignment.Peer, Barrier, 1, []() noexcept { return false; }) &&
		!Controls.Bind(Assignment, Barrier, CatchUp));
	Ok &= Expect("applying the matching barrier enables the selected body only",
		CatchUp.CompleteBarrier(Assignment.Peer, Barrier, 2, []() noexcept { return true; }) &&
		Controls.Bind(Assignment, Barrier, CatchUp));
	auto OtherBody = Assignment;
	++OtherBody.Body.Generation;
	auto OtherLease = Assignment;
	++OtherLease.Lease.Generation;
	auto OtherPeer = Assignment;
	++OtherPeer.Peer.ConnectionEpoch;
	Ok &= Expect("a stale body generation, a mismatched lease, another connection and a stale barrier cannot take control",
		!Controls.Bind(OtherBody, Barrier, CatchUp) && !Controls.Bind(OtherLease, Barrier, CatchUp) &&
		!Controls.Bind(OtherPeer, Barrier, CatchUp) && !Controls.Bind(Assignment, {8, 8, 25, 0}, CatchUp));
	const auto First = Controls.Capture(CatchUp, 29, {127, -127, static_cast<u16>(HeldButton::Crouch)}, Pi / 2, -Pi / 4);
	Ok &= Expect("captured movement contains only intent and the granted identity",
		First && First->Assignment == Assignment && First->Command == UserCommand{
			0, 29, 127, -127, 16384, -8192, static_cast<u16>(HeldButton::Crouch)});
	Ok &= Expect("binding the same readiness result preserves command serials",
		Controls.Select(Assignment, Baseline.BaselineId) && Controls.Bind(Assignment, Barrier, CatchUp));
	const auto Second = Controls.Capture(CatchUp, 30, {}, -Pi / 2, Pi);
	Ok &= Expect("idle input emits neutral axes with wrapped yaw and clamped pitch",
		Second && Second->Command == UserCommand{1, 30, 0, 0, 49152, 16384, 0});
	Ok &= Expect("input outside the wire contract cannot consume a command serial",
		!Controls.Capture(CatchUp, 31, {}, std::numeric_limits<f32>::quiet_NaN(), 0) &&
		!Controls.Capture(CatchUp, 31, {-128, 0, 0}, 0, 0) &&
		!Controls.Capture(CatchUp, 31, {0, 0, 0x8000}, 0, 0));
	const auto Third = Controls.Capture(CatchUp, 32, {}, 0, 0);
	Ok &= Expect("failed samples leave sequencing intact", Third && Third->Command.Sequence == 2);
	return Ok;
}

bool CheckRebaseAndTeardown()
{
	ActorControls Controls;
	ClientCatchUp CatchUp(Assignment.Peer, Baseline);
	bool Ok = Expect("an old connection's catch-up state cannot confirm readiness",
		Controls.Select(Assignment, Baseline.BaselineId));
	constexpr JoinIdentity Previous{42, 3, 4};
	ClientCatchUp Stale(Previous, Baseline);
	Ok &= ApplyReady(Stale, Previous, Baseline, Barrier) && !Controls.Bind(Assignment, Barrier, Stale);
	Ok &= ApplyReady(CatchUp, Assignment.Peer, Baseline, Barrier) && Controls.Bind(Assignment, Barrier, CatchUp);
	const auto First = Controls.Capture(CatchUp, 30, {}, 0, 0);
	Ok &= First && First->Command.Sequence == 0;
	constexpr BaselineBoundary Replacement{10, 28, 0};
	constexpr JoinBarrier ReplacementBarrier{10, 11, 29, 0};
	Ok &= Expect("rebasing the capture immediately makes the old readiness unusable",
		CatchUp.Rebase(Assignment.Peer, Replacement) && !Controls.Capture(CatchUp, 32, {127}, 0, 0) &&
		!Controls.Bind(Assignment, Barrier, CatchUp));
	Ok &= Controls.Select(Assignment, Replacement.BaselineId) && ApplyReady(CatchUp, Assignment.Peer, Replacement, ReplacementBarrier) &&
		Controls.Bind(Assignment, ReplacementBarrier, CatchUp);
	const auto Second = Controls.Capture(CatchUp, 33, {}, 0, 0);
	Ok &= Expect("the replacement capture keeps the existing body sequence", Second && Second->Command.Sequence == 1);

	auto NewLife = Assignment;
	++NewLife.Body.LifeId;
	++NewLife.Body.Generation;
	Controls.RetireBody(Assignment.Body);
	Ok &= Expect("retirement clears readiness before object ID reuse",
		!Controls.IsBound() && !Controls.Bind(Assignment, ReplacementBarrier, CatchUp) &&
		!Controls.Select(Assignment, 11) && !Controls.Capture(CatchUp, 34, {127}, 0, 0));
	Ok &= Expect("a previously applied barrier does not authorize a new body on the same connection",
		!Controls.Select(NewLife, Replacement.BaselineId) && Controls.Select(NewLife, 11) &&
		!Controls.Bind(NewLife, ReplacementBarrier, CatchUp) && !Controls.Bind(Assignment, ReplacementBarrier, CatchUp));

	Controls.Clear();
	Ok &= Expect("level teardown clears the target and blocks stale readiness retransmission",
		!Controls.Selected() && !Controls.IsBound() && !Controls.Bind(NewLife, ReplacementBarrier, CatchUp));
	return Ok;
}
}

bool Run()
{
	const bool Readiness = CheckReadiness();
	if (!CheckRebaseAndTeardown() || !Readiness)
	{
		return false;
	}
	std::puts("Co-op actor controls checks passed");
	return true;
}
}
