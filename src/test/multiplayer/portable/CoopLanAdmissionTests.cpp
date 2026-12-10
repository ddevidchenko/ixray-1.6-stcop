#include "CoopLanAdmission.h"
#include "CoopMapMessages.h"

#include <algorithm>
#include <cstdio>

namespace CoopLanAdmissionTests
{
namespace
{
using namespace Multiplayer;
using namespace Multiplayer::Coop;
using Wire::AdmissionRejectReason;

constexpr WorldIdentity World{721, 4};
constexpr MapWorker Source{0, 3};
constexpr MapLease Lease{Source, 1};
constexpr TransportPeer A{27, 11}, B{28, 12}, ReusedA{27, 13};
const Ipc::SnapshotPayload Snapshot{1, 7, 42};

bool Expect(const char* Step, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Step);
	}
	return Passed;
}

std::optional<LanReply> Join(LanAdmissions& Admissions, TransportPeer Peer, LanJoinKey Key, u32 Sequence = 1,
	Wire::CompatibilityId Content = {}, Wire::CompatibilityId Rules = LanAdmissionRules)
{
	xr_array<u8, Wire::MaxMessageSize> Bytes;
	const auto Size = Wire::EncodeClientHello({Sequence, {}, Content, Rules, "Same display name", Key}, Bytes);
	return Size ? Admissions.Receive(Peer, xr_span(Bytes).first(*Size)) : std::nullopt;
}

bool Rejected(const std::optional<LanReply>& Reply, TransportPeer Peer, u32 Sequence, AdmissionRejectReason Reason)
{
	return Reply && Reply->Peer == Peer && Reply->Message == decltype(Reply->Message){Wire::AdmissionReject{Sequence, Reason}};
}

bool Granted(const std::optional<LanReply>& Reply, TransportPeer Peer, const LanGrant& Grant)
{
	return Reply && Reply->Peer == Peer && Reply->Message == decltype(Reply->Message){Grant};
}

std::optional<WorkerCommand> BeginInitial(LanAdmissions& Admissions)
{
	const auto Request = Admissions.BeginWorkerCommand(Source);
	return Request ? std::optional(Request->Command) : std::nullopt;
}

