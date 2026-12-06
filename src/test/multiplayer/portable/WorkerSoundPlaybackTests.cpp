#include "../../../xrGame/Multiplayer/StalkerAuthority.h"
#include "../../../xrGame/Multiplayer/WorkerCombatScores.h"
#include "../../../xrGame/Multiplayer/WorkerMonsterTicks.h"
#include "../../../xrGame/Multiplayer/WorkerSoundPlayback.h"
#include "../../../xrSound/SoundEventQueue.h"
#include "../../../xrSound/WorkerSoundTimeline.h"

#include <cstdio>
#include <vector>

namespace WorkerSoundPlaybackTests
{
namespace
{
using namespace Multiplayer;
using namespace std::chrono_literals;
using Driver = WorkerFixedTickDriver;
constexpr Driver::TimePoint Start{};
constexpr auto NoOp = [](u64) { return true; };

bool Expect(const char* Detail, bool Passed)
{
	if (!Passed)
	{
		std::fprintf(stderr, "%s\n", Detail);
	}
	return Passed;
}

bool CheckSoundTiming()
{
	SoundPlaybackTiming Cue{25, 30};
	bool Correct = !Cue.Due(20) && Cue.Due(40);
	Correct &= !Cue.StartOnWorker(20);
	Correct &= !Cue.WorkerExpired(40);
	Correct &= Cue.StartOnWorker(40) && Cue.Started;
	Correct &= !Cue.StartOnWorker(40) && !Cue.StartOnWorker(60);
	Correct &= !Cue.WorkerExpired(44) && Cue.WorkerExpired(45);
	constexpr u64 LateMapTime = static_cast<u64>(u32(-1)) + 6;
	SoundPlaybackTiming LongRunning{LateMapTime, LateMapTime + 1};
	Correct &= LongRunning.StartOnWorker(LateMapTime + 8);
	Correct &= !LongRunning.WorkerExpired(LateMapTime + 8) && LongRunning.WorkerExpired(LateMapTime + 9);
	return Expect("a short sound starts once and retains its full lifetime from playback, including past 32-bit time", Correct);
}

bool CheckWorkerVoiceLifetime()
{
	using enum WorkerSoundPlaybackEvent;
	WorkerSoundTimeline Voice;
	constexpr u64 Request = u64{1} << 34;
	Voice.Restart(Request, 25, false);
	bool Passed = Expect("a delayed one-shot starts on the first due tick and keeps its full duration",
		Voice.Advance(Request + 20, 5) == None && Voice.Advance(Request + 40, 5) == Pulse &&
		Voice.Advance(Request + 40, 5) == None && Voice.Elapsed(Request + 44) == 4 &&
		Voice.Advance(Request + 44, 5) == None && Voice.Advance(Request + 45, 5) == Finished &&
		Voice.Advance(Request + 60, 5) == None);

	Voice.Restart(Request, 0, true);
	Passed &= Expect("a loop keeps a simulation-time pulse interval after its clip length",
		Voice.Advance(Request + 20, 100) == Pulse && Voice.Advance(Request + 500, 100) == None &&
		Voice.Advance(Request + 520, 100) == Pulse && Voice.Advance(Request + 521, 100) == None &&
		Voice.Advance(Request + 1020, 100) == Pulse);
	Voice.Restart(Request + 1020, 10, true);
	Passed &= Expect("rewinding clears the previous pulse schedule and starts a new delay",
		Voice.Advance(Request + 1020, 100) == None && Voice.Advance(Request + 1040, 100) == Pulse &&
		Voice.Elapsed(Request + 1040) == 0);
	Voice.Restart(Request + 1040, 5, true);
	Voice.Stop();
	Passed &= Expect("a stopped voice has no pulse or elapsed playback", Voice.Advance(Request + 1060, 100) == None &&
		Voice.Elapsed(Request + 1060) == 0);

	Voice.Restart(Request, 0, false);
	Passed &= Expect("a tail attached during playback extends the simulation deadline",
		Voice.Advance(Request + 20, 20) == Pulse && Voice.Advance(Request + 40, 40) == None &&
		Voice.Advance(Request + 60, 40) == Finished);
	return Passed;
}

struct SoundEvent
{
	u64 Time;
	bool Start;