bool CheckBinding()
{
	LanAdmissions Admissions(World, Source, Snapshot);
	constexpr TransferSubject First{World, 1, 1}, Second{World, 2, 1};
	bool Ok = Expect("the co-op rules tag and a nonzero run key are required before reserving a life",
		Rejected(Join(Admissions, A, {1}, 6, {}, {}), A, 6, AdmissionRejectReason::IncompatibleRules) &&
		Rejected(Join(Admissions, A, {}, 7), A, 7, AdmissionRejectReason::CredentialsRejected) &&
		!BeginInitial(Admissions));
	Ok &= Expect("unconfigured co-op rejects a guest that requires a specific content pack before allocating a life",
		Rejected(Join(Admissions, A, {1}, 8, {0x21}), A, 8, AdmissionRejectReason::IncompatibleContent) &&
		!Admissions.WorkerFor(A) && !BeginInitial(Admissions));

	Ok &= Expect("a hello reserves the life but cannot grant it before the worker reply", !Join(Admissions, A, {1}));
	const auto Request = Admissions.BeginWorkerCommand(Source);
	const auto Command = Request ? std::optional(Request->Command) : std::nullopt;
	if (!Expect("the coordinator dispatches one initial activation with a server-owned life, map lease, and snapshot",
		Command && Command->Subject == First && Command->Lease == Lease && Command->Operation == WorkerOperation::Activate &&
		!Command->Transfer && !Command->Arrival && Command->Snapshot && std::ranges::equal(Request->Snapshot, Snapshot)))
	{
		return false;
	}
	Ok &= Expect("repeating hello before activation does not start another worker request",
		!Join(Admissions, A, {1}, 2) && !BeginInitial(Admissions));
	Ok &= Expect("the same peer cannot reserve a second profile",
		Rejected(Join(Admissions, A, {2}, 3), A, 3, AdmissionRejectReason::InvalidState));
	Ok &= Expect("a second peer cannot claim the pending life",
		Rejected(Join(Admissions, B, {1}, 6), B, 6, AdmissionRejectReason::CredentialsRejected));
	Ok &= Expect("a distinct profile can reserve an activation without waiting for the current worker reply",
		!Join(Admissions, B, {2}) && !BeginInitial(Admissions));
	auto Wrong = *Command;
	++Wrong.Lease.Generation;
	Ok &= Expect("a stale lease or another worker cannot grant the reserved life",
		!Admissions.CompleteWorkerCommand({Source.Map, Source.Incarnation + 1}, {{*Command, true, 0}, {}}) &&
		!Admissions.CompleteWorkerCommand(Source, {{Wrong, true, 0}, {}}) &&
		!Admissions.CompleteWorkerCommand(Source, {{*Command, false, 0}, {}}) &&
		!Admissions.CompleteWorkerCommand(Source, {{*Command, true, 0}, {42}}) && !BeginInitial(Admissions));

	const auto Confirmed = Admissions.CompleteWorkerCommand(Source, {{*Command, true, 0}, {}});
	Ok &= Expect("the acknowledgement grants the intended life on the original connection",
		Confirmed && Granted(*Confirmed, A, {First, Lease, 11, 2}));
	Ok &= Expect("the exact original request after activation returns the same binding",
		Granted(Join(Admissions, A, {1}), A, {First, Lease, 11, 1}));
	const auto Other = BeginInitial(Admissions);
	if (!Expect("only the distinct profile is scheduled next", Other && Other->Subject == Second && Other->Lease == Lease))
	{
		return false;
	}
	const auto OtherConfirmed = Admissions.CompleteWorkerCommand(Source, {{*Other, true, 0}, {}});
	Ok &= Expect("two different profiles have distinct lives and both finish on the worker",
		OtherConfirmed && Granted(*OtherConfirmed, B, {Second, Lease, 12, 1}) && !BeginInitial(Admissions));
	Ok &= Expect("the second peer still cannot claim the first live survivor",
		Rejected(Join(Admissions, B, {1}), B, 1, AdmissionRejectReason::InvalidState) &&
		Rejected(Join(Admissions, {99, 14}, {1}), {99, 14}, 1, AdmissionRejectReason::CredentialsRejected));

	Admissions.Disconnect(A);
	Ok &= Expect("a reconnect gets a fresh connection epoch with the same live survivor and lease",
		Granted(Join(Admissions, ReusedA, {1}), ReusedA, {First, Lease, 13, 1}) && !BeginInitial(Admissions));
	Admissions.Disconnect(A);
	Ok &= Expect("disconnect from a stale transport generation cannot release the current binding",
		Granted(Join(Admissions, ReusedA, {1}), ReusedA, {First, Lease, 13, 1}) &&
		Rejected(Join(Admissions, {99, 14}, {1}), {99, 14}, 1, AdmissionRejectReason::CredentialsRejected));
	return Ok;
}

bool CheckPinnedContent()
{
	constexpr Wire::CompatibilityId Content{0x42}, OtherContent{0x43};
	constexpr Wire::CompatibilityId ContentRules{'C', 'O', 'O', 'P', 4};
	constexpr Wire::CompatibilityId PreviousContentRules{'C', 'O', 'O', 'P', 2};
	LanAdmissions Admissions(World, Source, Snapshot, {}, Content);
	bool Ok = Expect("missing and different content are rejected before reserving a survivor or sending a worker command",
		Rejected(Join(Admissions, A, {1}), A, 1, AdmissionRejectReason::IncompatibleContent) &&
		Rejected(Join(Admissions, A, {1}, 2, OtherContent, ContentRules), A, 2, AdmissionRejectReason::IncompatibleContent) &&
		!Admissions.WorkerFor(A) && !BeginInitial(Admissions));
	Ok &= Expect("a hello using the old rules cannot claim to have passed the content check",
		Rejected(Join(Admissions, A, {1}, 3, Content, PreviousContentRules), A, 3, AdmissionRejectReason::IncompatibleRules) &&
		!BeginInitial(Admissions));
	Ok &= Expect("matching content allows the next hello on the same connection to proceed",
		!Join(Admissions, A, {1}, 4, Content, ContentRules));
	const auto Command = BeginInitial(Admissions);
	constexpr TransferSubject First{World, 1, 1};
	if (!Expect("only the compatible hello reserved the first survivor", Command && Command->Subject == First))
	{
		return false;
	}
	const auto Confirmed = Admissions.CompleteWorkerCommand(Source, {{*Command, true, 0}, {}});
	Ok &= Expect("the compatible survivor receives its normal grant",
		Confirmed && Granted(*Confirmed, A, {First, Lease, 11, 4}));
	Admissions.Disconnect(A);
	Ok &= Expect("a mismatched reconnect cannot take over an existing survivor",
		Rejected(Join(Admissions, ReusedA, {1}, 5, OtherContent, ContentRules),
			ReusedA, 5, AdmissionRejectReason::IncompatibleContent) &&
		!Admissions.WorkerFor(ReusedA) && !BeginInitial(Admissions));
	Ok &= Expect("a compatible reconnect recovers the same life and lease",
		Granted(Join(Admissions, ReusedA, {1}, 6, Content, ContentRules), ReusedA, {First, Lease, 13, 6}) &&
		!BeginInitial(Admissions));
	return Ok;
}

bool CheckDisconnectAndCapacity()
{
	LanAdmissions Admissions(World, Source, Snapshot);
	(void)Join(Admissions, A, {1});
	const auto Command = BeginInitial(Admissions);
	if (!Command)
	{
		return false;
	}
	Admissions.Disconnect(A);
	const auto Confirmed = Admissions.CompleteWorkerCommand(Source, {{*Command, true, 0}, {}});
	bool Ok = Expect("an activation completed after disconnect is retained without sending to the departed peer",
		Confirmed && !*Confirmed &&
		Granted(Join(Admissions, ReusedA, {1}), ReusedA, {Command->Subject, Lease, 13, 1}) && !BeginInitial(Admissions));
	for (u32 Index = 2; Index <= MaxLanSurvivors; ++Index)
	{
		Ok &= !Join(Admissions, {100 + Index, 100 + Index}, {static_cast<u8>(Index)});
	}
	constexpr TransportPeer Overflow{2000, 2000};
	Ok &= Expect("the cap covers both reserved and live survivors",
		Rejected(Join(Admissions, Overflow, {99}), Overflow, 1, AdmissionRejectReason::ServerFull));
	Admissions.Disconnect({102, 102});
	Ok &= Expect("a disconnected request that never reached the pipe releases its reservation",
		!Join(Admissions, Overflow, {99}));
	const auto Next = BeginInitial(Admissions);
	Ok &= Expect("reusing a released slot cannot put the newest profile ahead of other queued peers",
		Next && Next->Subject.Profile == 3);
	return Ok;
}

bool CheckReconnectDuringActivation()
{
	LanAdmissions Admissions(World, Source, Snapshot);
	(void)Join(Admissions, A, {1});
	const auto Command = BeginInitial(Admissions);
	if (!Command)
	{
		return false;
	}
	Admissions.Disconnect(A);
	bool Ok = Expect("a returning peer can attach to the same in-flight activation",
		!Join(Admissions, ReusedA, {1}, 9) && !BeginInitial(Admissions));
	Admissions.Disconnect(A);
	const EntityRef Body{14, 15, Command->Subject.Life};
	const EntityRef WrongLife{14, 15, Command->Subject.Life + 1};
	Ok &= Expect("a worker receipt for a different life cannot provide the playable body",
		!Admissions.CompleteWorkerCommand(Source, {{*Command, true, 0, WrongLife}, {}}) &&
		!Admissions.BodyFor(ReusedA) && !BeginInitial(Admissions));
	const auto Confirmed = Admissions.CompleteWorkerCommand(Source, {{*Command, true, 0, Body}, {}});
	Ok &= Expect("a delayed worker receipt grants only the current connection generation",
		Confirmed && Granted(*Confirmed, ReusedA, {Command->Subject, Lease, 13, 9}) &&
		Admissions.BodyFor(ReusedA) == Body && !Admissions.BodyFor(A) &&
		!Admissions.CompleteWorkerCommand(Source, {{*Command, true, 0}, {}}) && !BeginInitial(Admissions));
	return Ok;
}