	bool operator==(const SoundEvent&) const = default;
};

std::vector<SoundEvent> SampleFrames(const std::vector<std::chrono::milliseconds>& Frames, bool& Correct)
{
	Driver TickDriver(Start);
	const auto& Authority = TickDriver.Authority();
	WorkerSoundClock Clock;
	std::vector<SoundEvent> Events;
	std::optional<SoundPlaybackTiming> Cue;
	for (const auto Frame : Frames)
	{
		const auto Result = TickDriver.Advance(Start + Frame, false, NoOp, [&](u64 Tick) {
			Correct &= !Clock.AdvancePose(Authority, Tick);
			if (Tick == 1)
			{
				const auto Request = Clock.Now(&Authority);
				Cue = SoundPlaybackTiming{Request + 5, Request + 10};
			}
			return true;
		}, NoOp, [](u64, u32) { return true; }, [&](u64 Tick) {
			Correct &= !Clock.AdvancePose(Authority, Tick + 1);
			if (const auto Time = Clock.AdvancePose(Authority, Tick))
			{
				Correct &= !Clock.AdvancePose(Authority, Tick);
				if (Cue && Cue->WorkerExpired(*Time))
				{
					Events.push_back({*Time, false});
					Cue.reset();
				}
				if (Cue && Cue->StartOnWorker(*Time))
				{
					Events.push_back({*Time, true});
				}
			}
			return true;
		}, [&](u64 Tick) {
			Correct &= !Clock.AdvancePose(Authority, Tick);
			return true;
		}, NoOp, NoOp);
		Correct &= Result.has_value();
	}
	Correct &= Clock.Now(&Authority) == 80;
	return Events;
}

bool CheckCatchUp()
{
	bool Correct = true;
	const auto Partitioned = SampleFrames({2ms, 19ms, 20ms, 45ms, 60ms, 80ms}, Correct);
	const auto CatchUp = SampleFrames({80ms}, Correct);
	return Expect("catch-up and partitioned frames start and retire the same sound in the same pose ticks",
		Correct && Partitioned == CatchUp && CatchUp == std::vector<SoundEvent>{{40, true}, {60, false}});
}

bool CheckWorkerVoiceRegistration()
{
	bool Correct = true;
	const auto Sample = [&](const std::vector<std::pair<std::chrono::milliseconds, bool>>& Frames) {
		Driver TickDriver(Start);
		WorkerSoundTimeline Voice;
		SoundEventQueue<std::vector<SoundEvent>> Pulses;
		Pulses.Reset(SoundEventDispatchPass::FixedTick);
		std::vector<SoundEvent> Registered;
		for (const auto& [Time, Paused] : Frames)
		{
			const auto Result = TickDriver.Advance(Start + Time, Paused, NoOp, [&](u64 Tick) {
				const u64 Now = Tick * Driver::TickMilliseconds;
				return RunWorkerStalkerDecisions([] {}, [&] {
					if (Voice.Advance(Now, 5) == WorkerSoundPlaybackEvent::Pulse)
					{
						Pulses.Push({Now, true});
					}
					Pulses.Drain(SoundEventDispatchPass::FixedTick, [&](const std::vector<SoundEvent>& Batch) {
						Registered.insert(Registered.end(), Batch.begin(), Batch.end());
					});
				}, [] {}, [] { return true; }, [] {}, [] {});
			}, NoOp, [](u64, u32) { return true; }, [&](u64 Tick) {
				if (Tick == 1)
				{
					Voice.Restart(Tick * Driver::TickMilliseconds, 0, false);
				}
				return true;
			}, NoOp, NoOp, NoOp);
			Correct &= Result.has_value();
		}
		Correct &= TickDriver.CompletedTick() == 3;
		return Registered;
	};
	const auto Partitioned = Sample({{20ms, false}, {40ms, false}, {60ms, false}});
	const auto CatchUp = Sample({{60ms, false}});
	const auto Paused = Sample({{20ms, false}, {5s, true}, {9s, false}, {9040ms, false}});
	return Expect("a short voice plays once at registration with no audio updates across catch-up and pause",
		Correct && CatchUp == std::vector<SoundEvent>{{40, true}} && Partitioned == CatchUp && Paused == CatchUp);
}

bool CheckPausedDeathSound()
{
	Driver TickDriver(Start);
	const auto& Authority = TickDriver.Authority();
	WorkerSoundClock Clock;
	std::optional<SoundPlaybackTiming> DeathSound;
	std::vector<SoundEvent> Events;
	bool Correct = !Clock.AdvancePose(Authority, 1) && Clock.Now(nullptr) == 0;
	const auto Advance = [&](std::chrono::milliseconds Time, bool Paused, bool Solve) {
		return TickDriver.Advance(Start + Time, Paused, NoOp, NoOp, NoOp, [=](u64, u32 Substep) {
			return Substep != PhysicsSubsteps || Solve;
		}, [&](u64 Tick) {
			if (const auto Now = Clock.AdvancePose(Authority, Tick))
			{
				if (DeathSound && DeathSound->StartOnWorker(*Now))
				{
					Events.push_back({*Now, true});
				}
			}
			return true;
		}, NoOp, [&](u64 Tick) {
			if (Tick == 1)
			{
				const u64 Request = Clock.Now(&Authority);
				DeathSound = SoundPlaybackTiming{Request, Request + 25};
				Correct &= !Clock.AdvancePose(Authority, Tick);
			}
			return true;
		}, NoOp);
	};

	(void)Advance(20ms, false, true);
	(void)Advance(120ms, true, true);
	(void)Advance(220ms, false, true);
	Correct &= Clock.Now(&Authority) == 20 && DeathSound && !DeathSound->Started && Events.empty();
	(void)Advance(240ms, false, true);
	(void)Advance(260ms, false, false);
	return Expect("a death cue waits for the next solved pose and pause and failed physics cannot advance playback",
		Correct && DeathSound && DeathSound->EarliestStart == 20 && DeathSound->RetireAt == 65 &&
		Events == std::vector<SoundEvent>{{40, true}} && Clock.Now(&Authority) == 40);
}

bool CheckWorkerSoundSources()
{
	return Expect("ready authorities service the sounds of living creatures and corpses until the life retires",
		CanServiceWorkerCreatureSound(StalkerRole::Authority, true, false) &&
		!CanServiceWorkerCreatureSound(StalkerRole::Authority, true, true) &&
		!CanServiceWorkerCreatureSound(StalkerRole::Authority, false, false) &&
		!CanServiceWorkerCreatureSound(StalkerRole::Replica, true, false) &&
		!CanServiceWorkerCreatureSound(StalkerRole::Inactive, true, false));
}

struct SoundVisit
{
	u64 Tick;
	u16 Id;

	bool operator==(const SoundVisit&) const = default;
};

bool CheckCreatureSoundPass()
{
	Driver TickDriver(Start);
	const auto& Authority = TickDriver.Authority();
	WorkerCreatureSoundPass Pass;
	std::vector<WorkerCombatant> Sources;
	std::vector<SoundVisit> Visits;
	bool Correct = true;
	const auto Run = [&](u64 Tick, u64 Stamp) {
		return Pass.Run(Authority, Tick, Sources, [Tick](auto& Lives) {
			// Stalkers and mutants are collected out of order. The second tick adds one and the third retires one.
			Lives.push_back({9, 3});
			if (Tick < 3)
			{
				Lives.push_back({4, 2});
			}
			if (Tick >= 2)
			{
				Lives.push_back({6, 5});
			}
			Lives.push_back({2, 1});
		}, [&, Stamp](WorkerCombatant Life) { Visits.push_back({Stamp, Life.Id}); });
	};
	const auto Outside = [&](u64 Tick) {
		Correct &= !Run(Tick, Tick);
		return true;
	};

	for (u64 Frame = 1; Frame <= 3; ++Frame)
	{
		Correct &= TickDriver.Advance(Start + std::chrono::milliseconds(Frame * 20), false, Outside, Outside, Outside,
			[&](u64 Tick, u32) { return Outside(Tick); }, [&](u64 Tick) {
				Correct &= !Run(Tick + 1, Tick);
				Correct &= Run(Tick, Tick);
				Correct &= !Run(Tick, Tick);
				return true;
			}, Outside, Outside, [](u64) {}).has_value();
	}

	const std::vector<SoundVisit> Expected{{1, 2}, {1, 4}, {1, 9}, {2, 2}, {2, 4}, {2, 6}, {2, 9}, {3, 2}, {3, 6}, {3, 9}};
	return Expect("creature sounds play once per tick in PoseHistory, in ID order over the current roster",
		Correct && Visits == Expected && TickDriver.CompletedTick() == 3);
}

struct VoiceEvent
{
	u64 Time;
	u16 Id;
	bool Start;