bool CheckWorkerUnavailable()
{
	LanAdmissions Admissions(World, Source, Snapshot);
	(void)Join(Admissions, A, {1});
	const auto First = BeginInitial(Admissions);
	if (!First || !Admissions.CompleteWorkerCommand(Source, {{*First, true, 0, EntityRef{14, 15, 1}}, {}}))
	{
		return false;
	}
	(void)Join(Admissions, B, {2});
	const auto Pending = BeginInitial(Admissions);
	if (!Pending)
	{
		return false;
	}
	xr_array<TransportPeer, MaxLanSurvivors> Peers;
	const auto Count = Admissions.DisableWorker(Source, Peers);
	Admissions.WorkerStopped(Source);
	return Expect("the unavailable map releases its live and queued peers and rejects late activations and rejoin attempts",
		Count == 2 && Peers[0] == A && Peers[1] == B && !Admissions.BodyFor(A) && !BeginInitial(Admissions) &&
		!Admissions.CompleteWorkerCommand(Source, {{*Pending, true, 0, EntityRef{16, 17, 1}}, {}}) &&
		Rejected(Join(Admissions, ReusedA, {1}, 9), ReusedA, 9, AdmissionRejectReason::ServerBusy) &&
		!BeginInitial(Admissions) && Admissions.DisableWorker(Source, Peers) == 0);
}

bool CheckGrantCodec()
{
	constexpr LanGrant Grant{{World, 19, 9}, {{17, 81}, 92}, 55, 33};
	xr_array<u8, Wire::MaxMessageSize> Bytes{};
	const auto Size = EncodeLanGrant(Grant, Bytes);
	if (!Expect("the grant round-trips the full survivor, connection, and map lease",
		Size && DecodeLanGrant(xr_span(Bytes).first(*Size)) == Grant))
	{
		return false;
	}
	auto Invalid = Grant;
	Invalid.Lease.Generation = 0;
	return Expect("zero leases and truncated grants cannot be sent or accepted",
		!EncodeLanGrant(Invalid, Bytes) && !DecodeLanGrant(xr_span(Bytes).first(*Size - 1)));
}
bool CheckPlayableMessages()
{
	const LanGrant Grant{{World, 19, 9}, {{17, 81}, 92}, 55, 33};
	const LanMapAssignment Assignment{Grant, {14, 7, 9}, "mp_source", "1.0"};
	xr_array<u8, Wire::MaxMessageSize> Bytes;
	const auto Written = EncodeLanMapAssignment(Assignment, Bytes);
	const auto Decoded = Written ? DecodeLanMapAssignment(xr_span(Bytes).first(*Written)) : std::nullopt;
	bool Passed = Expect("playable assignment round-trips the worker scoped lease, body, map and version",
		Decoded && Decoded->Grant == Grant && Decoded->Body == Assignment.Body &&
		Decoded->MapName == "mp_source" && Decoded->MapVersion == "1.0");
	if (Written)
	{
		const auto Packet = xr_span(Bytes).first(*Written);
		Passed &= Expect("playable assignment requires exact framing and a distinct message kind",
			!DecodeLanMapAssignment(Packet.first(Packet.size() - 1)) && !DecodeLanGrant(Packet));
	}
	auto Invalid = Assignment;
	Invalid.MapName = "../other";
	Passed &= Expect("a map name cannot embed a path", !EncodeLanMapAssignment(Invalid, Bytes));
	Invalid = Assignment;
	++Invalid.Body.LifeId;
	Passed &= Expect("the assignment body must belong to the granted life", !EncodeLanMapAssignment(Invalid, Bytes));
	const Wire::ServerJoinBarrier Ready{Assignment.Peer(), 4, {7, 9, 12, 14}};
	const auto ReadySize = EncodeCoopControlReady(Ready, Bytes);
	const auto Control = ReadySize ? DecodeCoopControlReady(xr_span(Bytes).first(*ReadySize)) : std::nullopt;
	Passed &= Expect("input readiness is distinct from barrier declaration and acknowledgement",
		Control && Control->Identity == Ready.Identity && Control->Barrier == Ready.Barrier &&
		!Wire::DecodeServerJoinBarrier(xr_span(Bytes).first(*ReadySize)) &&
		!Wire::DecodeReadyAcknowledgement(xr_span(Bytes).first(*ReadySize)));
	return Passed;
}

}

bool Run()
{
	const bool Binding = CheckBinding();
	const bool PinnedContent = CheckPinnedContent();
	const bool Disconnect = CheckDisconnectAndCapacity();
	const bool Reconnect = CheckReconnectDuringActivation();
	if (!CheckGrantCodec() || !CheckPlayableMessages() || !CheckWorkerUnavailable() || !Binding || !PinnedContent || !Disconnect || !Reconnect)
	{
		return false;
	}
	std::puts("Co-op LAN admission checks passed");
	return true;
}
}