	bool operator==(const VoiceEvent&) const = default;
};

// Runs two mutants through the given frames. A negative frame is paused at that wall time. Mutant 7 dies in the
// weapons phase of the first tick. Mutant 5 queues an attack cue from an animation event of the second tick.
std::vector<VoiceEvent> RunMutantVoices(const std::vector<std::chrono::milliseconds>& Frames, bool& Correct)
{
	struct Voice
	{
		WorkerSoundClock Clock;
		std::optional<SoundPlaybackTiming> Cue;
	};

	Driver TickDriver(Start);
	const auto& Authority = TickDriver.Authority();
	WorkerMonsterTicks Ticks;
	WorkerCreatureSoundPass Pass;
	std::vector<WorkerCombatant> Steered;
	std::vector<WorkerCombatant> Sources;
	std::vector<VoiceEvent> Events;
	Voice Voices[8];
	bool Dead = false;
	const auto Queue = [&](u16 Id, u64 Duration) {
		const u64 Request = Voices[Id].Clock.Now(&Authority);
		Voices[Id].Cue = SoundPlaybackTiming{Request, Request + Duration};
	};

	for (const auto Frame : Frames)
	{
		const bool Paused = Frame.count() < 0;
		const auto Time = Paused ? -Frame : Frame;
		Correct &= TickDriver.Advance(Start + Time, Paused, NoOp, NoOp, [&](u64) {
			return Ticks.Prepare(Authority, Steered, [&](auto& Lives) {
				Lives.push_back({7, 1});
				Lives.push_back({5, 1});
				std::erase_if(Lives, [&](WorkerCombatant Life) { return Dead && Life.Id == 7; });
			}, [&](WorkerCombatant Life) { Correct &= !Dead || Life.Id != 7; });
		}, [](u64, u32) { return true; }, [&](u64 Tick) {
			return Ticks.Publish(Authority, Tick, Steered, [](WorkerCombatant) {}) &&
				Ticks.FireEvents(Authority, Tick, Steered, [&](WorkerCombatant Life) {
					if (Tick == 2 && Life.Id == 5)
					{
						Queue(5, 10);
					}
				}) &&
				Pass.Run(Authority, Tick, Sources, [](auto& Lives) {
					// The corpse keeps its voice after it leaves the steering roster.
					Lives.push_back({7, 1});
					Lives.push_back({5, 1});
				}, [&](WorkerCombatant Life) {
					auto& Source = Voices[Life.Id];
					if (const auto Now = Source.Clock.AdvancePose(Authority, Tick))
					{
						if (Source.Cue && Source.Cue->WorkerExpired(*Now))
						{
							Events.push_back({*Now, Life.Id, false});
							Source.Cue.reset();
						}
						if (Source.Cue && Source.Cue->StartOnWorker(*Now))
						{
							Events.push_back({*Now, Life.Id, true});
						}
					}
				});
		}, [&](u64 Tick) {
			if (Tick == 1)
			{
				Dead = true;
				Queue(7, 25);
			}
			return true;
		}, NoOp, [](u64) {}).has_value();
	}
	Correct &= TickDriver.CompletedTick() == 4;
	return Events;
}

bool CheckMutantVoices()
{
	bool Correct = true;
	const auto Partitioned = RunMutantVoices({20ms, 40ms, 60ms, 80ms}, Correct);
	const auto CatchUp = RunMutantVoices({80ms}, Correct);
	const auto Paused = RunMutantVoices({20ms, 40ms, -3040ms, 3060ms, 3080ms, 3100ms}, Correct);
	const std::vector<VoiceEvent> Expected{{40, 5, true}, {40, 7, true}, {60, 5, false}, {80, 7, false}};
	return Expect("a mutant death cue plays out after the corpse leaves steering, and an animation-event cue starts in "
		"the same tick, across partitioned, catch-up and paused frames",
		Correct && Partitioned == Expected && CatchUp == Expected && Paused == Expected);
}
}

bool Run()
{
	const bool Voice = CheckWorkerVoiceLifetime();
	const bool Registration = CheckWorkerVoiceRegistration();
	bool Passed = CheckSoundTiming();
	Passed &= CheckCatchUp();
	Passed &= CheckPausedDeathSound();
	Passed &= CheckWorkerSoundSources();
	Passed &= CheckCreatureSoundPass();
	Passed &= CheckMutantVoices();
	return Voice && Registration && Passed;
}
}

