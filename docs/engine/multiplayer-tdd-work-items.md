# Multiplayer TDD work items

The operator reports that W0 passed on Windows. The exact revision and result bundle are pending attachment.

Implements the [modern multiplayer plan](multiplayer-modernization-plan.md): 32 total human/bot combatants, simple DM, direct IP over GameNetworkingSockets first, human-like bots, authoritative simulation, prediction, lag compensation, and immediate local effects. Windows x64 is the initial runtime target; macOS remains usable for source work and portable tests. Hitscan, ballistics, and hybrid gunplay remain alternatives until the comparison gate.

Preferred bot path: extend the existing `CAI_Stalker` NPC **brain and body** as an authoritative DM participant. MP-070 and the navigation cases below target native NPC execution. Common player-controller adapters and a separate brain are retained fallbacks with selection criteria in the [bot design](multiplayer-bot-ai-design.md#reuse-first-implementation-decision); implementing them is not required for this backlog's alpha gate.

Follow the [implementation contracts](multiplayer-implementation-contracts.md) for confirmed game defaults, the early MP-005 gate, proposed wire envelope, loading/barriers, NPC adaptation, phase ordering and initial console/configuration operation. Proposed engineering defaults must be versioned with the implementing fixtures; they are not runtime test results.

Validation follows the [Mac development / Windows milestone workflow](multiplayer-development-workflow.md). Windows runtime evidence is grouped by scenario/checkpoint, not required after every local edit or work item. Final Windows requirements remain mandatory; qualified provisional progress within a bounded batch is allowed as described below.

**Required implementation deliverable for every Windows check:** prepared/versioned scripts, checkpoint configuration, short instructions with the actual command/expected result/manual actions, and automatic log/report collection. This applies to build-only, engine, SDK/bake, load/soak and human-review cases. Missing scripts/runbooks means the implementation is not ready to hand off; the user is not responsible for creating them. Start the bootstrap kit in MP-001/002 and evolve it through MP-013.

## Implemented work awaiting Windows verification

Items marked **Implemented / Windows pending** have passing macOS checks for the scope described under each item. Their completion boxes track the Windows evidence listed there. Parent items track their broader integration gates.

| Scope | Implemented items | Windows checkpoint |
| --- | --- | --- |
| Stalker prerequisites and dedicated navigation | MP-005a–b | [W0 refactor regression](multiplayer-checkpoints/w0.md#stalker-refactor-regression), [W1 dedicated navigation](multiplayer-checkpoints/w0.md#w1-dedicated-navigation-check) |
| Test harness, timing, spread and transport fixtures | MP-010, MP-011a–b, MP-012 | [W0 portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch), [two-client smoke](multiplayer-checkpoints/w0.md#run-the-two-client-check) |
| Wire formats, admission and transport ownership | MP-020a–k, MP-021a–b, MP-022a–d, MP-023a–b, MP-024a, MP-025a–e, MP-026a–b | [W0 portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch), [two-client check](multiplayer-checkpoints/w0.md#run-the-two-client-check) where listed |
| Reliable submission, snapshots, native pacing and baseline streaming | MP-027a–d | [W0 portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) |
| Sequenced player commands | MP-030 | [W0 portable batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) |
| Combatant baseline, catch-up and snapshots | MP-037a–o | [W0 portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) |
| Portable CForm geometry and material IDs | MP-101 | [W0 portable batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) |
| Authored walk-grid import and reachability | MP-102 | [W0 portable batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) |
| Authored traversal and tactical validation | MP-103 | [W0 portable batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) |
| Native stalker movement and route evidence | MP-108 | [Windows route check](multiplayer-checkpoints/mp-108.md) |

## How to use this backlog

1. Pick an item whose required contracts are established for the work being attempted. Full dependency completion is required at gates; within a named validation batch, a tested portable contract can support dependent Mac work while its Windows integration remains pending. Mark that dependency provisional for Windows and keep final checkboxes open. Ranges include both endpoints.
2. Select **one behavior** from the Red cases and author its smallest test first. Run portable Red/Green immediately on Mac. For Windows-only behavior, preserve a buildable test-only candidate and validate the failing/fixed candidates at the assigned checkpoint. Before that run, label it Windows regression prepared/unverified, not an executed TDD cycle. A missing asset/toolchain, timeout or compile error is not behavioral Red.
3. Implement only enough production code to make that behavior pass. Add the next case, repeat, then refactor with the tests green. The cases are a checklist to implement incrementally, not an instruction to write an entire suite before implementation.
4. Use production algorithms in tests. Fake external time, delivery, random input, and collision-query boundaries where necessary; do not maintain a second movement, packet, or combat implementation only for tests. Test state/results/events rather than private member layout or mock call order without a lifetime reason.
5. Run relevant available portable tests on Mac after changes. Batch Windows build/runtime scenarios at the named checkpoints in the workflow; a single exact-SHA run can supply evidence for several items. Keep deterministic tests free of wall-clock sleeps, and real socket/process tests bounded with retained diagnostics. Automated compile feedback may run more frequently without requiring manual Windows switching.
6. Check the completion box only with the listed evidence. Use **Implemented / Windows pending** after the scoped macOS checks pass or **implemented / unverified** when execution is pending, name the checkpoint, and continue independent or contract-ready work within that bounded batch. Do not bypass MP-005 or a dependent physics/content/gunplay decision that needs real runtime evidence. Skips, missing maps and unexecuted scenarios are not passes.
7. Split an item further when it cannot fit a focused review or its Red cases need unrelated changes. Preserve the parent ID and add suffixes such as `MP-025a`; update dependencies. Do not turn one item into a subsystem rewrite.
8. Before requesting Windows execution, deliver the [required checkpoint kit](multiplayer-development-workflow.md#required-deliverables-for-every-checkpoint), verify its available checks and provide the precise invocation plus result-bundle path. Label first-run/unverified Windows behavior honestly. Human tests include scripted preparation/collection and a short observation checklist.

**Kinds:** `TDD` means Red/Green/Refactor; `CHAR` captures current behavior without assuming it is desirable; `SPIKE` resolves a measured technical/design question; `GATE` validates integrated behavior or records a product decision. A characterization that already passes should stay green. Spikes and human playtests need evidence, not an artificial failing unit test.

**Runs:** `P` = portable executable on macOS and Windows after MP-010; `N` = real GNS peers without the engine after MP-012; `W` = Windows engine/server integration; `H` = human playtest or external-service access. These are requirements for future tests, not assertions that the current engine builds on Mac. If a source seam cannot yet run portably, record that limitation and keep its Windows integration test mandatory.

**Completion evidence for every TDD item:** selected case, observed behavioral failure and passing result, requested/actual candidate SHAs, configuration, fixture/content revision, seed and platform/checkpoint coverage. Deferred Windows comparisons record their test-only/fixed SHAs and actual execution sequence. A checkpoint report can cover several items, with each case mapped explicitly. Proposed artifacts: `build/test-results/multiplayer/<commit>/<run-id>/`. Include clocks/rates/network/hardware; keep bulky captures outside source control.

**Shared constraints:** keep game authority in `xrGame`, transport resources in `xrNetServer`, and narrow timing hooks in `xrEngine`; no new game/renderer implementation dependencies in `xrCore`. Follow the repository's aliases, RAII, lock wrappers, platform split, and naming/format rules. Runtime validation must survive Shipping assertion removal. Preserve MP-off single-player behavior and formats. Optional items must be explicitly selected or recorded as deferred; they do not silently block the IP release gate.

## Delivery order and gates

| Parent-plan phase | Work items | Evidence before advancing |
| --- | --- | --- |
| 0. Baseline and test foundations | MP-001–004, MP-010–013 | Reproducible Windows baseline and runnable test harness; failures classified by cause |
| 0B. Early preferred-NPC proof | MP-005 | One existing stalker demonstrated in DM with two clients before larger engine networking/prediction changes |
| 1. IP transport and simple DM foundation | MP-020–029 | Bounded protocol/admission, owned transport lifetime, independent direct join |
| 2. Authority and timing | MP-030–039 | Fixed authoritative steps, legal commands, shared roster, coherent joining/round epochs and console/configuration controls |
| 3. Prediction and interpolation | MP-040–047 | Shared movement, acknowledged replay, remote interpolation, coherent clocks |
| 4. Combat comparison | MP-050–061 | Both rifle prototypes, mixed roster, local presentation, measured decision |
| 5. Selected combat implementation | MP-062; MP-066–067 only if selected | Chosen weapon rules and compensation tests; optional distance hybrid separately scoped |
| 6. Bots and arena data | MP-070–079, MP-100–109 | Networked stalker NPC brain/body, measured capability profile, baked/attached navigation, climb actions and tactical behavior |
| 7. Integration and release | MP-080–088 | Network/load/soak/regression evidence plus human assessment |
| 8. Steam later | MP-090–094 | Explicit service prerequisites and Steam path verified separately |

This table groups delivery; each item's dependency list controls its actual order. Foundations and portable tests can advance while Windows baseline work is pending. Do not bypass an integration gate simply because its pure unit tests pass.

The [W0–W8 runtime checkpoint table](multiplayer-development-workflow.md#windows-runtime-checkpoints) groups these work items into Windows sessions. A dependency's pending Windows half does not force a manual trip before every next portable test; a hard feasibility/decision gate still requires its actual evidence.

MP-005 is an explicit gate before larger engine networking/controller/prediction rewrites. Portable harness/schema work and narrow repairs needed to run the proof can proceed; neither bypasses its Windows feasibility evidence. The temporary demo does not complete production NPC integration MP-070.

### Test execution contract to establish

The standalone `TestMultiplayerUnit` target uses the same production code as the engine. The [full-engine test entry](../../src/test/CMakeLists.txt) registers it when `IXRAY_TESTS` and multiplayer are enabled. The portable executable requires only a C++ compiler and CMake.

```sh
# Standalone portable production-code tests; no full-engine configure on Mac.
cmake -S src/test/multiplayer/portable -B build/mp-portable
cmake --build build/mp-portable
ctest --test-dir build/mp-portable --output-on-failure
```

The full Windows integration command is planned for MP-013, when `TestMultiplayerEngine` is available.

```powershell
# Windows full-engine tests, after their targets and CTest registration exist.
cmake --preset Server-x64-Windows -DIXRAY_MP_SQL=OFF -DIXRAY_TESTS=ON
cmake --build --preset Server-x64-Windows-RelWithDebInfo --target xrEngine xrServerCLI TestMultiplayerUnit TestMultiplayerEngine
ctest --test-dir build/x64/Server-Windows -C RelWithDebInfo --output-on-failure -L multiplayer
```

The [peer runbook](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) documents standalone GNS and the Windows batch. MP-013 covers multi-process engine scenarios. Existing `-autotest` can host/capture scenarios but does not replace multiplayer assertions; `-autotest_cmd` must remain last. Keep scenario assertions, process exit codes, and timeouts distinct from render-frame collection.

## Baseline and test foundations

### MP-001 — Capture the existing Windows multiplayer baseline

- **Kind / runs / depends:** CHAR + SPIKE; `W`; none.
- **Observe first:** configure the existing server preset; build client/CLI server; attempt two independent clients joining an installed MP map, firing, dying, respawning, leaving, and reconnecting. Capture actual mode/port syntax, effective physics/network rates, `SV_Client` responsibilities, and service dependencies. Separate build failures from runtime/gameplay failures.
- **Deliver / seam:** a minimal W0 PowerShell bootstrap/preflight/build/launch/collect kit and runbook using [presets](../../CMakePresets.json), [CLI entry](../../src/xrServerCLI/xrDedicatedServer.cpp), [startup](../../src/xrGame/Level_start.cpp), and [server routing](../../src/xrGame/xrServer.cpp). Supply actual commands, expected/manual observations, supported shell/tool versions, paths and a collected baseline report. Record blockers as failing reproductions; do not require the later MP-013 harness or expand this into modernization.
- **Progress:** the [W0 bootstrap](multiplayer-checkpoints/w0.md) prepares an isolated checkout, stages game data, probes listener failure, and launches a server with two clients. Its timed `Observe` case records firing, death, respawn, disconnect, and reconnect. The operator reports a Windows W0 pass. The report and effective runtime rates are pending.
- [ ] **Complete when:** Windows build/run evidence exists, success or specific blockers are documented, and the original behavior can be reproduced. A successful restored two-client match is required before the phase-1 integration gate, even if baseline discovery itself found failures.

### MP-002 — Isolate and control multiple engine processes

- **Kind / runs / depends:** TDD; `W`; MP-001 for the launch configuration.
- **Red:** launch two development clients with distinct writable data/log roots; prove the current instance guard or shared paths block/corrupt the scenario. Test child crash, startup failure, timeout, and normal cleanup; the runner must return failure and retain each process's diagnostics.
- **Green / seam:** explicit development multi-instance support in [Application.cpp](../../src/xrPlay/Application.cpp), isolated filesystem configuration and the delivered W0 script/process runner owning child lifetimes, cleanup and per-process log collection. Include start/stop/rerun instructions; keep production single-instance policy unless separately selected.
- [ ] **Complete when:** one runner owns a server and two independent clients, recognizes semantic ready/failure signals, and reliably tears down only its own processes.

### MP-003 — Record wire and gameplay characterization fixtures

- **Kind / runs / depends:** CHAR; `W` capture, `P` consumption later; MP-001.
- **Observe first:** capture a small join/spawn/update/fire/death/disconnect trace with known participants and map; locate current state-forwarding, hit-control, compression, and FreeMP-only NPC synchronization paths. Strip credentials and machine-specific data.
- **Deliver / seam:** minimal annotated fixtures and behavior contracts from [Level_network.cpp](../../src/xrGame/Level_network.cpp), [actor_mp_client.cpp](../../src/xrGame/actor_mp_client.cpp), [NET_Common.cpp](../../src/xrNetServer/NET_Common.cpp), and the stalker sync path. Mark unsafe legacy behavior as characterization, not a target expectation for the new protocol.
- [ ] **Complete when:** fixtures are reproducible and versioned, with documented decoded fields and the distinction between legacy and new-protocol tests.

### MP-004 — Define the arena, DM rules, and measurable acceptance inputs

- **Kind / runs / depends:** SPIKE + GATE; `W/H`; MP-001.
- **Observe first:** choose the arena after inspecting compiled geometry, collision, spawn points, weapon assets and navigation inputs rather than relying on names. Reference hardware is AMD Ryzen 7 5700 / 32 GB RAM / RTX 3080; record Windows/graphics settings and separate isolated-server from cohosted-client load. Confirm basic spawn equipment, weapon/ammo pickup roster/timers and spectator capacity. Agreed configurable defaults are five-second automatic respawn, two-second protection ending on firing, and rounds ending after 20 minutes or 50 frags.
- **Deliver / seam:** one versioned test arena/content manifest, small encounter fixtures, and a rules sheet. Keep unresolved gunplay policy for MP-061; no full ALife requirement. Establish movement/correction tolerances through measurements rather than arbitrary assertions.
- [ ] **Complete when:** independent Windows runs can load the same content/rules, and every later numeric performance/feel claim has a named hardware/content context.

### MP-005 — Prove one existing stalker in DM before larger modernization

- **Kind / runs / depends:** CHAR + bounded SPIKE + integration GATE; `W`; MP-001–004.
- **Prerequisites:** restored two-client baseline and minimal valid NPC navigation fixture/arena subset. A small temporary test arena is acceptable; full MP-100–109 production tooling is not required and is not a dependency of this proof.
- **Observe / Red:** demonstrate an existing server-owned stalker to two independent clients: move, turn, shoot/reload, take damage, earn/award a frag, die and respawn. Identify NPCs in DM without a fake socket, verify only the authoritative side runs the brain, and record missing animation/state, actor-only assumptions and ALife/bootstrap dependencies. Add the smallest failing reproduction before each narrow integration fix; do not label missing assets a behavior-test failure.
- **Deliver / seam:** isolated prototype adaptations to existing stalker movement/planning/weapon services, DM identity/score and legacy NPC sync, plus the W1 scripts, scenario configuration, fixture identity, runbook/expected observations and automatic results/capture collection. Rough presentation and temporary internal code are allowed. Inventory every temporary adapter and its removal/hardening owner; keep it out of production new-protocol admission paths.
- **Refactoring proposed from source review.** Validate the prototype arena's level graph, game graph, and cross table before creating the stalker. Give DM scoring and respawn a participant and body boundary so the actor path can coexist with a server-owned stalker. Give the stalker replication adapter explicit authority and replica paths so DM can run the brain on the server and deliver state to both clients. Verify each boundary in the development-only W1 fixture before combining them. The operator-reported W0 pass establishes the baseline prerequisite. W1 still needs a validated navigation fixture and Windows execution. [Stalker spawn](../../src/xrGame/ai/stalker/ai_stalker.cpp#L629), [DM respawn](../../src/xrGame/game_sv_deathmatch.cpp#L1780), [mode-specific sync](../../src/xrGame/xrServer.cpp#L1967).
- **Checkpoint prepared / Windows pending.** `StalkerGameplay` stages the hashed cooked spawn, checks the live server planner and both replicas, records the manual combat and scoring steps, and requires the same death and respawn sequence across all three processes. Legacy client-owned scoring and respawn are still part of the proof. [W1 runbook](multiplayer-checkpoints/w0.md#w1-stalker-gameplay-check).
- [ ] **Complete when:** the complete one-NPC/two-client scenario is demonstrated on Windows and the preferred route's concrete integration work is recorded. A blocker report is useful evidence but does not pass the gate; resolve it or explicitly revisit the retained fallback decision before larger rewrites. This does not claim modern prediction, compensated combat, production nav or 32-bot capacity.

#### MP-005a — Isolate the stalker spawn, participant rules, and replication boundaries

- The legacy multiplayer server checks the live navigation set before registering a new stalker. The level checks it before constructing the world object. Loaded graphs must identify the current level, contain usable vertices, and agree with the cross table's GUIDs and level vertex count. [Spawn preflight](../../src/xrGame/Multiplayer/StalkerNavigation.cpp), [server spawn](../../src/xrGame/xrServer.cpp).
- The legacy kill report resolves participant state and hands it to the scoreboard rules. Human respawn applies participant rules before equipping the actor. Multiplayer stalkers run their planner and send state only when local to the server. A remote client stalker applies legacy replicas and runs presentation. [Kill reporting](../../src/xrGame/game_sv_mp.cpp), [respawn](../../src/xrGame/game_sv_deathmatch.cpp), [replication](../../src/xrGame/ai/stalker/ai_stalker_net.cpp).
- **Implemented / Windows pending.** The initial navigation and role tests failed on base `c617fe6ab` before implementation. A follow-up test exposed empty navigation graphs during review. The reviewed fixtures cover absent, empty and mismatched graph state, level zero and the reserved level ID, and all combinations of process role and object locality. All 24 portable tests passed in Debug, Release, and ASan/UBSan on macOS arm64. The fixtures use literal values and no content or seed. [Tests](../../src/test/multiplayer/portable/StalkerPrerequisitesTests.cpp).
- [ ] **Complete when** the [Windows refactor regression](multiplayer-checkpoints/w0.md#stalker-refactor-regression) collects passing portable results and a two-client human DM smoke on the same commit. The dedicated load path is MP-005b. Fixture validation, server-owned participant registration and respawn, and live DM NPC replication still belong to MP-005.

#### MP-005b — Load graph-only navigation on the dedicated DM server

The level-only W1 path in MP-005d supersedes the graph-only experiment.

- A development dedicated DM session accepts the explicit `w1_stalker_navigation=1` option. It bypasses the legacy full ALife bootstrap and loads the selected arena's game graph, patrol data, and level graph during level startup. It checks the selected level and cross-table metadata before starting cover and movement services. The level keeps the backing readers alive until graph teardown. [Server option](../../src/xrGame/game_sv_mp.cpp), [level loader](../../src/xrGame/Level_load.cpp).
- **Implemented / Windows pending.** The Windows regression is prepared. The reviewed option and runner evidence tests failed first, then passed. All 25 portable tests passed in Debug, Release, and ASan/UBSan on macOS arm64. The option suite covers missing, malformed, duplicated, disabled, and valid requests. The runner checks that map-specific readiness is present when DM becomes ready and that failure evidence takes precedence. The test-only Windows revision is `cac3c66a9`. It can distinguish a server reaching DM readiness without W1 navigation from a process or fixture failure. [Portable option tests](../../src/test/multiplayer/portable/StalkerPrerequisitesTests.cpp), [runner evidence tests](../../src/test/multiplayer/checkpoints/TestW0Evidence.ps1).
- [ ] **Complete when** the [W1 navigation checkpoint](multiplayer-checkpoints/w0.md#w1-dedicated-navigation-check) records staged fixture hashes, graph readiness and two remote joins on the fixed Windows commit. The workspace has no compiled arena fixture. NPC registration, gameplay and replication remain part of the parent proof.

#### MP-005c — Prepare a dedicated navigation fixture from the Level Editor

- The Windows runbook makes a small deathmatch map with a native AI grid. The staging helper checks required files and distinct team-0 player spawns. MP-005d removed the spawn-graph requirement from this fixture. It preserves the compiler's source files and records the hashes of the staged game files. Synthetic PowerShell checks failed before validation and staging were added and passed after review. [Preparation runbook](multiplayer-checkpoints/w0.md#prepare-a-w1-test-arena-on-windows), [staging script](../../scripts/multiplayer/windows/PrepareW1Fixture.ps1), [tests](../../src/test/multiplayer/checkpoints/TestW1Fixture.ps1).
- [ ] **Complete when** the Windows editor/compiler produces the arena and the [W1 navigation check](multiplayer-checkpoints/w0.md#w1-dedicated-navigation-check) validates its walk grid in the dedicated server with two remote clients. The full stalker gameplay proof remains under MP-005.

#### MP-005d — Load level-only navigation for the MP stalker proof

- **Design.** A W1 DM arena stages the native `level.ai`. Dedicated startup validates the grid and initializes level navigation and cover. Spawn and movement pass level-vertex IDs along this path. The old ALife and FreeMP graph formats remain available to their callers.
- **Portable checks.** The initial tests failed on the legacy game-graph requirement and fixture staging's attempt to read `alife.spawn`. The revised checks cover an unassigned ALife level ID, missing or empty grids, truncated payloads, unsupported record layouts, invalid dimensions, and staging from an SDK directory containing a legacy spawn file.
- **Windows regression prepared / unverified.** Candidate `4ba473b58` contains the same fixture and assertions with the old engine loader. Use the [W1 comparison](multiplayer-checkpoints/w0.md#w1-dedicated-navigation-check) to distinguish an obsolete graph requirement from a fixture or process failure.
- [ ] **Complete when** the fixed candidate passes with the native grid and reports two remote joins on Windows. The full server-owned stalker gameplay proof remains MP-005. Ladder bake and execution remain MP-105–109.

### MP-010 — Add an independent portable test target

- **Kind / runs / depends:** TDD; `P`; none.
- **Red:** a minimal test of a real, narrow production value/sequence utility fails behaviorally; intentionally invert its assertion to verify a nonzero process/CTest result. Confirm the standalone configure does not pull in renderer, Lua, engine DLLs, or Windows SDK libraries.
- **Green / seam:** proposed `src/test/multiplayer/portable` CMake entry and `TestMultiplayerUnit`, CTest registration, and framework choice. Compile the same production sources in this target and the engine; do not duplicate algorithms to get a green Mac build.
- **Implemented / Windows pending.** The optional [W0 Portable](multiplayer-checkpoints/w0.md#additional-checks) report is pending. CTest ran the production 32-bit serial comparison in `TestMultiplayerUnit` with dependency-free assertions. The first wraparound case failed under integer ordering. The reviewed suite exposed six wrong results under that ordering and passed all 11 comparisons with modular ordering. The opt-in inverted assertion returned a nonzero CTest exit in Release. The fixtures use literal inputs and require no seed or content pack.
- [ ] **Complete when:** a real pass and deliberate failure are demonstrated on Mac and Windows, with test discovery and commands recorded. No engine-to-core dependency reversal is introduced.

### MP-011 — Supply controllable time, randomness, and event recording

- **Kind / runs / depends:** TDD; `P`; MP-010.
- **Red:** advance virtual time across a tick/deadline boundary and assert exact expiry/order; same seed and inputs reproduce an event trace; changing cosmetic random calls does not change weapon simulation. No test waits on actual time.
- **Green / seam:** narrow injectable clock/random boundaries and a test event recorder used by real production consumers. Keep independent simulation and cosmetic random streams; engine adapters remain thin.
- [ ] **Complete when:** repeated runs reproduce the same deterministic fixtures, and the test suite detects incorrect boundary ordering without sleeps.

#### MP-011a — Use a monotonic deadline for map synchronization

- **Kind / runs / depends:** TDD; `P` plus a Windows startup smoke check; MP-010.
- **Design:** start the five-second wait when the map request is sent. Evaluate it after receiving packets, so a reply processed on the same update takes precedence. Demo playback keeps waiting for the recorded reply. Each fresh request gets its own deadline. [Engine adapter](../../src/xrGame/Level_network_map_sync.cpp), [portable policy](../../src/xrGame/Multiplayer/MapSyncWait.h).
- **Implemented / Windows pending.** `Multiplayer.MapSyncDeadline` failed against the extracted poll-count policy at the exact deadline, after a loading stall, after repeated polls before the deadline and on a fresh request. With explicit monotonic timestamps the boundary, polling, reply-priority, demo and fresh-request cases pass. The fixture uses literal timestamps and requires no seed or content pack. Both portable tests passed on macOS in Debug and Release. Run the focused case with `ctest --test-dir build/mp-portable -R '^Multiplayer.MapSyncDeadline$' --output-on-failure` after the standalone build above. [Tests](../../src/test/multiplayer/portable/MapSyncWaitTests.cpp).
- [ ] **Complete when:** the [W0 portable runner](multiplayer-checkpoints/w0.md#additional-checks) collects a passing deadline suite on Windows, and a new Windows join smoke run confirms the engine adapter on the same candidate. Both can run with the next Windows checkpoint session.

#### MP-011b — Isolate weapon spread sampling and record deterministic sample traces

- **Design:** the portable sampler takes explicit unit and sign draws. One engine adapter supplies the existing `Random` and C `rand()` draws and projects the resulting angles through the engine vector basis. Both bullet launch and ricochet use it. The sampler preserves draw order, including the azimuth draw for zero dispersion. If the magnitude sample is zero, a nonzero acceptance draw retries and two zero draws produce a clamped angle without evaluating the logarithm. MP-051 owns seeding and restoring authoritative weapon state. [Sampler](../../src/xrGame/Weapons/WeaponSpread.h), [engine adapter](../../src/xrGame/Weapons/WeaponSpreadLegacy.cpp).
- **Implemented / Windows pending.** `Multiplayer.WeaponSpread` failed when sign selection still called global `rand()`. The reviewed suite detected the missing injected sign draws and diverging traces from the same seed. Scripted cases cover signs, retries, clamps, and endpoint draws. With seed `0x31823d45`, the ordered angle trace repeats across calls and with cosmetic samples interleaved through a separate source. Run `ctest --test-dir build/mp-portable -R '^Multiplayer.WeaponSpread$' --output-on-failure` after the standalone build above. [Tests](../../src/test/multiplayer/portable/WeaponSpreadTests.cpp).
- [ ] **Complete when:** the [Windows portable runner](multiplayer-checkpoints/w0.md#additional-checks) records a passing spread suite and the same candidate builds and passes the firing and death observations in the Windows two-client smoke run.

### MP-012 — Add deterministic message delivery and real GNS peer fixtures

- **Kind / runs / depends:** TDD; `P/N`; MP-010–011.
- **Red:** scripted messages are dropped, delayed, duplicated, reordered, and constrained by bandwidth exactly as the fixture specifies; injected connect/send/receive/close failures reach the consumer. A real loopback peer pair exchanges payloads and detects closure within a deadline.
- **Green / seam:** a narrow transport boundary, deterministic delivery scheduler for gameplay tests, and a separate real GNS peer executable. Pin compatible GNS headers/libraries across hosts using [dependency CMake](../../cmake/modules/GameNetworkingSockets.cmake). Keep fake delivery behavior independent of the production sequence logic under test.
- **Fixture contract:** each direction has its own send script and optional byte rate in bytes per millisecond. An empty plan drops a message, multiple offsets schedule copies, and equal arrival times preserve insertion order. Delays start after transmission and loss still consumes transmission time. Tests drive the clock explicitly. Connect, send, receive and close faults are visible to the caller and leave the affected operation retryable. The real fixture uses reliable UDP loopback, ephemeral ports, a two-second receive deadline and scope-owned handles and runtime. [Fake](../../src/test/multiplayer/transport/ScriptedTransport.h), [shared exchange](../../src/test/multiplayer/transport/TransportScenario.h), [GNS peer test](../../src/test/multiplayer/gns/GnsTransportTests.cpp).
- **Implemented / Windows pending.** the fake initially delivered too early and ignored faults. The reviewed tests also exposed missing duplicate scheduling, incorrect rate limits and partial publication on invalid timestamps. The real peers exchanged all payloads and failed on close classification before the fix. Both now pass the shared binary exchange and close scenario. Portable checks passed in Debug, Release, and under ASan/UBSan. Twelve consecutive real-peer runs passed on macOS, including reopening after teardown and checking that the GNS runtime was released. Inputs are literal and require no game assets or seed. [Windows batch and standalone GNS commands](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch).
- [ ] **Complete when:** the same logical protocol tests run through the fake transport and selected real-peer cases, and no open socket/worker outlives its fixture.

### MP-013 — Make failures and platform coverage visible

- **Kind / runs / depends:** TDD for runner behavior; `P/W`; MP-002, MP-010–012.
- **Red:** assertion failure, child crash, missing fixture, timeout and skip produce distinct non-pass results; successful process exit without a scenario assertion cannot pass. A wrong-SHA/dirty validation checkout, stale artifact or missing requested case cannot close a checkpoint. Re-run a failed seed/trace by its ID; deferred regression comparisons distinguish an intended behavioral Red from a build/asset failure.
- **Green / seam:** extend the MP-001/002 bootstrap kit into shared CTest/`TestMultiplayerEngine` orchestration, machine-readable reports and exact-SHA checkpoint manifests. Deliver required PowerShell entry point, checkpoint definitions and short runbooks: synchronize an owned validation checkout, build, launch requested cases and collect diagnostics without modifying the ordinary checkout. Include preflight, deadlines, runner-owned cleanup, rerun/collect modes and scripted setup plus a checklist for human review. Only remote CI/SSH triggering is optional.
- **W1 runner slice.** The macOS PowerShell fixtures reproduced missing staging and lifecycle decisions before implementation. Follow-up tests caught truncated log lines and replacement logs that lost the original spawn. The runner fixtures, W0 regressions, and packaging checks pass locally. Windows runtime evidence and the broader MP-013 cases remain open. [Gameplay tests](../../src/test/multiplayer/checkpoints/TestW1Gameplay.ps1), [fixture tests](../../src/test/multiplayer/checkpoints/TestW1Fixture.ps1).
- [ ] **Complete when:** delivered scripts/configuration/runbooks and an actual Windows report demonstrate correct revision, isolation, useful failure collection and applicable deferred failing/fixed comparisons. Each requested test has an exact invocation and named result bundle; no user-written scripts or improvised commands are needed. Distinguish build-only/runtime/human review/failure/skip/unexecuted states. Several items may share a report; compilation alone is not gameplay acceptance.

## Transport and admission

### MP-020 — Specify and implement checked message encoding

- **Kind / runs / depends:** TDD; `P`; MP-010–011.
- **Red:** hand-authored golden bytes decode into the expected fields; every truncated prefix and invalid count/tag/string/NaN/Inf input is rejected without committing partial state. Encoding reaches documented quantization bounds. A round trip alone is insufficient because encoder/decoder can share a bug.
- **Green / seam:** freeze each message family's numeric tags and field order from the [wire contract](multiplayer-implementation-contracts.md#3-version-one-wire-contract), starting with its little-endian 30-byte envelope and bounded fields. Use independent golden bytes, a checked reader/writer and immutable decoded values owned by `xrNetServer`; reject unsupported versions and raw-struct-layout assumptions explicitly.
- [ ] **Complete when:** golden vectors run on both platforms and malformed input is rejected in an assertions-disabled build as well as Debug.

#### MP-020a — Encode and validate the common wire envelope

- **Design:** freeze the 30-byte little-endian header, the 1,100-byte complete-message limit, zero reserved flags, and the first three admission tags. Decode returns a copied header and a borrowed read-only payload. Encode validates the tag and sizes before writing, including when the payload overlaps the output. Typed payload fields, admission, and dispatch follow in later slices. [Wire contract](multiplayer-implementation-contracts.md#3-version-one-wire-contract), [codec](../../src/xrNetServer/Multiplayer/WireEnvelope.h).
- **Implemented / Windows pending.** `Multiplayer.WireEnvelope` first failed on a hand-authored welcome frame. The reviewed suite covers all truncated prefixes, all reserved tags and flag values, unsupported versions, exact lengths, both sides of the size cap, and untouched output on failure. The golden tests exercise the same codec compiled into `xrNetServer`. Fixtures use literal data without a seed or content pack. [Tests](../../src/test/multiplayer/portable/WireEnvelopeTests.cpp).
- [ ] **Complete when:** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) reports a passing `wire-envelope.xml` on Windows.

#### MP-020b — Add checked payload fields

- **Design:** use caller-owned buffers and explicit little-endian integer fields, finite binary32 values, and bounded UTF-8 strings with a `u16` byte count. Readers and writers preserve their cursor on field failure. Frame and payload codecs share their endian conversion. [Payload encoding](multiplayer-implementation-contracts.md#payload-field-encoding), [codec](../../src/xrNetServer/Multiplayer/WirePayload.h).
- **Implemented / Windows pending.** `Multiplayer.WirePayload` first failed on overlong UTF-8. The reviewed tests also reproduced acceptance of NaNs and infinities and a changed read cursor. Hand-authored bytes now verify field order and values. Boundary tests cover truncated fields, byte and capacity limits, UTF-8 scalar validity, overlapping output, and exact finite float bits. Fixtures use literal data. [Tests](../../src/test/multiplayer/portable/WirePayloadTests.cpp).
- [ ] **Complete when:** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) reports a passing `wire-payload.xml` on Windows.

#### MP-020c — Encode and validate client hello

- The codec carries 32-byte build, content, and rules compatibility identifiers and bounded fields for the requested name and credentials. It checks that the envelope is unbound and consumes the whole payload before returning a hello. Encoding validates a bounded temporary payload before writing the complete frame. Compatibility matching and credential verification belong to MP-022. [Client hello wire layout](multiplayer-implementation-contracts.md#client-hello), [codec](../../src/xrNetServer/Multiplayer/ClientHello.h).
- **Implemented / Windows pending.** The first hand-authored datagram failed before implementation. Reviewed tests exercise whole-frame and typed truncation, bound identities, trailing data, name and credential limits, and atomic encoding with overlapping buffers. Tests use literal fixtures. [Tests](../../src/test/multiplayer/portable/ClientHelloTests.cpp).
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) collects a passing `client-hello.xml` on Windows.

#### MP-020d — Encode and validate server welcome

- The welcome carries assigned session and connection identity, the content and rules IDs, the logical map ID, effective millihertz rates, and the initial respawn, protection, and round limits. Encoding stages a bounded payload before publishing the frame. [Server welcome wire layout](multiplayer-implementation-contracts.md#server-welcome), [codec](../../src/xrNetServer/Multiplayer/ServerWelcome.h).
- **Implemented / Windows pending.** The hand-authored welcome failed before implementation. The reviewed suite covers framing and typed truncation, fractional rates, zero-rate rejection, map byte bounds, unassigned identity, exact payload consumption, and atomic writes with overlapping buffers. Fixtures use literal data. [Tests](../../src/test/multiplayer/portable/ServerWelcomeTests.cpp).
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) collects a passing `server-welcome.xml` on Windows.

#### MP-020e — Encode and validate admission reject

- The codec carries one stable reason byte in an unbound envelope and shares the unbound identity check with `ClientHello`. The client can display local text for each reason. [Admission reject wire layout](multiplayer-implementation-contracts.md#admission-reject), [codec](../../src/xrNetServer/Multiplayer/AdmissionReject.h).
- **Implemented / Windows pending.** The initial golden datagram failed before implementation. The reviewed suite verifies all 256 reason bytes, header and payload boundaries, unbound identity, preserved server sequence, and atomic encoding. Fixtures use literal data. [Tests](../../src/test/multiplayer/portable/AdmissionRejectTests.cpp).
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) collects a passing `admission-reject.xml` on Windows.

#### MP-020f — Encode and validate client join confirmations

- Assign bound tags for the empty map-loaded confirmation and the ready acknowledgement carrying the exact barrier. Reuse the join identity and barrier types in the codec and readiness tracker. [Wire layout](multiplayer-implementation-contracts.md#client-join-confirmations).
- **Implemented / Windows pending.** Independent golden frames failed before implementation. The reviewed tests cover all truncated prefixes, exact payload sizes, bound identities, distinct tags, owned decoded fields, and atomic writes. A decoded acknowledgement from a different connection or earlier world cannot advance `PeerJoin`. [Tests](../../src/test/multiplayer/portable/ClientJoinTests.cpp).
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) collects a passing `client-join.xml` on Windows.

#### MP-020g — Encode and validate baseline transfer frames

- Assign bound tags for baseline begin, chunk, and end. Validate the declared byte, record, and chunk limits. Use fixed chunk strides with a possible short final chunk and borrow decoded chunk data. The transfer owner checks completeness and stages records. [Wire layout](multiplayer-implementation-contracts.md#initial-state-baseline-transfer).
- **Implemented / Windows pending.** Independent golden frames failed before implementation. Reviewed tests cover truncation, fixed payload lengths, bound identities, the exact limits and inconsistent totals, invalid indices and chunk lengths, and atomic encoding with aliased input. Existing client join confirmations share the bound framing checks. [Tests](../../src/test/multiplayer/portable/BaselineTransferTests.cpp).
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) collects a passing `baseline-transfer.xml` on Windows.

#### MP-020h — Encode and validate server join barrier declarations

- **Kind / runs / depends.** TDD, `P`, MP-020f. The handoff case also exercises the portable MP-037g tracker.
- Assign tag `0x09` for the server's bound barrier declaration. Share the acknowledgement's four-field payload codec while checking the distinct message tags. The current baseline and applied world state remain the readiness trackers' responsibility. [Wire contract](multiplayer-implementation-contracts.md#server-join-barrier).
- **Implemented / Windows pending.** The first golden declaration failed to encode and decode. The reviewed tests also failed at the serialized catch-up handoff on base `ac83766c0` with a compile-only codec stub. The fixed suite covers exact bytes, malformed frames, wrong-direction tags, unbound identities, owned fields, zero and full-width counters, and atomic writes. The handoff rejects a declaration from the previous round and acknowledges the current one after applying its event and staged snapshot. All 22 portable cases passed in Debug, Release, and ASan/UBSan on macOS arm64. Fixtures use literal bytes and no seed or content pack. [Codec tests](../../src/test/multiplayer/portable/ClientJoinTests.cpp), [handoff test](../../src/test/multiplayer/portable/ClientCatchUpTests.cpp).
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) collects passing `client-join.xml` and `client-catch-up.xml` on Windows for the fixed candidate.

#### MP-020i — Encode combatant despawns in catch-up state events

- Assign catch-up state event tag `0x0a` and despawn kind `0x01`. Carry the selected baseline, state-event sequence, durable event ID, server tick, and the participant and body identity. The decoded event supplies the retained frame and the metadata for the existing catch-up trackers. [Wire contract](multiplayer-implementation-contracts.md#catch-up-state-event).
- **Implemented / Windows pending.** The independent golden frame failed to encode and decode before implementation on base `87003582a`. The reviewed tests cover framing and typed truncation, wrong tags, unbound scopes, unsupported kinds, invalid and boundary field values, atomic writes, and reuse of receive storage. The handoff exercises the queue, combatant registry, and readiness trackers with sequence wrap and rejects stale scope, life and participant references before acknowledging the exact despawn. All 28 portable tests passed in Debug, Release, and ASan/UBSan on macOS arm64. Fixtures use literal input and no seed or game assets. [Tests](../../src/test/multiplayer/portable/CatchUpDespawnTests.cpp).
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) records a passing `catch-up-despawn.xml` on Windows. Additional event kinds, live delivery and world application remain open in MP-037.

#### MP-020j — Frame live snapshot batches

- Assign bound tag `0x0b` and encode the snapshot ID, server tick, monotonic clock anchor and required applied-event watermark. Validate the complete count and typed record framing before publishing a cursor. Share checked record framing with baseline decoding. [Wire contract](multiplayer-implementation-contracts.md#live-snapshot-batch).
- **Implemented / Windows pending.** The independent golden datagram failed to encode and decode before implementation on base `aab5c2afb`. Reviewed tests cover malformed final records, all truncated prefixes with and without corrected envelope lengths, byte and count caps, unbound scopes, borrowed record data and atomic encoding with overlapping buffers. All 31 portable tests passed in Debug, Release, and ASan/UBSan on macOS arm64. Fixtures use literal bytes and no seed or game assets. [Tests](../../src/test/multiplayer/portable/SnapshotBatchTests.cpp).
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) records a passing `snapshot-batch.xml` on Windows. Typed combatant bodies continue in MP-020k.

#### MP-020k — Encode typed public combatant snapshot records

- Freeze the shared public combatant layout and stalker extension. Validate exact lengths, finite transforms, bounded angles, public state, channel and ladder fields. Decode the complete typed batch into owned values and reject repeat participants and slots. [Record contract](multiplayer-implementation-contracts.md#public-combatant-record-bodies).
- **Implemented / Windows pending.** Independent human and stalker golden records failed to encode and decode on base `634334057`. Reviewed tests cover all truncated prefixes, wrong kinds, reserved values, wrap-boundary ticks, stalker animation modes, atomic writes, and invalid later records in a mixed batch. All 32 portable tests passed in Debug, Release, and ASan/UBSan on macOS arm64. Fixtures use literal inputs and no seed or game assets. [Tests](../../src/test/multiplayer/portable/CombatantSnapshotTests.cpp).
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) records a passing `combatant-snapshot.xml` on Windows. Client dispatch continues in MP-037j. Runtime capture, held batch delivery, and engine world application remain open.

### MP-021 — Bound legacy envelope parsing and decompression

- **Kind / runs / depends:** TDD; `P` where extracted, `W`; MP-003, MP-010, MP-020.
- **Red:** zero/short headers, nested length beyond remaining bytes, advertised output above limit, failed/short decompression and truncated merged packets are rejected. Later malformed data must not partially mutate the world through earlier records in an invalid envelope.
- **Green / seam:** validate before pointer arithmetic, decompression, dispatch, or allocations in [NET_Common.cpp](../../src/xrNetServer/NET_Common.cpp) and [NET_Compressor.cpp](../../src/xrNetServer/NET_Compressor.cpp). Decode/validate an envelope before applying it; preserve intentionally retained legacy/SP formats.
- Framing, record validation, wire compression, and native LZO bounds are separate. The packed sender and receiver use one checksum over the transmitted block. Windows characterization still needs both raw and packed traffic. [Legacy receive](../../src/xrNetServer/NET_Common.cpp), [wire compression](../../src/xrNetServer/Multiplayer/LegacyCompression.h).
- [ ] **Complete when:** captured valid fixtures still work, the negative corpus cannot crash or exceed allocation limits, and Shipping rejection does not depend on assertions.

#### MP-021a — Validate legacy multipacket framing and records before dispatch

- Check the outer tag and declared length, then the legacy compression marker and framing. Raw bodies must match the declaration exactly. Validate every record length before exposing the first record or writing a receive dump. The live decoder checks the legacy decompressor's reported byte count before validating its output records. [Framing and record checks](../../src/xrNetServer/Multiplayer/LegacyMultipacket.h), [live receiver](../../src/xrNetServer/NET_Common.cpp).
- **Implemented / Windows pending.** Portable fixtures cover exact raw bytes, every truncated prefix of the golden merged frame, the fixed receive limit, the record cutoff, invalid final records, and short, long, and malformed decoded bodies.
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) records a passing `legacy-multipacket.xml` on Windows and the two-client check verifies the live path. Packed decompression and its checksum are covered under MP-021b.

#### MP-021b — Bound native LZO and pin the packed checksum

- **Depends on MP-021a.** Hash the transmitted LZO data with CRC-32/ISO-HDLC and store the checksum in little-endian order. Check it before LZO. Bound native decompression to the declared output span with or without a dictionary. Require exact output length and complete record validation before dispatch. Preserve raw encoding and the existing packing threshold. [Wire codec](../../src/xrNetServer/Multiplayer/LegacyCompression.h), [native codec](../../src/xrCore/compression/lzo/LzoBlock.h).
- **Implemented / Windows pending.** The independent golden packet, exact checksum, raw fallback, and native LZO checks failed with the test stubs. The reviewed suite additionally exercises corrupted checksums, truncated blocks, an extra encoded byte, destination bounds, optional dictionary use, mismatched decoded lengths, and an invalid final merged record. The native and portable suites passed in Debug, Release, and ASan/UBSan on macOS arm64. [Native tests](../../src/test/multiplayer/legacy-compression/LegacyCompressionTests.cpp).
- [ ] **Complete when** the [peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) records a passing `legacy-compression.xml` on Windows and matching client and server builds pass the live compression check. Builds using the previous checksum are incompatible for packed traffic. Compression stays off by default.

### MP-022 — Enforce admission as a state machine

- **Kind / runs / depends:** TDD; `P/N/W`; MP-011–012, MP-020.
- **Red:** missing/wrong password, version/content mismatch, gameplay before admission/readiness, admission/loading/synchronization timeout, duplicate handshake and excess pending peers are handled explicitly. Round reset while loading invalidates the previous readiness acknowledgement. A claimed localhost identity/process ID cannot gain internal-server rights.
- **Green / seam:** explicit connected/admitted/loading/synchronizing/ready/closing states with bounded deadlines and an admission exchange around [SteamNetServer.cpp](../../src/xrNetServer/SteamNetServer.cpp). Integrate existing config/ready markers only after validating the current session/round baseline; keep internal simulation ownership outside peer claims.
- [ ] **Complete when:** two compatible peers admit, every incompatible/state-invalid case has a stable rejection reason, and no unadmitted command reaches the world.

#### MP-022a — Verify the first hello before requesting a slot

- Use the portable wire codecs to validate a complete unbound hello, compare server-supplied compatibility IDs, and apply a trusted credential verifier. The tracker advances through `AwaitingHello`, `AwaitingSlot`, or `Closing` using the owner's monotonic deadline. A terminal transition produces one rejection. A later hello leaves the existing slot request intact. [Pending admission contract](multiplayer-implementation-contracts.md#pending-admission-decision), [tracker](../../src/xrNetServer/Multiplayer/PendingAdmission.h).
- **Implemented / Windows pending.** The initial compatible hello failed before implementation. The reviewed tests cover independent peers, wire and compatibility failures, credential policy, duplicates, and exact deadline ordering with literal timestamps. Slot allocation, welcome dispatch, loading, readiness, and engine integration are later slices. [Tests](../../src/test/multiplayer/portable/PendingAdmissionTests.cpp).
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) collects a passing `pending-admission.xml` on Windows.

#### MP-022b — Reserve a slot and queue the welcome

- Complete the portable handoff on the owner turn. Validate the bound welcome before touching capacity, queue reliably while a slot is held, and commit admission only when the queue accepts the packet. A rejected queue operation cancels the reservation. The connection owner supplies identities and the roster adapter owns eligibility, bot replacement, and committed-slot cleanup. [Admission completion contract](multiplayer-implementation-contracts.md#admission-completion).
- **Implemented / Windows pending.** The initial welcome failed before implementation. The reviewed tests cover competing peers, capacity reuse, queue rollback, duplicate completion, expiry at the exact deadline, unassigned identities, and inconsistent welcome settings. Pending-peer limits, loading and engine integration are later slices. [Tests](../../src/test/multiplayer/portable/AdmissionCompletionTests.cpp).
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) collects a passing `admission-completion.xml` on Windows.

#### MP-022c — Bound pending admission

- Start each tracker through a per-owner pending limit. `AwaitingHello` and `AwaitingSlot` both consume capacity. Overflow yields `ServerBusy`, while admission, terminal rejection, timeout, and disconnect return capacity. The move transfers ownership of the charged place. [Pending capacity contract](multiplayer-implementation-contracts.md#pending-admission-capacity).
- **Implemented / Windows pending.** The reviewed tests failed with an unbounded start. They exercise zero and finite capacity, repeated overflow, isolation between owners, capacity reuse, all terminal outcomes, and cleanup after a move. Transport deduplication and the live connection owner are part of the engine integration. [Tests](../../src/test/multiplayer/portable/PendingAdmissionLimitTests.cpp).
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) collects a passing `pending-admission-limit.xml` on Windows.

#### MP-022d — Gate spectator readiness on the current join barrier

- Start the portable tracker after welcome queueing. Use separate loading and synchronization deadlines. Accept only an exact acknowledgement of the server-declared current-world barrier, and invalidate readiness and stale work on a same-map world advance. [Join readiness contract](multiplayer-implementation-contracts.md#server-side-join-readiness).
- **Implemented / Windows pending.** The initial readiness trace failed before implementation. Reviewed tests cover the two exact deadlines, complete identity and barrier matching, duplicate or stale events, round reset before and after map loading, and an epoch that cannot wrap. Baseline staging, gameplay activation, and the engine adapter remain later work. [Tests](../../src/test/multiplayer/portable/PeerJoinTests.cpp).
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) collects a passing `peer-join.xml` on Windows.

### MP-023 — Separate connection, participant, entity, and life identity

- **Kind / runs / depends:** TDD; `P/W`; MP-020, MP-022.
- **Red:** reuse a transport handle/entity slot after disconnect or respawn; an old command, snapshot, hit or ack cannot change the replacement. Reset a round on the same map and restart the process; old-round/session payloads and readiness acknowledgements are rejected. A bot participant exists without a socket. Reconnect does not inherit another participant's authority.
- **Green / seam:** distinct server-session, world/round epoch, connection/admission, participant and entity/life identities. A round reset invalidates old input/shot/snapshot/history state independently of static navigation generation; a new map initially requires server restart. Do not treat `ClientID`, map name or `HSteamNetConnection` as every identity.
- [ ] **Complete when:** identity-reuse traces remain harmless after wrap/reordering cases, with bounded mapping cleanup on disconnect.

#### MP-023a — Track combatant body identity across slot reuse and round changes

- Use a bounded, game-side registry for current participants and bodies. Bind each body to a distinct generation and life within the current world. Keep the participant ID through respawn and a same-map round change. Disconnect releases the participant and its body mapping with a session check. [Registry contract](multiplayer-implementation-contracts.md#combatant-identity-registry).
- **Implemented / Windows pending.** The first test on base `95f2cb0f2` reproduced a stale reference resolving to a replacement with the same slot. The implementation review also exposed stale session removal when the new session reused the same numeric participant ID. Tests cover bot registration without a socket, respawn, distinct live bodies, rejected mutations, slot bounds, full capacity and reuse, round and process changes, and counter exhaustion. All 26 portable tests passed in Debug, Release, and ASan/UBSan on macOS arm64. Fixtures use literal inputs and require no seed or arena. [Tests](../../src/test/multiplayer/portable/CombatantRegistryTests.cpp).
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) records a passing `combatant-registry.xml` on Windows. The portable connection binding is MP-023b. Engine object lookup and live reconnect are still part of MP-023.

#### MP-023b — Bind admitted connections to fresh participants

- Store the transport's captured session, admission epoch, and local handle on the participant entry. Require both the captured identity and the packet's current-world claim when resolving the sender. Disconnect releases the exact admission, its participant and its body mapping. [Binding contract](multiplayer-implementation-contracts.md#admitted-connection-binding).
- **Implemented / Windows pending.** The first test on base `3c09a9d1e` exposed a delayed packet resolving to a replacement and a delayed disconnect clearing it when only the handle was checked. A review case also showed that selecting an existing participant at admission could transfer control of a bot. Admission now creates its own participant. The reviewed tests cover independent receipt and packet mismatches, duplicate handles, shared capacity, failure and retry, same-map round change, restarted servers, and epoch exhaustion. All 27 portable tests passed in Debug, Release, and ASan/UBSan on macOS arm64. Inputs are literal and need no assets or seed. [Tests](../../src/test/multiplayer/portable/ParticipantConnectionTests.cpp).
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) records a passing `participant-connection.xml` on Windows. Live welcome commit, receive and disconnect callbacks, and command dispatch integration remain open under MP-023 and MP-026.

### MP-024 — Own process-level GNS lifetime

- **Kind / runs / depends:** TDD; `P/N/W`; MP-012.
- **Red:** init failure, repeated acquire/release, server plus local client ownership, and shutdown during pending activity neither double-kill the runtime nor leave callbacks targeting destroyed state. Use injected failures plus a real-peer lifecycle scenario.
- **Green / seam:** one RAII runtime owner with clear endpoint ownership in `xrNetServer`; replace independent endpoint init/kill assumptions in the SteamNet classes. Test lifecycle order only where required to prevent use-after-free.
- [ ] **Complete when:** final endpoint teardown joins owned workers and destroys callbacks/resources before runtime shutdown, including partial startup failure.

#### MP-024a — Protect the process runtime with endpoint leases

- Give the GNS owner one serialized start/shutdown path and movable endpoint leases. Preserve the initial process identity while leased. Release the library after the last lease. [Runtime](../../src/xrNetServer/Multiplayer/GnsRuntime.h).
- **Implemented / Windows pending.** Real GNS loopback exercises the shared interface after a server lease releases, reversed close order, move assignment, and repeated startup. Injected failures check init failure, missing interface, and retry. MP-025e installs the same process runtime in the live SteamNet endpoints.
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) records a passing `gns-loopback.xml` on Windows with the shared runtime.

### MP-025 — Own endpoint resources and unwind every creation failure

- **Kind / runs / depends:** TDD; `P/N/W`; MP-024.
- **Red:** fail listener, poll-group, connection and worker creation in turn; every earlier resource is released exactly once. Test cancellation before connect, close while receiving, peer-initiated close, and re-creation after failure.
- **Green / seam:** endpoint state/lifetime objects in [SteamNetClient.cpp](../../src/xrNetServer/SteamNetClient.cpp) and [SteamNetServer.cpp](../../src/xrNetServer/SteamNetServer.cpp), RAII received-message release, explicit worker stop/join, and safe callback association.
- [ ] **Complete when:** failure injection and 100 real peer connect/close cycles show bounded resource counts and no surviving endpoint worker.

#### MP-025a — Own the GNS endpoint startup and worker teardown

- Acquire an endpoint lease before creating a listener and poll group or a client connection. A failed open releases acquired handles and the lease. Close requests worker stop, joins it, and then releases its GNS handles. [Endpoint owner](../../src/xrNetServer/Multiplayer/GnsEndpoint.h).
- **Implemented / Windows pending.** The GNS fixture checks failure at each native creation step, worker creation failure, duplicate open, repeated close, and shutdown while a worker is running. It also connects the owned endpoints over loopback and verifies that the client lease survives server close.
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) records the endpoint cases in `gns-loopback.xml` on Windows. MP-025e uses the owner-polled endpoint opens in the live legacy transport. The worker-backed mode remains available for version-one transport.

#### MP-025b — Advance legacy clock synchronization from the loading and frame owner

- **Depends on:** MP-010, MP-011a. This removes the detached clock-sync worker before the endpoint cutover under MP-025.
- **Implemented / Windows pending.** A portable test drives a single in-flight MSYS ping, queue backpressure, send failure, cancellation and restart, stale replies, deadline fallback, and wire clock wrap. Remote loading polls one step per turn after connection acceptance. The normal frame drives console resync. Direct single-player completes without a probe. [Clock state](../../src/xrNetServer/Multiplayer/LegacyClockSync.h), [client driver](../../src/xrNetServer/BaseClient.cpp), [loading stage](../../src/xrGame/Level_network_start_client.cpp).
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) records a passing `legacy-clock-sync.xml` on Windows and the [two-client check](multiplayer-checkpoints/w0.md#run-the-two-client-check) verifies join and reconnect on the integrated engine.

#### MP-025c — Route GNS callbacks from one process owner

- **Depends on:** MP-024a, MP-025a, MP-026a. The owner pumps callbacks for the shared GNS interface and forwards only transport lifecycle events. Inbound and outbound peers join their receive groups after the connect event enters the corresponding inbox. [Callback pump](../../src/xrNetServer/Multiplayer/GnsCallbackPump.h).
- **Implemented / Windows pending.** Deterministic cases cover hosted routing, reused handles, disconnect before readiness, duplicate and foreign callbacks, queue overflow, and partial native failure. Real peers exchange packets in both directions and exercise explicit peer close and listener cleanup using the same pump.
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) records these cases in `gns-loopback.xml` on Windows. The live legacy path shares the native callback dispatch under MP-025d. Adopting the version-one endpoints and datagrams remains under MP-025 and MP-026.

#### MP-025d — Advance legacy startup and admission on the game owner

- **Depends on:** MP-025b, MP-025c. Poll description and authentication as loading steps with independent deadlines. Direct startup waits for the local registration result without a native connection. A native callback records incoming handles. The owner then revalidates the connection, releases closed peers, and applies the existing capacity and access policy before native acceptance. [Startup state](../../src/xrGame/Multiplayer/LegacyClientStartup.h), [legacy GNS transport](../../src/xrNetServer/LegacyGnsTransport.cpp), [admission policy](../../src/xrNetServer/Multiplayer/LegacyAdmission.h).
- **Implemented / Windows pending.** Portable coverage includes deadline precedence, transport loss, cancellation, direct startup, admission precedence, and bounded request collection. The real GNS regression covers the shared callback dispatch.
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) records a passing `legacy-startup.xml` and the [two-client check](multiplayer-checkpoints/w0.md#run-the-two-client-check) verifies Windows join, disconnect, and reconnect using the live owner.

#### MP-025e — Own the live GNS runtime and endpoint handles

- **Depends on:** MP-024a, MP-025a, MP-025d. The live SteamNet classes hold the process runtime through their endpoints. The existing game owner polls the listener group and outbound connection. Startup failures release any handles already acquired. Normal server disconnect closes accepted peers before the listener. The endpoint destructor handles native cleanup when startup unwinds or explicit disconnect is skipped. [Process runtime](../../src/xrNetServer/GnsProcessRuntime.h), [endpoint owner](../../src/xrNetServer/Multiplayer/GnsEndpoint.h).
- **Implemented / Windows pending.** The peer suite exercises polled startup failures, duplicate open, both close orders, exact packet exchange, and reopening after the last lease releases.
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) records these cases in `gns-loopback.xml` and the [two-client check](multiplayer-checkpoints/w0.md#run-the-two-client-check) verifies Windows join and reconnect with the owned live endpoints.

### MP-026 — Apply network events only at the simulation boundary

- **Kind / runs / depends:** TDD; `P/W`; MP-022–025.
- **Red:** enqueue packet/connect/disconnect events from a receive worker; no actor/client-world mutation occurs until the simulation drains them. Fill the queue and exceed a drain budget; limits hold without starving ticks or reordering lifecycle events incorrectly.
- **Green / seam:** bounded event queues around [BaseServer.cpp](../../src/xrNetServer/BaseServer.cpp), [INetQueue](../../src/xrNetServer/INetQueue.h), and endpoint callbacks. Define overflow and disconnect-event handling rather than silently dropping necessary cleanup.
- [ ] **Complete when:** owner-thread instrumentation and stress scenarios show no world/Lua/render execution from callbacks, with bounded memory and work per drain.

#### MP-026a — Queue locally identified transport events

- Copy connect, packet, and disconnect events into a bounded FIFO using the native handle and locally assigned transport generation. Drain at most the owner's event budget. The first overflow invalidates the inbox and requires endpoint shutdown and peer cleanup before reuse. [Inbox](../../src/xrNetServer/Multiplayer/TransportInbox.h), [GNS worker ingress](../../src/xrNetServer/Multiplayer/GnsReceive.h).
- **Implemented / Windows pending.** Portable coverage includes reused handles, copied bytes, a saturated queue, concurrent production, and bounded drains. The real GNS fixture queues connect and disconnect callbacks and copies packet data from the owned receive worker.
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) records passing `transport-inbox.xml` and `gns-loopback.xml` on Windows. Installing the inbox at the loading and simulation boundaries remains under MP-026.

#### MP-026b — Route inbox events through the game owner

- **Depends on MP-026a and MP-025c.** Bind one fixed peer table to each version-one endpoint inbox. Register an outbound attempt before callback pumping. Apply packet and close events only for the matching local connection generation. Consume stale events within the same drain budget. Reject just the newcomer at peer capacity. A conflicting live handle or inbox overflow requires closing the endpoint and retiring its remaining peers. [Event router](../../src/xrNetServer/Multiplayer/TransportEventRouter.h).
- **Implemented / Windows pending.** Portable tests cover ordering, delayed confirmations, early close, stale generations, peer capacity, drain budgets, and cleanup after an endpoint fault. The native GNS fixture uses the same owner router for hosted connect, packet, and close events in both directions.
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) records passing `transport-event-router.xml` and `gns-loopback.xml` on Windows. Wiring the version-one endpoint into game loading and simulation remains under MP-026.

### MP-027 — Separate traffic classes and handle backpressure

- **Kind / runs / depends:** TDD; `P/N`; MP-012, MP-020, MP-025.
- **Red:** saturate outgoing capacity; stale snapshots are replaced while essential admission/lifecycle messages either progress within limits or cause an explicit disconnect. A send refusal is not recorded as successful delivery. Bulk data cannot indefinitely delay gameplay.
- **Green / seam:** explicit command/snapshot/control/cosmetic traffic policy replacing blanket flag/batching assumptions in [NET_Messages.h](../../src/xrNetServer/NET_Messages.h) and sender code. Use supported GNS lanes only after header/library capability checks.
- [ ] **Complete when:** deterministic and real-peer pressure tests expose queue age/bytes and maintain documented bounds without unbounded reliable backlog.

#### MP-027a — Bound reliable frame submission per peer

- **Design.** The version-one session owner gives each peer generation a FIFO with fixed storage, a byte budget and a monotonic age limit. The queue copies encoded frames and makes at most one native attempt per submission call. A full queue, expired head, or terminal native error gives the owner a stable reason to close the connection. GNS buffer pressure preserves the same head for a later turn. [Reliable queue](../../src/xrNetServer/Multiplayer/ReliableSendQueue.h), [GNS adapter](../../src/xrNetServer/Multiplayer/GnsReliableSend.h).
- **Implemented / Windows pending.** On base `71fd39c1b`, portable tests failed before queue retention and the pinned GNS peer test failed when the native buffer refusal was classified as terminal. The reviewed deterministic tests exercise ownership of frame bytes, exact slot and byte limits, ring reuse, one attempt per turn, peer isolation, original enqueue age, expiry precedence and terminal outcomes. The UDP loopback fixture forces a per-connection send-buffer refusal, restores capacity, and checks reliable ordered delivery and the closed-handle result. All 44 portable cases passed on macOS arm64 in Debug, Release, and ASan/UBSan builds. Both peer cases passed, with 12 consecutive additional passes of the pressure case. Both fixtures use literal inputs and require no map or seed. MP-012 and MP-025 provide the portable and peer contracts provisionally for Windows.
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) records passing `reliable-send-queue.xml` and `gns-reliable-send-pressure.xml` on Windows. Snapshot replacement is MP-027b. Command and cosmetic policy, bulk pacing and live version-one integration continue under MP-027.

#### MP-027b — Replace pending public snapshot captures

- **Design.** The version-one owner supplies one complete public combatant capture for the receiving peer and tick. The queue divides it into independently usable datagrams and stages the complete replacement atomically. A newer tick supersedes every unsent datagram from the old capture. Native pressure drops just the attempted packet, the remainder has a local age limit, and terminal transport failure requests closure. [Queue](../../src/xrNetServer/Multiplayer/SnapshotSendQueue.h), [GNS adapter](../../src/xrNetServer/Multiplayer/GnsSnapshotSend.h).
- **Implemented / Windows pending.** The replacement case failed before packetization on base `e3d092c67`. The native pressure test failed when the send-buffer refusal was classified as terminal. Reviewed tests cover wire-size partitioning, complete capture limits, mixed records, source storage reuse, invalid and duplicate records across packet boundaries, peer and world identity, tick and sequence wrap, expiry and an empty roster. The UDP peer test drives the same queue and checks receipt of the newer capture after a refused send. All 45 portable tests passed on macOS arm64 in Debug, Release, and ASan/UBSan. All three GNS peer tests passed, with 12 consecutive additional passes of the snapshot pressure case. These fixtures use literal inputs and require no map or seed. MP-020j–k and MP-027a remain provisional for Windows.
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) records passing `snapshot-send-queue.xml` and `gns-snapshot-send-pressure.xml` on Windows. Native traffic pacing is MP-027c. Live scheduling continues under MP-027.

#### MP-027c — Pace native traffic by delivery class

- **Design.** Resolve supported envelope tags to reliable control, reliable bulk or unreliable snapshots. Commands share the gameplay allowance and cosmetics use spare capacity. Count native pending bytes and sent but unacknowledged reliable bytes. Smaller bulk and gameplay ceilings leave room for essential control. The GNS bridge uses the same ordered reliable stream for control and bulk. [Policy](../../src/xrNetServer/Multiplayer/OutgoingTraffic.cpp), [GNS bridge](../../src/xrNetServer/Multiplayer/GnsOutgoingSend.h).
- **Implemented / Windows pending.** Before pacing on base `9b290a38d`, a second bulk frame entered the native transport while the first was outstanding. The reviewed deterministic tests cover each current envelope tag, exact ceilings, native counters, reliable framing room, unknown tags and oversized frames. A UDP loopback test holds acknowledgements, paces the next baseline chunk, submits control and gameplay, defers cosmetics and resumes bulk after acknowledgement. All 46 portable tests passed on macOS arm64 in Debug, Release, and ASan/UBSan. All four GNS cases passed, with 12 consecutive additional passes of the pacing case. The fixture uses literal inputs and requires no map or seed.
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) collects `outgoing-traffic.xml` and `gns-outgoing-traffic-pressure.xml` on Windows. MP-030 and the combat presentation items own the command and cosmetic wire schemas. The live version-one session owner and measured production budgets remain part of MP-027.

#### MP-027d — Stream a baseline outside the control queue

- **Design.** The peer owner keeps one immutable encoded baseline source. On each turn it offers at most one Begin, canonical chunk, or End. Queued control takes priority. A native refusal preserves the cursor and leaves the shared message sequence available to other traffic. The owner retires the cursor on a rebase, world change, connection close, or terminal failure. [Baseline sender](../../src/xrNetServer/Multiplayer/BaselineSend.h).
- **Implemented / Windows pending.** On base `e1f257f89` the first transfer failed to submit its Begin. Reviewed cases cover wrapped sequence assignment, control between a refusal and retry, exact expiry, invalid inputs, empty baselines, terminal control and transport failure, and a full chunk plus a short tail assembled by the existing receiver. Inputs are fixed and require no map or seed.
- [ ] **Complete when** the [portable batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) collects `baseline-send.xml` on Windows. Live integration requires the version-one session owner.

### MP-028 — Join by IP without GameSpy service availability

- **Kind / runs / depends:** TDD; `W/N`; MP-001–004, MP-021–027.
- **Red:** disable external discovery/profile-service access; independent clients must still join a compatible numeric-IP server. Invalid/unreachable endpoints fail with a reason/deadline; hostname handling is a separate explicit case.
- **Green / seam:** separate direct-IP session creation/admission from legacy service work in [Level_start.cpp](../../src/xrGame/Level_start.cpp), [xrGameSpyServer.cpp](../../src/xrGame/xrGameSpyServer.cpp), and client connection options. Do not remove content compatibility checks to make joining pass.
- [ ] **Complete when:** the phase-1 two-client DM foundation is demonstrated on Windows with no external discovery dependency and exact launch commands preserved.

### MP-029 — Make disconnect, timeout, and rejoin converge

- **Kind / runs / depends:** TDD; `P/N/W`; MP-023–028.
- **Red:** lose a peer during admission, spawn, active match and shutdown; process a repeated close; reconnect while stale messages remain. Each participant is removed once, internal simulation ownership survives remote departure, and pending queues stop growing.
- **Green / seam:** idempotent cleanup across endpoint state, client mappings, [xrServer.cpp](../../src/xrGame/xrServer.cpp), and level connection flow; bounded deadlines use the injected clock.
- [ ] **Complete when:** 100 engine join/leave/rejoin cycles pass with distinct process logs and stable object/thread counts; remote disconnect never deletes the whole authoritative world accidentally.

## Commands, authority, and deathmatch

### MP-030 — Serialize sequenced player commands

- **Kind / runs / depends:** TDD; `P`; MP-020, MP-023.
- **Red:** decode legal move/look/button edges; reject malformed/out-of-range commands; duplicate/reordered/redundant copies result in one logical command. Test sequence wrap, stale/future windows, and session/life mismatch.
- **Green / seam:** `UserCommand` schema and bounded receive window in a portable production seam. Commands express intent, not authoritative transform/health/damage; isolate action edges from continuous held buttons.
- **Implemented / Windows pending.** `Multiplayer.PlayerInput` checks a literal datagram, bounded parsing, normalized movement, delivery loss/reordering/duplication, serial wrap, and identities through respawn. The initial and reviewed Debug tests failed on the test-only scaffold over base `cbbe7e8c0` before implementation. The targeted checks passed on macOS in Debug, Release, and ASan/UBSan. The fixture uses a fixed delivery trace without a seed or game assets. [Wire and receive contract](multiplayer-implementation-contracts.md#input-and-discrete-actions), [portable tests](../../src/test/multiplayer/portable/PlayerInputTests.cpp).
- [ ] **Complete when:** independent golden vectors and delivery traces demonstrate one interpretation of the same command on both hosts.

### MP-031 — Establish the authoritative fixed-step clock

- **Kind / runs / depends:** TDD; `P/W`; MP-004–005, MP-011, MP-026.
- **Red:** feed equivalent elapsed time in different render-frame partitions; produce the same tick/snapshot counts and ordered phase trace. At 50/150 Hz, each normal gameplay step owns three physics substeps. Prove one NPC/movement/weapon/bullet advance and one event commit, including queued fire after movement, a blocking door and round reset. A long stall triggers bounded catch-up/debt handling with an explicit overload result.
- **Green / seam:** implement the [tick-owner/phase contract](multiplayer-implementation-contracts.md#7-one-authoritative-tick-owner-and-phase-order) around `CLevel`, GameThread and the physics interface. Reroute existing `CPHWorld::OnFrame`, `CLevel` bullet and scheduled NPC paths for owned MP state rather than stepping twice. Validate effective physics first and preserve SP; finalize the bounded-debt policy in clock fixtures before passing this item.
- [ ] **Complete when:** clock tests pass without drift, owner-thread order is documented, and Windows records the intended rates independently of client rendering FPS.

### MP-032 — Budget command execution and acknowledge simulated input

- **Kind / runs / depends:** TDD; `P/W`; MP-030–031.
- **Red:** flood future/redundant commands; simulated movement time cannot exceed server allowance. Missing packets hold continuous input only for the configured grace period, clear one-shot actions, then stop safely. Ack advances only after actual simulation, never merely receipt.
- **Green / seam:** bounded command scheduling, safe fill policy and executed-command ack in the authoritative session. Define input expiry and edge acknowledgement/retry so fire/jump/reload are not lost or repeated through redundancy.
- [ ] **Complete when:** loss/reorder/flood traces show no speed-up, duplicate action, unbounded input queue, or acknowledgement of unexecuted work.

### MP-033 — Enforce one 32-combatant roster

- **Kind / runs / depends:** TDD; `P/W`; MP-004, MP-023.
- **Red:** mix humans/bots up to 32 and exercise the [bot-fill contract](multiplayer-bot-ai-design.md#population-joining-and-lifecycle), concurrent human admission reservations, dead/live bot replacement and quota edits. Removal needs no socket, cannot grant a frag, and cannot transfer bot state/score to the joining human. Internal server connection and separately bounded spectators do not consume/evade combatant accounting; dead combatants awaiting respawn still count.
- **Green / seam:** participant roster/service in `xrGame`, adapted from existing player-state and DM ownership. Reserve/replace atomically at a simulation boundary, cancel old bot work, allocate fresh human participant/life identity, preserve historical attribution and debounce refill on departures. Apply the selected fill target/bot cap while retaining the hard 32-combatant limit.
- [ ] **Complete when:** all compositions from 0 to 32, replacement races, and scoreboard counts agree between authoritative state and clients.

### MP-034 — Reject client-authored authoritative state

- **Kind / runs / depends:** TDD; `P/W`; MP-022–023, MP-030, MP-033.
- **Red:** an admitted peer submits legacy position/health/ammo/damage/score mutations, another participant's entity ID, or a privileged spawn/destroy request; the world is unchanged and the request is rejected. Legal intent continues to reach its authorized command queue.
- **Green / seam:** per-message/per-state permissions and entity ownership checks in [xrServer.cpp](../../src/xrGame/xrServer.cpp), [Level_network_messages.cpp](../../src/xrGame/Level_network_messages.cpp), and actor MP routing. Keep trusted internal simulation traffic distinct from peer traffic.
- [ ] **Complete when:** adversarial engine scenarios fail to alter authority in Release/Shipping, including alternate legacy event paths and script-exposed entry points selected for DM.

### MP-035 — Own spawn, respawn, loadout, and pickups on the server

- **Kind / runs / depends:** TDD; `P/W`; MP-004, MP-031, MP-033–034.
- **Red:** repeated respawn requests allocate one life/loadout; respawn increments life generation. Default automatic respawn occurs five server seconds after death, then protection lasts two seconds or ends on firing. Humans and NPCs obey the same health/armor/damage/weapon rules. Start with basic equipment and validate authoritative weapon/ammo pickups, including two simultaneous claims and item respawn; expired/spent items cannot be collected twice.
- **Additional Red:** accepted fire from both protected participants clears their protection consistently before same-tick collision evaluation, independent of iteration order; rejected/dry fire does not. Test protection at the approved historical query/impact time as well as the present-life check. The [spawn contract](multiplayer-implementation-contracts.md#5-round-and-spawn-behavior) defines the engineering interpretation.
- **Green / seam:** shared DM combat/loadout/protection policy with separate actor/NPC adapters; bounded spawn selection and authoritative inventory/item transitions. Normalize NPC-specific legacy damage/armor modifiers to the shared rules while retaining tuned NPC movement. Preserve basic-spawn/pickup-based play without a mandatory buy/economy menu.
- [ ] **Complete when:** humans and test-controlled bots respawn consistently, stale-life requests fail, and late join receives the current inventory/life state.

### MP-036 — Define the authoritative weapon action state machine

- **Kind / runs / depends:** TDD; `P/W`; MP-030–032, MP-034–035.
- **Red:** fire cadence/ammo/chamber, reload cancellation, equip timing, burst/automatic hold and empty fire obey fixture rules under duplicate/lost input. Invalid actions cannot consume negative ammo, reload twice, or shoot while unequipped/dead.
- **Green / seam:** testable weapon-action transitions integrated with [WeaponFire.cpp](../../src/xrGame/WeaponFire.cpp), [WeaponMagazined.cpp](../../src/xrGame/WeaponMagazined.cpp), and inventory. Human commands and trusted NPC object-handler requests converge on these rules through their own adapters. Collision/damage is not implemented here; accepted shots become observable simulation events.
- [ ] **Complete when:** equivalent admitted weapon-action sequences obey the same cadence/ammo/equip rules for human and NPC adapters, and a predicted human client can restore all state required by later replay; no shared movement controller is required.

### MP-037 — Publish self-contained snapshots and durable match events

- **Kind / runs / depends:** TDD; `P/N/W`; MP-020, MP-023, MP-027, MP-031–036.
- **Red:** drop a snapshot; subsequent complete entity state recovers without waiting for it. Deliver spawn/despawn/health/ammo events out of order or twice; identities/events prevent resurrection/double application. Join while entities spawn, die, collect items or the round resets: a staged baseline plus subsequent changes produces coherent current state before readiness. Bounded catch-up overflow requests a fresh baseline rather than partial admission.
- **Green / seam:** world/owner/NPC snapshots, command ack, initial capture tick/event watermark and bounded lifecycle ledger. Stage initial records, catch up to a declared current-session/round barrier and acknowledge readiness before spawning. Start self-contained; add delta baselines only if MP-083 justifies them, with recovery tests first.
- [ ] **Complete when:** sequence tests and real peers converge after bounded delivery gaps, packet sizes are measured, and payload splitting does not require an unbounded reassembly buffer.

#### MP-037a — Assemble a bounded baseline in owner storage

- Bind portable staging to the current join identity. Reuse the wire manifest checks and accept only canonical chunk lengths and offsets within the owner-supplied buffer. Expose a completed byte view once on matching end. A trusted round advance invalidates old receipt state. [Staging contract](multiplayer-implementation-contracts.md#client-side-baseline-staging).
- **Implemented / Windows pending.** The initial two-chunk assembly failed before implementation. Reviewed tests cover decoded frames and datagram reuse, exact storage limits, reordering, duplicates, conflicting updates, early end, reset, and all 4,096 chunk indices. Record framing and aggregate buffer reservation have separate tests in MP-037b/c. Game record decoding and engine integration remain open. [Tests](../../src/test/multiplayer/portable/BaselineStagingTests.cpp).
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) collects a passing `baseline-staging.xml` on Windows.

#### MP-037b — Validate the complete baseline record stream

- Check staged identity, manifest, and byte count. Frame the declared records with a kind and bounded payload length, validate each through the supplied schema, and expose an ordered cursor after the full stream passes. [Record framing contract](multiplayer-implementation-contracts.md#baseline-record-validation).
- **Implemented / Windows pending.** The literal two-record fixture failed before implementation. The reviewed tests cover stale identities, malformed suffixes, schema rejection, exact counts, the full `u16` payload length, and a header split across chunks. Concrete entity schemas and world import follow as separate work. [Tests](../../src/test/multiplayer/portable/BaselineRecordsTests.cpp).
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) collects a passing `baseline-records.xml` on Windows.

#### MP-037c — Bound aggregate baseline staging reservations

- Reserve bytes and a buffer place from one serialized owner budget before taking backing storage. Each receiver owns a reservation covering its full span through completion and same-map reset. Destruction returns both charges. [Aggregate budget contract](multiplayer-implementation-contracts.md#aggregate-baseline-staging-budget).
- **Implemented / Windows pending.** Reviewed tests failed against the unbounded reserve path. They cover both exact limits, zero-byte transfers, oversized requests, failed attempts, move and destruction, invalid buffer bindings, and reuse through completion and round reset. Production limits and allocator integration require later engine evidence. [Tests](../../src/test/multiplayer/portable/BaselineStagingBudgetTests.cpp).
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) collects a passing `baseline-staging-budget.xml` on Windows.

#### MP-037d — Replace a staged baseline within its round

- Accept an owner-selected declaration with a newer baseline ID and capture tick and a current or newer event watermark. Validate identity, manifest, and storage before clearing the previous receipts. Reuse the existing reservation and require the selected baseline ID at record validation. [Replacement contract](multiplayer-implementation-contracts.md#same-round-baseline-replacement).
- **Implemented / Windows pending.** Reviewed tests failed before replacement and baseline ID validation existed. They cover stale data, invalid replacements preserving in-progress and completed transfers, storage reuse, wrap and half-range serials, and world reset. MP-037e covers server retry limits and readiness coordination. [Tests](../../src/test/multiplayer/portable/BaselineRebaseTests.cpp).
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) collects a passing `baseline-rebase.xml` on Windows.

#### MP-037e — Gate server rebases and retire stale barriers

- Select a baseline before declaring readiness. Share freshness checks with the receiver. Replace the selection and clear the old barrier while preserving the synchronization deadline. Close on a fourth valid rebase in a rolling 60-second window. [Server rebase contract](multiplayer-implementation-contracts.md#server-side-baseline-rebase).
- **Implemented / Windows pending.** Reviewed tests failed before server replacement existed. They cover selection, stale barriers, rejected requests preserving retry places, exact synchronization and rolling-window deadlines, history across round resets, and wrapped server/receiver handoffs. Live catch-up scheduling and transport integration remain open. [Tests](../../src/test/multiplayer/portable/PeerRebaseTests.cpp).
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) collects a passing `peer-rebase.xml` on Windows.

#### MP-037f — Retain a bounded server catch-up stream

- Bind a portable queue to the selected baseline and receiver. Copy serialized events into caller-owned storage, enforce contiguous sequences and count and byte limits, and retire only after reliable submission. Report rebase on overflow and preserve the observed watermark for the replacement capture. [Retention contract](multiplayer-implementation-contracts.md#server-catch-up-event-retention).
- **Implemented / Windows pending.** The reviewed tests failed before queue retention existed. They cover exact capacities, scope and sequence rejection, failed submissions, both storage rings, overflow, and an owner handoff to a replacement baseline. The first event codec is MP-020i. Live capture, scheduling, and application remain open. [Tests](../../src/test/multiplayer/portable/CatchUpEventQueueTests.cpp).
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) collects a passing `catch-up-event-queue.xml` on Windows.

#### MP-037g — Gate client readiness on applied catch-up state

- Confirm the selected baseline import, advance the applied watermark through consecutive events, and hold later events at the declared barrier. Return its exact acknowledgement after snapshot application. A retry reuses the applied barrier, and replacement captures cover the applied frontier. [Client catch-up contract](multiplayer-implementation-contracts.md#client-catch-up-and-barrier-application).
- **Implemented / Windows pending.** Reviewed tests failed before client application tracking existed. Review also reproduced a replacement that predated an already applied snapshot. The suite covers early and failed application, stale scopes and duplicates, finite barrier and retry behavior, zero-event catch-up, wrap, rebase, and a typed acknowledgement handoff to the server. [Tests](../../src/test/multiplayer/portable/ClientCatchUpTests.cpp).
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) collects a passing `client-catch-up.xml` on Windows.

#### MP-037h — Retain retired combatant identities on the client

- Register active body identities from trusted baseline or lifecycle data. Classify snapshot targets by exact world, participant, slot, generation, and life. A valid despawn records the slot's retired generation so delayed snapshots and replayed registrations cannot revive it. [Replica identity contract](multiplayer-implementation-contracts.md#client-combatant-replica-identity).
- **Implemented / Windows pending.** The first tests on base `bde05b460` exposed an erased registration losing its retirement history and accepting a replayed body. Reviewed tests cover conflicts, unknown and stale generations, exact duplicates, slot reuse, round and session scope, the 32-body cap, the last valid slot, and history across 300 retirements. The existing catch-up despawn handoff now uses the production replica registry, so a stale body leaves both the replica and readiness watermark intact. All 29 portable tests passed in Debug, Release, and ASan/UBSan on macOS arm64. Fixtures use literal data and no seed or assets. [Registry tests](../../src/test/multiplayer/portable/CombatantReplicasTests.cpp), [catch-up handoff](../../src/test/multiplayer/portable/CatchUpDespawnTests.cpp).
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) records passing `combatant-replicas.xml` and `catch-up-despawn.xml` on Windows. Live snapshot acceptance continues in MP-037i.

#### MP-037i — Gate live combatant snapshot application

- Seed the per-body tick from trusted imported state. Require the current receiver and world, exact body identity, a newer tick, and a locally applied event frontier that covers the update. Record the tick after successful application only. [Live snapshot contract](multiplayer-implementation-contracts.md#live-replica-snapshot-application).
- **Implemented / Windows pending.** The first tests on base `ac8bfd2cc` exposed out-of-order and duplicate updates overwriting state. Reviewed coverage includes recovery after loss, per-body ticks, applied-event gating with the real catch-up tracker, failed application and retry, serial wrap and ambiguity, old lives, and a new world epoch. All 30 portable tests passed in Debug, Release, and ASan/UBSan on macOS arm64. Fixtures use literal data and no seed or assets. [Snapshot tests](../../src/test/multiplayer/portable/ReplicaSnapshotTests.cpp).
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) records a passing `replica-snapshot.xml` on Windows. Batch framing and typed public bodies are covered by MP-020j and MP-020k. Typed dispatch follows in MP-037j.

#### MP-037j — Dispatch decoded live snapshots through the replica registry

- Require the admitted tracker identity and the matching replica world. Open dispatch after successful synchronization and accept only ticks strictly newer than the applied barrier. Apply typed records independently against the current event watermark and return ordered outcomes for retry or repair. [Dispatch contract](multiplayer-implementation-contracts.md#typed-live-snapshot-dispatch).
- **Implemented / Windows pending.** The first test on base `4983ccb9f` showed an eligible wire snapshot failing to reach its world callback. Reviewed tests cover pre-barrier and failed synchronization, identity mismatches, event deferral, retries, unknown and retired lives, independent records after reordering, same-round rebase, and tick and event wrap. All 33 portable tests passed in Debug, Release, and ASan/UBSan on macOS arm64. Fixtures encode and decode real snapshot batches and use no seed or game assets. [Dispatch tests](../../src/test/multiplayer/portable/ReplicaSnapshotDispatchTests.cpp).
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) records a passing `replica-snapshot-dispatch.xml` on Windows. Bounded retry storage follows in MP-037k.

#### MP-037k — Bound deferred live snapshot retries

- Retain owned records waiting for events or trusted bodies within eight batch slots. Keep the latest tick per body and event requirement, retry newest first, and discard held state on a trusted connection, world or barrier change. Report repair for capacity overflow or world application failure. [Retry contract](multiplayer-implementation-contracts.md#bounded-live-snapshot-retry).
- **Implemented / Windows pending.** On base `06bf4403c`, the reviewed tests exposed the missing deferred retry path. Coverage includes mixed batches, partial supersession at capacity, watermark and tick order, callback failure, old lives, rebases, and a new connection in the same world. Implementation review reproduced an obsolete same-tick copy occupying storage after another copy applied. The corrected suite passed all 34 portable tests in Debug, Release, and ASan/UBSan on macOS arm64. Fixtures use real typed batches without a seed or game assets. [Retry tests](../../src/test/multiplayer/portable/ReplicaSnapshotDispatchTests.cpp).
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) records a passing `replica-snapshot-queue.xml` on Windows. The public combatant baseline codec follows in MP-037l. Runtime retry scheduling and repair/rebase signaling remain open.

#### MP-037l — Encode and validate public combatant baselines

- Reuse the typed combatant bodies in the reliable baseline stream. Match the admitted receiver and selected capture boundary, enforce the shared roster cap and reject repeated participants and slots. Return owned decoded state and an exact manifest from atomic encoding. [Public baseline contract](multiplayer-implementation-contracts.md#public-combatant-baseline-records).
- **Implemented / Windows pending.** Independent mixed golden records and the reviewed transfer tests failed on base `d7a595614`. The suite covers empty and 32-body captures, selected scope, truncated and malformed later records, output preservation, and a real staging transfer with reverse chunk order. Review reproduced a malformed foreign capture being reported as a baseline mismatch before scope validation. The corrected suite passed all 35 portable tests in Debug, Release, and ASan/UBSan on macOS arm64. Fixtures use literal inputs and no assets. [Baseline tests](../../src/test/multiplayer/portable/CombatantSnapshotTests.cpp).
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) records a passing `combatant-baseline.xml` on Windows. Transactional public combatant import follows in MP-037m. Private and other world records remain open.

#### MP-037m — Commit public combatant baseline imports atomically

- Preflight the selected capture and complete replica replacement. Commit the roster through an atomic world callback, retire replaced lives, seed the current bodies at the capture tick, and confirm its applied event watermark once. [Import contract](multiplayer-implementation-contracts.md#public-combatant-baseline-import).
- **Implemented / Windows pending.** The first import test and reviewed suite failed on base `cc9c7ad71`. Coverage includes failed application and retry, conflicting or retired identities, occupied-slot replacement, stale capture and serial wrap, empty rosters, duplicate delivery, and catch-up acknowledgement. Review reproduced rewind on reconnect after an empty capture. The corrected suite passed all 36 portable tests in Debug, Release, and ASan/UBSan on macOS arm64. Fixtures use typed public captures and no game assets. [Import tests](../../src/test/multiplayer/portable/CombatantBaselineImportTests.cpp).
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) records a passing `combatant-baseline-import.xml` on Windows. Public barrier snapshot transfer follows in MP-037n. The concrete engine world callback and private and other world records remain open.

#### MP-037n — Stage the public combatant barrier snapshot

- Assign bound tag `0x0c` for canonical roster chunks carrying the exact declared barrier. Reuse the baseline storage budget and assembler, then return independently owned typed state. [Chunk layout](multiplayer-implementation-contracts.md#public-combatant-barrier-chunks), [staging contract](multiplayer-implementation-contracts.md#client-public-combatant-barrier-staging).
- **Implemented / Windows pending.** The independent golden frame and reviewed tests failed on base `4b28bd7e6`. Coverage includes exact wire sizes, malformed and aliased buffers, empty rosters, invalid or conflicting fragments, stale scopes, bounded storage, and a maximum-size transfer arriving out of order. Review reproduced an impossible record byte total reserving conflicting metadata ahead of a valid transfer. The corrected suite passed all 37 portable tests in Debug, Release, and ASan/UBSan on macOS arm64. Fixtures use literal inputs and no game assets. [Barrier tests](../../src/test/multiplayer/portable/CombatantBarrierTests.cpp).
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) records a passing `combatant-barrier.xml` on Windows. Public barrier application follows in MP-037o. Transport scheduling remains open.

#### MP-037o — Apply the staged public barrier before acknowledging readiness

- Require the exact staged barrier and applied event frontier. Commit the roster through the shared replica transaction, seed the barrier tick, and generate a retryable acknowledgement after application. [Application contract](multiplayer-implementation-contracts.md#public-combatant-barrier-application).
- **Implemented / Windows pending.** The first application and reviewed suite failed on base `2c6e12f8d`. Coverage includes early and foreign snapshots, failed callback and retry, a real catch-up despawn, live packet ordering, rebase, empty wrapped captures, and duplicate acknowledgement after later updates. The portable handoff passes the actual encoded acknowledgement to the server join tracker. All 38 portable tests passed in Debug, Release, and ASan/UBSan on macOS arm64. Fixtures use literal inputs and no game assets. [Application tests](../../src/test/multiplayer/portable/CombatantBarrierApplyTests.cpp).
- [ ] **Complete when** the [portable and peer batch](multiplayer-checkpoints/w0.md#run-the-portable-and-peer-batch) records a passing `combatant-barrier-apply.xml` on Windows. The engine world adapter and live transport scheduling remain open.

### MP-038 — Make death, score, round flow, and spectator state authoritative

- **Kind / runs / depends:** TDD; `P/W`; MP-004, MP-033, MP-035, MP-037.
- **Red:** apply a trusted test damage result twice; one death/frag occurs. Test suicide, disconnected killer, stale life and first-reached 20-minute/50-frag defaults. Results/intermission advance automatically to a new round on the same arena, with fresh epoch/lives and no prior-round damage/events. Active-match join waits for loading/synchronization; spectator selection grants no command authority over the viewed actor.
- **Green / seam:** authoritative DM phase machine and scoreboard/kill feed/results in existing `game_sv_*`/`game_cl_*` code. Keep the same connections across automatic same-arena rounds; changing map requires server restart. Use trusted test damage until MP-057 connects real shots; no peer can invoke that test seam.
- [ ] **Complete when:** a short scripted engine match reaches its expected winner/score/restart and every client displays the same results without legacy economy requirements.

### MP-039 — Operate the initial version through configuration and console

- **Kind / runs / depends:** TDD + usability GATE; `P/W`; MP-004, MP-022–023, MP-026, MP-028, MP-031, MP-033, MP-035–038.
- **Red:** configure the one arena, bind/port/admission, basic loadout/pickups, round limits, respawn/protection and bot fill/cap/skill; invalid values leave effective settings intact and report a reason. Connect/disconnect by client console and inspect network/loading failures. Apply bot/rule edits at a declared boundary; attempting a live map change reports that restart is required. Round restart/shutdown invalidates old work safely.
- **Green / seam:** reuse existing console/configuration entry points, with checked settings, effective-state/status output, participant diagnostics and explicit immediate/next-round/restart-only semantics. Provide real command names/examples in the runbook after implementation, not invented executable instructions. Keep credentials out of logs and scope privileged changes to the local server owner; no new hosting/join menus or remote admin service is required.
- **Local Play with Bots implemented / Windows pending.** The Multiplayer menu filters Deathmatch maps for bot assets and starts an owned dedicated server on IPv4 loopback. The server builds the selected 1–31 stalker roster at match start and each round restart. The server applies the selected Easy, Normal, or Hard fire reaction delay to each spawned stalker. The client joins after the child confirms the requested roster size and difficulty. Disconnect, cancellation and startup failure close the child. [Menu validation](multiplayer-checkpoints/w0.md#play-with-bots-from-the-multiplayer-menu).
- [ ] **Complete when:** a tester can configure, start, join, inspect, restart rounds and stop a packaged Windows session using documented commands, including bot-fill changes and stable failure messages. Existing HUD/scoreboard/results continue to reflect authoritative state.

## Movement, prediction, and interpolation

### MP-040 — Drive the existing player controller from commands

- **Kind / runs / depends:** TDD + engine characterization; `P/W`; MP-004, MP-031–032, MP-034–036.
- **Red:** replay fixtures for walking/diagonals, acceleration, sprint, crouch, jumping/landing, stance clearance, stairs/slopes and illegal movement. Partition rendering at 30/60/144/240 FPS while commands remain identical. Limits and collisions hold within measured tolerances.
- **Green / seam:** shared `SimulatePlayerCommand` boundary using [ActorInput.cpp](../../src/xrGame/ActorInput.cpp), [Actor_Movement.cpp](../../src/xrGame/Actor_Movement.cpp), and [PHMovementControl.cpp](../../src/xrGame/PHMovementControl.cpp). Fake external collision only for pure controller cases; Windows tests must use the actual controller/ODE path.
- [ ] **Complete when:** server, client prediction, and a scripted bot invoke the same movement rules; old transform-forwarding cannot override the result. Preserve the characterized SP movement path.

### MP-041 — Restore the complete replay state

- **Kind / runs / depends:** TDD; `P/W`; MP-036, MP-040.
- **Red:** snapshot/restore mid-jump, crouch transition, landing, ladder mount/climb/dismount, recoil, equip, chamber operation and reload; simulate the next commands and compare with uninterrupted execution. A removed/replaced ladder invalidates its reference safely. An omitted timer/controller field must make at least one test fail.
- **Green / seam:** explicit replay state for controller internals, contact/stance state, weapon state and timers around [actor_mp_client.cpp](../../src/xrGame/actor_mp_client.cpp), [actor_mp_state.h](../../src/xrGame/actor_mp_state.h), and movement support. Do not serialize unrelated whole-world state.
- [ ] **Complete when:** all selected transitions restore within declared tolerances on Windows; serialization round trips alone do not count as proving resumed behavior.

### MP-042 — Reconcile acknowledged commands and replay the rest

- **Kind / runs / depends:** TDD; `P/W`; MP-032, MP-037, MP-040–041.
- **Red:** predict commands 1–10, receive an authoritative state after command 6, restore it, and replay only 7–10. Duplicate/older snapshots do not rewind newer state; history overflow/missing state causes an explicit reset. Test bounded recovery under seeded loss/reorder.
- **Green / seam:** bounded prediction ring and owner-snapshot reconciliation using the shared simulation path. Stop the old whole-world correction path from also correcting actors owned by the new path; legacy actors remain on their existing route.
- [ ] **Complete when:** the injected divergence converges after authority arrives, only executed commands are discarded, and correction distance/frequency are recorded in a real impaired Windows scenario.

### MP-043 — Suppress irreversible side effects during replay

- **Kind / runs / depends:** TDD; `P/W`; MP-011, MP-036, MP-042.
- **Red:** predict, correct and replay the same fire/jump/pickup/reload inputs repeatedly; sound, particles, inventory events, damage and bot hearing are not emitted again. A genuinely new event after correction still emits once.
- **Green / seam:** explicit simulation context and stable event IDs separating simulation output from presentation/gameplay delivery in actor/weapon/inventory code. Do not suppress legitimate server-authoritative actions along with replay effects.
- [ ] **Complete when:** an event recorder and a Windows audio/effects trace show exactly the intended emissions for prediction, replay, rejection and confirmation.

### MP-044 — Smooth presentation without moving collision incorrectly

- **Kind / runs / depends:** TDD; `P/W`; MP-041–043.
- **Red:** a small error corrects collision immediately and decays the visual offset monotonically; large error/teleport/respawn clears it. Frame partition does not change configured settling behavior beyond tolerance. Correction against a wall cannot smooth authoritative collision through it.
- **Green / seam:** separate render/camera offset from controller transform, with bounded decay and explicit reset reasons. Mouse-look remains responsive independently of command/snapshot frequency.
- [ ] **Complete when:** math tests pass and Windows wall/stair/respawn captures confirm acceptable motion using tolerances selected in MP-004 and refined at this gate.

### MP-045 — Interpolate remote humans and bots from snapshots

- **Kind / runs / depends:** TDD; `P/W`; MP-023, MP-037, MP-040.
- **Red:** interpolate known timestamped poses including angle wrap; ignore out-of-order stale states; bound extrapolation after loss. Spawn/life change/teleport resets the buffer. Bot and human representations obey the same timeline/stance conventions.
- **Green / seam:** bounded remote snapshot buffers with explicit render time and jitter adjustment. Move transform/stance/view/animation state consistently; disable conflicting legacy interpolation only for migrated entities.
- [ ] **Complete when:** deterministic trajectory tests and impaired Windows captures show stable remote motion, no old-life blending, and no endless extrapolation.

### MP-046 — Estimate clock offset and approved view time

- **Kind / runs / depends:** TDD; `P/N/W`; MP-011–012, MP-031–032, MP-037, MP-045.
- **Red:** offset samples with jitter/outliers/asymmetric delay cannot jump time beyond policy; negative/future/old command times are clamped or rejected. Handle reconnect and inherited 32-bit time wrap. A fixed numerical fixture detects double subtraction of RTT/interpolation.
- **Green / seam:** monotonic server tick/time conversion, bounded offset estimator and server-approved interpolation allowance. Do not assume exact one-way latency from RTT; distinguish command execution, receipt, and rendered remote-view times.
- [ ] **Complete when:** timeline logs and numerical tests agree on chosen query times, and a peer cannot increase compensation by claiming arbitrary clock/view offsets.

### MP-047 — Define dynamic-contact prediction limits

- **Kind / runs / depends:** SPIKE then TDD for selected behavior; `P/W/H`; MP-004, MP-040–046.
- **Observe / Red:** characterize doors, moving platforms, props and player collisions supported by the arena. For each included interaction, add a scenario where a late authority update corrects a contact; the actor must not retain impossible velocity/grounded state or penetrate solid cover.
- **Green / seam:** capture/replay required contact state or constrain the interaction explicitly in the first ruleset. Record deferred abilities/maps. Do not assert bit-identical ODE behavior across hosts; use measured invariant/tolerance tests.
- [ ] **Complete when:** every arena interaction is either covered by a passing Windows fixture or explicitly excluded from the release rules/content, with the movement timing/feel gate recorded.

## Combat, presentation, and hybrid decisions

### MP-050 — Admit firing from authoritative actor and weapon state

- **Kind / runs / depends:** TDD; `P/W`; MP-023, MP-032, MP-034, MP-036, MP-046.
- **Red:** wrong weapon/actor/life, duplicate shot, excess cadence, empty chamber, reload/equip conflict, impossible origin or out-of-policy direction is rejected. An accepted legal fire command allocates one authoritative shot ID and consumes ammo once.
- **Green / seam:** common shot-admission boundary before collision, using server-owned movement/weapon state. Human requests use validated command timing; NPC object-handler requests bind to the living bot participant and authoritative execution tick without a fabricated session/RTT. A client target claim is diagnostic input at most, never proof of a hit.
- [ ] **Complete when:** every projectile/hitscan implementation and NPC fire request passes the same admission contract; no alternate legacy hit event bypasses it.

### MP-051 — Isolate shot randomness and reconstruct gameplay aim

- **Kind / runs / depends:** TDD; `P/W`; MP-011, MP-036, MP-050.
- **Red:** fixed weapon state/shot sequence yields expected spread/recoil bounds and directions; unrelated cosmetic/AI random calls do not change them. Client-supplied seeds cannot select arbitrary spread, damage or ricochet. Restoring weapon state reproduces the necessary prediction inputs.
- **Green / seam:** server-owned per-shot random state and shared gameplay aim calculation around [ShootingObject.cpp](../../src/xrGame/ShootingObject.cpp) and weapon fire code; keep camera-only recoil distinct.
- [ ] **Complete when:** seeded fixtures, replay and server validation agree on gameplay direction within declared encoding tolerance without relying on a global random-call order.

### MP-052 — Record historical collision proxies and life boundaries

- **Kind / runs / depends:** TDD; `P/W`; MP-023, MP-031, MP-035, MP-040–041, MP-047.
- **Red:** sample known moving/crouching head/torso/limb volumes at tick boundaries and between samples, for both human actor and native stalker body fixtures. Queries outside retained history, across teleport, before spawn or into a different life never interpolate invalid poses. Relevant moving blockers use explicit history too.
- **Green / seam:** bounded history ring and pure collision-proxy query layer with adapters for authoritative human and NPC animation/body state. Keep queries separate from the live ODE world; validate stalker pose updates on `xrRender_DS0`, including animation-driven movement, rather than relying on a rendering client or a player-only pose serializer.
- [ ] **Complete when:** analytic fixtures and a dedicated Windows pose/hit-region test agree, history remains bounded, and queries cannot mutate live entities.

### MP-053 — Select bounded historical shot query times

- **Kind / runs / depends:** TDD; `P/W`; MP-046, MP-050, MP-052.
- **Red:** with fixed fire/view/receipt times and a configured compensation window, assert the exact selected timeline. Test old/future arrivals, asymmetric delay, spoofed interpolation, dead shooter, current target life and late simultaneous shots.
- **Green / seam:** explicit policy object/functions for firing time, target/blocker query time, maximum compensation and trade-kill behavior. Keep exploratory prototype policy values named and versioned; finalize them at MP-061.
- [ ] **Complete when:** packet reordering within the defined tick adjudication window cannot arbitrarily decide ties, and debug output explains accepted/rejected timing numerically.

### MP-054 — Implement the historical hitscan prototype

- **Kind / runs / depends:** TDD; `P/W`; MP-050–053.
- **Red:** a moving target missed by present-time geometry is hit at the accepted historical pose; an intervening blocker prevents the hit under the documented policy. Verify nearest hit, hit region, max range, stance change, stale life and a true miss using analytically specified geometry.
- **Green / seam:** historical ray/shape queries for one prototype rifle, returning a candidate impact through the common combat pipeline. Never rewind live physics bodies or trust a client-reported intersection.
- [ ] **Complete when:** pure geometry tests and a two-client peeking/moving-target Windows scenario validate the same hit decisions and query times.

### MP-055 — Isolate time-stepped projectile simulation

- **Kind / runs / depends:** TDD; `P/W`; MP-011, MP-031, MP-050–051.
- **Red:** known no-drag flight matches an analytic trajectory within tolerance; changing render partition does not change authoritative flight. Swept segment collision hits a thin obstacle crossed within one step. Lifetime/range/work limits retire projectiles predictably.
- **Green / seam:** extract/adapt the real [bullet manager](../../src/xrGame/Level_Bullet_Manager.cpp) step and collision-query boundary; use existing drop/drag/material logic where selected. Rays along each flight segment remain ballistic collision detection, not full-range instant damage.
- [ ] **Complete when:** one server-owned rifle projectile is reproduced in pure fixtures and the Windows engine without running particles/sound in its simulation step.

### MP-056 — Catch up delayed projectile launches through history

- **Kind / runs / depends:** TDD; `P/W`; MP-046, MP-052–053, MP-055.
- **Red:** a late launch crosses a target/blocker only during an intermediate historical flight segment; catch-up detects that crossing at the appropriate time. Test launch beyond allowed history, work-cap exhaustion, transition into the present tick, and target respawn during flight.
- **Green / seam:** bounded segmented catch-up using MP-055's production step and MP-052's proxy queries. Define failure/over-budget handling; do not apply full hitscan rewind again. Treat any extra view-delay-offset policy as a distinct comparison with its own fixtures.
- [ ] **Complete when:** a numerical flight/time fixture and impaired Windows scenario agree, and recorded cost remains bounded per shot without transforming flight into instant full-range hitscan.

### MP-057 — Apply confirmed damage and death exactly once

- **Kind / runs / depends:** TDD; `P/W`; MP-023, MP-034, MP-038, MP-050; use MP-054/056 results in integration.
- **Red:** repeated impact/damage events, shotgun pellets, a ricochet revisiting a target, late old-life hits, and a kill followed by duplicate confirmation obey an explicit per-impact damage policy. Reordered network delivery cannot award a second kill or alter authoritative health directly.
- **Green / seam:** server damage/impact ledger keyed by shot, allowed impact/pellet, target and life; authoritative health/death/score updates and durable confirmation. Audit [bullet hit events](../../src/xrGame/Level_bullet_manager_firetrace.cpp) and all enabled DM damage sources, including explosives/melee/environment.
- [ ] **Complete when:** trusted collision results reach the DM rules, forged peer hit packets do not, and all clients converge on health/kill feed/score after duplicate/lost notifications.

### MP-058 — Apply the selected material, penetration, and explosive rules

- **Kind / runs / depends:** TDD; `P/W`; MP-004, MP-051, MP-054–057.
- **Red:** controlled layered materials produce the specified remaining energy/range and hit order; seeded ricochets remain bounded; no hit skips opaque cover unless the weapon/material rule allows it. Grenade/rocket launch, fuse/impact, splash occlusion and duplicate explosion apply once.
- **Green / seam:** common material/damage policy around [Level_bullet_manager_firetrace.cpp](../../src/xrGame/Level_bullet_manager_firetrace.cpp) and existing projectile/explosion code. Hitscan penetration is optional policy, independent of flight time. Explosives initially use current-world authority rather than full historical blast rollback.
- [ ] **Complete when:** selected prototype weapons have explicit material/explosive rules with fixtures; unsupported mechanics are excluded rather than silently approximated.

### MP-059 — Select collision behavior per weapon/ammunition profile

- **Kind / runs / depends:** TDD; `P/W`; MP-020, MP-022, MP-036, MP-050–058.
- **Red:** mixed hitscan/projectile profiles dispatch into the correct collision behavior while sharing admission, IDs, damage and content verification. A client's altered profile cannot change the server result; a bot uses the same profile as a human.
- **Green / seam:** server-owned weapon/ammunition model configuration and content manifest. Add one example mixed roster without selecting the final product rules; keep one clear collision model per shot in this item.
- [ ] **Complete when:** a mixed-weapon match reproduces expected timing/material decisions; adding a hitscan weapon cannot bypass cadence/ammo rules or switch a ballistic weapon to instant damage.

### MP-060 — Predict local effects and reconcile confirmed combat

- **Kind / runs / depends:** TDD + visual check; `P/W/H`; MP-036–037, MP-042–043, MP-050, MP-055, MP-057.
- **Red:** local fire emits recoil/flash/sound/animation without waiting for an RTT; rejection reconciles displayed ammo. Confirmation/replay creates no duplicate tracer/casing/explosion. No damage hitmarker/death is presented as confirmed before authority. Remote clients converge after event loss.
- **Green / seam:** presentation event mapping in [WeaponMagazined.cpp](../../src/xrGame/WeaponMagazined.cpp), weapon HUD and combat UI; match predicted/server projectile IDs and smooth cosmetic corrections. Generate authoritative bot sound stimuli independently of audible effects.
- [ ] **Complete when:** event tests pass and Windows captures show immediate local response with one accepted/rejected shot presentation for both collision models. This presentation hybrid is available regardless of final gunplay selection.

### MP-061 — Compare and select gunplay, timing, and fairness rules

- **Kind / runs / depends:** SPIKE + GATE; `W/H`; MP-004, MP-047, MP-050–060.
- **Observe first:** use the same arena/weapon handling to compare hitscan rifle, ballistic rifle and mixed roster at 0/50/100/150/200 ms RTT, including moving targets, peeks, moving cover, projectile leading, confirmation delay and CPU/projectile counts. Capture subjective playtest notes alongside quantitative traces.
- **Deliver / seam:** a decision record choosing hitscan-oriented, retained ballistics or weapon-based hybrid; list final weapon profiles, material/compensation/trade-kill policies, and whether a distance-based experiment is wanted. Define numeric correction/time budgets from the working prototype and re-estimate remaining work.
- [ ] **Complete when:** the selection and rationale are recorded explicitly. No test or unattended agent is allowed to decide product feel merely by choosing the fastest/cheapest implementation; independent infrastructure work can continue while this decision is pending.

### MP-062 — Complete the selected weapon roster and visual flow

- **Kind / runs / depends:** TDD; `P/W/H`; MP-035–038, MP-054–061; MP-066–067 only if distance hybrid selected.
- **Red:** parameterize action/collision/damage fixtures over every selected weapon, ammo type and fire mode; include equip/death/respawn/late join. Add a regression fixture for every discrepancy found while converting prototype profiles to the actual roster.
- **Green / seam:** apply the chosen rules to the small DM arsenal and client UI/effects; keep unfinished alternative models development-only. Ballistics/hybrid selection retains the necessary historical flight tests; hitscan selection does not require unsupported advanced ballistic mechanics to ship.
- [ ] **Complete when:** all selected roster profiles pass the shared contracts on Windows and human review confirms consistent handling, feedback and simple-DM UI.

### MP-066 — Specify a distance-based hybrid experiment

- **Kind / runs / depends:** conditional SPIKE + GATE; `P/W/H`; MP-053–061; explicit selection at MP-061.
- **Observe first:** compare an instant initial segment plus projectile continuation against the other prototypes. Specify initial range, removed travel time, handoff velocity/drop, remaining energy/range, penetration, target/blocker timelines and repeated-target policy. Evaluate whether its feel/cost benefit justifies another collision path.
- **Deliver / seam:** independent numerical examples and an executable fixture specification; estimate MP-067 before accepting it. It is valid to defer this experiment and retain a weapon-based/presentation hybrid.
- [ ] **Complete when:** the distance rule is explicitly selected with measurable expectations, or recorded as deferred with MP-067 excluded from the IP release gate.

### MP-067 — Implement and verify the distance-based handoff

- **Kind / runs / depends:** conditional TDD; `P/W`; selected MP-066, MP-054–060.
- **Red:** place targets just before/at/after the threshold; test an opaque wall before it, penetration across it, a target crossing at handoff, energy exhaustion at the boundary and delayed launch. An impact is never processed twice and continuation cannot gain distance/energy.
- **Green / seam:** carry one shot/impact identity and the selected material/flight state from initial trace into MP-055/056's actual projectile path. Apply the chosen timing once; do not stack independent full rewind allowances.
- [ ] **Complete when:** hand-computed boundary fixtures and impaired Windows comparisons match MP-066's policy, with measured cost and no double damage or visible duplicate projectile.

## Human-like bots and arena navigation

Use the [bot AI design](multiplayer-bot-ai-design.md) for architecture, source research and scenario contracts. Keep the existing stalker brain/body as the preferred implementation beyond its initial integration prototype. MP-070 verifies native-NPC DM participation; a common player-controller rewrite is optional. Confirmed direction: F.E.A.R./Counter-Strike references, similar tactics at every difficulty with aim/reaction differences, and configurable bots filling empty slots. These cases remain implementation work; the design document is not completion evidence.

### MP-070 — Integrate an existing stalker NPC as an authoritative DM bot

- **Kind / runs / depends:** CHAR + TDD + integration GATE; `P/W`; MP-005, MP-013, MP-031, MP-033, MP-035–038, MP-050, MP-052, MP-057. The early proof is MP-005; this item hardens it against the production protocol, combat and pose/history contracts.
- **Observe / Red:** run an existing stalker on the authoritative dedicated side with two remote clients. Exercise NPC movement, sight, fire/reload, FFA target selection, damage, frag attribution, death and fresh-life respawn without a socket. Add failing cases for missing DM integration, client-side AI duplication, stale-life actions, excess cadence/ammo, missing NPC snapshots/pose and dedicated hit-region history. Record collision/stance/speed/accuracy as an explicit NPC capability profile rather than asserting identical human motor output.
- **Green / seam:** retain [CAI_Stalker](../../src/xrGame/ai/stalker/ai_stalker.cpp), its combat planner and applicable body/movement/object-handler services. Add narrow participant/lifecycle, NPC snapshot/animation and common authoritative shot/damage adapters. Isolate inappropriate ALife/faction assumptions; do not merely remove `net_Export`/`net_Import` early returns and assume mode compatibility. Use a minimal real navigation fixture for initial movement; full map production/route acceptance belongs to MP-071/100–109.
- **Audit:** use the [native-NPC integration checklist](multiplayer-implementation-contracts.md#6-native-npc-integration-checklist) for actor/client assumptions in respawn/loadouts, damage/armor, frags, relations, spectator/HUD, poses and enabled scripts. Classify intended human-only paths separately from shared paths requiring an adapter; do not fix casts by inventing a fake socket.
- [ ] **Complete when:** two independent Windows clients can watch and fight the same server-owned stalker bot, with convergent movement/animation, score, death/respawn and tested hit regions. Record source reuse, remaining adaptations, measured cost and capability differences. Continue this implementation when the gate passes; select a retained fallback only against a documented limitation.

### MP-071 — Build and validate one arena's navigation contract

- **Kind / runs / depends:** integration GATE; `P/W`; MP-004, MP-070, MP-100–109.
- **Observe first:** verify the selected SDK-source or compiled-collision bake route produces a matching native grid and per-map graph/cross-table package. Missing/stale nav, unreachable required locations, insufficient clearance and invalid traversal endpoints must have actionable diagnostics.
- **Deliver / seam:** the [navigation pipeline](multiplayer-navigation-pipeline.md), implemented through MP-100–109, with actual generation/packaging commands and dedicated bootstrap in [Level_load.cpp](../../src/xrGame/Level_load.cpp) / [ai_space.cpp](../../src/xrGame/ai_space.cpp). A dropped-in `level.ai` or a client-only graph load is insufficient; keep full ALife population out of DM startup.
- [ ] **Complete when:** navigation generated from the arena's verified geometry loads on the authoritative dedicated server and a stalker-based bot executes every required route through its real movement/physics, including after map reload. Record artifact hashes, NPC capability profile, node/graph GUIDs and Windows evidence.

### MP-072 — Limit visual perception to observable enemies

- **Kind / runs / depends:** TDD; `P/W`; MP-011, MP-052, MP-070–071.
- **Red:** FOV, distance, occlusion and visibility time govern acquisition. Hold observations/seed constant and move an unobserved hidden enemy; the bot's chosen aim/goal must not change from forbidden knowledge. Respawn invalidates old target life identity.
- **Green / seam:** adapt useful [visual memory](../../src/xrGame/visual_memory_manager.cpp) and [enemy selection](../../src/xrGame/enemy_manager.cpp) behind a restricted perception view. Test pure observations and actual arena collision/visibility separately.
- [ ] **Complete when:** bots cannot aim-track hidden actors through walls, with recorded reasons for acquiring/losing targets in Windows scenarios.

### MP-073 — Hear authoritative stimuli with uncertainty

- **Kind / runs / depends:** TDD; `P/W`; MP-011, MP-043, MP-060, MP-070–071.
- **Red:** authoritative gunshots/footsteps produce bounded uncertain observations only when audible under the chosen attenuation/occlusion rules. A muted dedicated sound device still yields stimuli; cosmetic replay creates none. Hearing an unseen actor does not grant its exact current transform.
- **Green / seam:** authoritative stimulus events and bounded observation uncertainty using concepts from [sound_memory_manager.cpp](../../src/xrGame/sound_memory_manager.cpp). Separate the audible client effect from AI knowledge generation.
- [ ] **Complete when:** a bot investigates the last heard region, cannot precisely track a silently departing hidden target, and duplicate predicted sound never grants extra information.

### MP-074 — Maintain memory and choose DM goals

- **Kind / runs / depends:** TDD; `P/W`; MP-033, MP-035, MP-070–073.
- **Red:** last-seen/heard confidence decays with virtual time; lost target triggers search, not omniscient pursuit. Ammo/health/pickup knowledge and recent exposure select legal seek/fight/recover/rotate goals. Hidden enemy health/reload/pickup changes cannot affect decisions when allowed observations are unchanged. Seeded FFA bots do not share hidden team intelligence or fall into single-player quest/ALife goals. With identical knowledge/personality/tactical state, difficulty does not disable tactics or change tactical evaluations; commitment prevents near-equal-score oscillation and admits valid emergency interruptions.
- **Green / seam:** extend existing combat planner properties/actions and [memory_manager.cpp](../../src/xrGame/memory_manager.cpp) behind restricted inputs; add small utility/hierarchical selection only for choices that need it. Preserve existing action-selection behavior where suitable and expose its rationale. Use hysteresis/cooldowns to avoid switching goals every frame; do not require a second decision framework to pass these cases.
- [ ] **Complete when:** fixture observations produce explainable stable goals, stale knowledge expires, and repeated matches show pursuit/search/rotation without secret world-state access.

### MP-075 — Select cover, flanks, pushes, and retreats

- **Kind / runs / depends:** TDD + scenario review; `P/W/H`; MP-071–074.
- **Red:** a controlled encounter offers exposed/covered/alternate routes; the selected action reflects known threat, health/ammo, escape and travel cost. An observed reload can create a push opportunity; an unobserved reload cannot. Occupied/unsafe cover is not selected blindly.
- **Green / seam:** explicit tactical scoring and action execution, reusing [cover_manager.cpp](../../src/xrGame/cover_manager.cpp) and suitable [combat planner](../../src/xrGame/Legacy/StalkerPlanner/stalker_combat_planner.cpp) logic behind the bot interfaces. Avoid a wholesale planner rewrite.
- [ ] **Complete when:** seeded encounters demonstrate cover, at least one useful alternate approach, sensible disengagement and logged decision inputs; human review confirms those behaviors remain readable in play.

### MP-076 — Execute routes, traversal, avoidance, and stuck recovery

- **Kind / runs / depends:** TDD; `P/W`; MP-070–071, MP-075.
- **Red:** follow required routes with the measured stalker collision/stance/speed profile; test corridors, congestion, changed doors and required jump/ladder links. Block progress and assert timed replan/backtrack/recovery without teleportation, wall crossing or an unvalidated animation shortcut. Record differences from human traversal and any excluded optional shortcuts.
- **Green / seam:** extend existing stalker route following/local avoidance and movement/physics execution with bounded replans and typed traversal actions. Integrate required climb actions with compatible ladder physics; use a local movement adapter if needed. A full player-controller replacement is a retained fallback, not a prerequisite.
- [ ] **Complete when:** the arena route suite passes with multiple moving bots and every stuck fixture resolves or reports an explicit bounded failure/recovery result.

### MP-077 — Model aiming skill for the chosen weapon rules

- **Kind / runs / depends:** TDD + distribution checks; `P/W/H`; MP-051, MP-059, MP-061, MP-070, MP-072–076.
- **Red:** target acquisition cannot fire before configured reaction delay; repeated perception samples cannot restart that delay indefinitely. Test attention switching, loss/reacquisition, bounded yaw/pitch rates/acceleration and time-correlated tracking error. Hitscan aims according to its rules; ballistic aim leads/follows drop using observed motion and handles no-solution cases. Hidden velocity/history access and favorable spread-seed selection cannot improve bot aim.
- **Green / seam:** adapt existing NPC sight/aim/object handling to the selected MP weapon profile, with separately timestamped detection/reaction/action gates. Characterize legacy rank/stance dispersion before normalizing it to MP weapon rules; avoid unintentionally stacking NPC spread with skill error. Difficulty primarily changes aim/reaction and retains the same tactical library/evaluation and personality distribution. Use fixed-seed test sets and declared distribution ranges, not one random K/D sample. Higher difficulty does not change health, legal speed, hidden knowledge or rewind allowance; bot shots use their admitted execution tick.
- [ ] **Complete when:** human/bot weapon semantics agree across selected profiles, precision is bounded, and playtests distinguish skill levels through behavior rather than unfair state advantages.

### MP-078 — Budget and stagger AI work

- **Kind / runs / depends:** TDD + profiling; `P/W`; MP-011, MP-031, MP-070–077.
- **Characterize first:** use the [plain-language scaling assessment](multiplayer-npc-ai-explained.md) and measure effective NPC intervals, alternating vision stages, cached nearest-player scheduling on dedicated, plan reuse and worst individual search cost. Declared scheduler fields are not measured response times, and scheduler checks cannot interrupt one long action/search.
- **Red:** schedule 32 bots whose perception/path jobs become due together; deterministic work limits hold, urgent jobs progress, and lower-priority work does not starve indefinitely. Expensive/invalid searches terminate under limits; NPC movement/physics and weapon execution continue at the authoritative rate, with no double update from the legacy scheduler.
- **Green / seam:** staggered perception/tactical updates, bounded graph/cover queries, caching and per-bot/global budgets in the server scheduler. Begin near the parent plan's 5–15 Hz decision rates; tune from measurements rather than lowering correctness requirements silently.
- **Additional Red:** bot-only and mixed fights keep bounded observation/service age when participants move beyond a cached distance or only the server/spectator camera moves. Include all relevant bot participants in the dedicated relevance policy; acceptable tick times achieved by starving distant bots do not pass. Compare unchanged-plan and simultaneous-replan workloads, and retain per-search limits inside expensive calls.
- [ ] **Complete when:** unit schedule tests and 1/4/8/16/32-bot Windows profiles report bounded work, fairness and missed-deadline counts without sustained tick backlog.

### MP-079 — Run complete mixed matches and evaluate bot behavior

- **Kind / runs / depends:** GATE; `W/H`; MP-004, MP-029, MP-038, MP-045, MP-060, MP-062, MP-070–078.
- **Observe first:** run 30 bots plus 2 independent human clients and a separate 32-bot scenario through full rounds, death/respawn and restart. Record route variety, exposure, reaction/aim distribution, cover/flank/search examples and stuck recovery, not only K/D.
- **Deliver / seam:** a behavior acceptance report with seeded encounter replays, representative captures, known limitations and tuning changes. Include Easy/Normal/Hard comparisons against the agreed similar-tactics/different-aim-and-reaction model, plus bot-fill join/leave/replacement scenarios. Turn observed regressions into the smallest appropriate test before fixing them; do not claim that scenario pass proves bots are indistinguishable from humans.
- [ ] **Complete when:** participants, score and snapshots converge, CPU fits the selected baseline, and human assessment accepts the documented level of bot behavior for the scoped alpha.

## Integration, robustness, and release

### MP-080 — Expose diagnostics needed to explain failures

- **Kind / runs / depends:** TDD for metrics, visual inspection for HUD; `P/W`; MP-027, MP-031–032, MP-037, MP-042, MP-046, MP-053, MP-078.
- **Red:** synthetic counters/timestamps produce correct RTT/jitter, pending bytes, command/snapshot age, interpolation delay, correction distance and tick cost; reset/reconnect does not mix sessions. A rejected shot has a reason and selected timeline; bot cost and live projectiles are attributed separately.
- **Green / seam:** structured per-session telemetry plus an optional net graph/debug hit-volume view. Keep secrets out of logs and avoid per-particle logging or profiling that dominates the workload.
- [ ] **Complete when:** automated cases verify units/aggregation and a Windows capture can explain a correction, late shot, queue stall and costly AI update from the recorded run.

### MP-081 — Exercise the impaired-network matrix end to end

- **Kind / runs / depends:** TDD regression scenarios + GATE; `P/N/W`; MP-012–013, MP-029, MP-038, MP-042–047, MP-057, MP-060, MP-062, MP-080.
- **Red:** script representative interactions across RTT 0/50/100/150/200 ms, jitter 0/10/30 ms, loss 0/1/3/5%, burst loss, duplicates, reorder, bandwidth pressure and asymmetric paths. A deliberately broken ack/history/dedup rule must fail a semantic assertion, not just change a screenshot.
- **Green / seam:** use a small pairwise/edge-case suite per change and a broader scheduled/manual matrix for milestones; real GNS impairment/shaping validates that the deterministic fake has not hidden transport behavior. Record per-direction delay correctly.
- [ ] **Complete when:** the selected matrix passes with bounded queues/corrections and converged match state; overload/disconnect behavior outside the support envelope is explicit and reproducible.

### MP-082 — Load the server with 32 independent protocol clients

- **Kind / runs / depends:** TDD for harness assertions, then GATE; `N/W`; MP-013, MP-022–029, MP-030–038, MP-050, MP-057, MP-062, MP-080.
- **Red:** clients send legal movement/fire, acknowledge real snapshots and exercise join/leave; a 33rd combatant follows capacity policy. Verify that the load generator consumes new-protocol messages rather than merely keeping 32 idle sockets connected. Include selected real rendering clients.
- **Green / seam:** reusable engine-free synthetic client/load mode sharing production codec but independently checking expected server outcomes. Bot-only load remains a separate AI test and cannot satisfy this item.
- [ ] **Complete when:** 32-human-equivalent ingestion/egress, command age, loss, reliable backlog and state convergence are measured on the reference Windows server.

### MP-083 — Measure and meet performance/bandwidth budgets

- **Kind / runs / depends:** measurement GATE; `W/H`; MP-004, MP-062, MP-078–082.
- **Observe first:** profile the agreed arena/hardware at mixed and 32-human-equivalent loads. Initial 50 Hz target: tick p95 at or below 15 ms, p99 below 20 ms with no sustained backlog; client goal is stable 60 FPS at selected graphics settings. Measure byte rates and actual packet sizes against the parent plan's provisional budgets.
- **Deliver / seam:** cost breakdown for controller/ODE, history queries, projectiles, AI/path/cover, encoding and rendering. Add a failing workload fixture before each optimization that changes behavior. Introduce snapshot deltas/interest reduction only when measurements justify them, with loss/baseline/relevance correctness tests.
- [ ] **Complete when:** the chosen budgets are met or explicitly revised with evidence. A 75 Hz profile gets its own tighter acceptance gate; aggregate average FPS cannot hide p99 stalls or growing queues.

### MP-084 — Fuzz protocol and test adversarial inputs without assertions

- **Kind / runs / depends:** TDD + fuzzing; `P/N/W`; MP-020–023, MP-026, MP-030, MP-034, MP-037, MP-050–058.
- **Red:** seed the fuzzer with malformed envelopes/commands/events and replay every discovered crash or excessive-allocation case as a regression. Include decompression expansion, invalid enums/counts/IDs, NaN/Inf, unauthorized events, sequence extremes and bounded command/shot floods.
- **Green / seam:** fuzz the actual checked decoder/dispatch validation boundary with allocation/time limits. Run Windows assertion-disabled negative scenarios and supported sanitizer builds; clean rebuilds are required when enabling `IXRAY_ASAN`.
- [ ] **Complete when:** the versioned corpus is reproducible, no known crash/corruption path remains in scope, and explicit control flow rejects bad peer input in Release/Shipping.

### MP-085 — Soak session lifetimes and restart boundaries

- **Kind / runs / depends:** GATE with regression fixtures for failures; `W`; MP-013, MP-029, MP-035–038, MP-062, MP-078–084.
- **Observe first:** run at least four hours of mixed match traffic, repeated rounds/map reloads, client timeout/reconnect, join cancellation and server shutdown under receive/send activity. Sample memory, handles, threads, entity/history/event/queue counts and trends.
- **Deliver / seam:** bounded multi-process soak scenario with periodic semantic checks and a final consistency assertion, not a long sleep followed by exit code zero. Shrink any failing trace/seed into a short failing regression before fixing it.
- [ ] **Complete when:** no unexplained growth, stale authority, delayed callbacks into freed state or stuck shutdown remains; schedule a longer unattended soak before final release.

### MP-086 — Protect single-player, build variants, and renderer paths

- **Kind / runs / depends:** CHAR + regression GATE; `W`; MP-001, MP-013, MP-028, MP-040–047, MP-062, MP-079, MP-084.
- **Observe / Red:** build/start MP-off SP and MP-on client/dedicated; exercise the selected supported R1/R2/R4 renderer configurations and DS path. Run an existing SP save/load/movement/weapon smoke fixture where formats are intended to remain compatible. A missing test scenario is recorded as unexecuted, not passed.
- **Green / seam:** isolate MP protocol/controller policy and conditional dependencies; add the smallest regression for any cross-mode break. Renderer draw ownership, Lua/thread restrictions and dedicated pose evaluation remain covered by integration checks.
- [ ] **Complete when:** the documented supported matrix passes, single-player formats were not changed incidentally, and future changes know exactly which mode/renderer checks they must rerun.

### MP-087 — Package and launch a reproducible Windows candidate

- **Kind / runs / depends:** TDD for packaging/run checks + GATE; `W/H`; MP-004, MP-028–029, MP-039, MP-062, MP-079, MP-081–086.
- **Red:** stage a clean candidate outside the developer build tree; missing runtime DLL/content/map or mismatched profiles causes an explicit preflight failure. A clean server plus two clients must run without access to developer-only paths or external discovery services.
- **Green / seam:** versioned package/content manifest, matching client/server binaries and delivered checkpoint scripts/runbook with exact setup/launch/working-directory/UDP-port instructions, isolated app data, expected outcomes and automatic result collection. Verify WAN direct IP from another network using the supplied procedure and configured firewall/NAT setup; do not leave launch or log-gathering steps for the tester to invent.
- [ ] **Complete when:** another Windows environment can reproduce the selected DM scenario from the package/runbook, including join, play, reconnect and shutdown; document any deployment prerequisite rather than masking it in tests.

### MP-088 — Accept the scoped IP alpha

- **Kind / runs / depends:** GATE; `W/H`; MP-004, MP-061–062, MP-079, MP-081–087; MP-067 only if selected.
- **Review:** trace each confirmed requirement to the completed items below. Review client responsiveness, compensation fairness, mixed gunplay if selected, simple-DM flow, 32-combatant stability and bot behavior using artifacts plus human playtests. Record remaining defects and deferred features explicitly.
- **Deliver / seam:** release checklist with actual build/content revision, supported hardware/network envelope and known limitations. Checkboxes need their evidence; no claim of production-ready competitive anti-cheat, public matchmaking, native Mac engine support or advanced explosive rollback is implied.
- [ ] **Complete when:** the scoped IP alpha is explicitly accepted with its limitations; Steam service items remain deferred and do not block this gate.

## Deferred Steam integration

### MP-090 — Introduce a tested IP/Steam provider boundary

- **Kind / runs / depends:** TDD; `P/N/W`; MP-022–025, MP-028–029, MP-062; schedule after IP alpha unless a small seam is needed earlier.
- **Red:** run the same admission/gameplay contract with fake IP/Steam providers; endpoint identity/address representation changes without changing commands, snapshots or shot rules. Failure/close semantics remain explicit; IP continues to pass real-peer scenarios.
- **Green / seam:** narrow provider selection around endpoint resolution, runtime ownership and service identity, not a universal networking framework. Audit standalone GNS versus Steamworks headers/symbols/lifetimes before linking both into the same process.
- [ ] **Complete when:** the IP integration is unchanged and the provider contract has executable cases for connect, identity, failure and close with no gameplay provider conditionals.

### MP-091 — Establish Steam service and hosting prerequisites

- **Kind / runs / depends:** SPIKE + external-access GATE; `W/H`; MP-090.
- **Observe first:** confirm usable App ID/Steamworks access, two test users, intended client/dedicated hosting model, authentication requirements and invite/lobby/browser choice. Check the applicable current Valve SDK/service requirements when implementation begins.
- **Deliver / seam:** explicit integration/runbook/secret-handling plan and a service-enabled test environment. Mocked identity or a successful existing Steam overlay initialization is not evidence that authenticated multiplayer/relay access works.
- [ ] **Complete when:** prerequisites are available and validated, or the item remains open with a specific external blocker; continue IP maintenance without pretending a service test passed.

### MP-092 — Bind participant admission to verified Steam identity

- **Kind / runs / depends:** TDD + service integration; `P/W/H`; MP-022–023, MP-034, MP-090–091.
- **Red:** invalid/expired/reused identity credentials, wrong user/session, service failure and disconnect during verification cannot spawn a participant or inherit another user's authority. Test real valid users in addition to mocked failures.
- **Green / seam:** appropriate client/game-server initialization, callbacks and credential validation through the provider; map stable service identity separately from transport handle/entity/life. Keep Steam callbacks subject to the same owner-thread and shutdown contracts.
- [ ] **Complete when:** service-verified identity controls admission, negative service cases fail explicitly, and credentials are absent from logs/artifacts.

### MP-093 — Join through the selected Steam invite/relay path

- **Kind / runs / depends:** TDD for flow, real-service GATE; `W/H`; MP-090–092.
- **Red:** invite/join cancel, unreachable host, full session, incompatible content and peer departure are handled without leaked UI/connection state. Separate users on external networks must join through the selected Steam flow; verify the actual selected route rather than inferring relay use from a successful connection.
- **Green / seam:** selected lobby/invite/endpoint APIs and appropriate P2P/hosted service setup behind the provider. Keep the dedicated/listen hosting choice explicit; do not add host migration unless separately required.
- [ ] **Complete when:** two real users complete a match over the selected service path, diagnosis distinguishes direct and relay routes, and IP development mode still works.

### MP-094 — Package and validate both supported connectivity modes

- **Kind / runs / depends:** GATE; `W/H`; MP-087–088, MP-090–093.
- **Observe first:** run the supported IP/Steam, client/dedicated, login/service-failure and version/content mismatch matrix from a clean package. Repeat disconnect/shutdown and a selected impaired-network gameplay scenario with the service provider enabled.
- **Deliver / seam:** final provider/configuration/deployment runbook and service-specific limitations, using current Valve requirements. Rerun gameplay contracts to demonstrate that Steam integration did not replace or bypass authority/compensation/bot logic.
- [ ] **Complete when:** package and real-service evidence exists for each supported mode; access-unavailable modes remain explicitly unverified.

## Navigation generation and per-level attachment

These items expand MP-071. Follow the [navigation pipeline](multiplayer-navigation-pipeline.md) for source evidence, existing-tool commands, asset layout and proposed new contracts. Existing SDK tools can compile authored sources; a compiled-CForm-to-native-grid route and `level.navlinks` attachment validation are new work. New filenames and tool entry points below are proposals until implemented.

### MP-100 — Inventory map assets and choose the bake route

- **Kind / runs / depends:** SPIKE + GATE; `W/H`; MP-004; can begin during baseline work.
- **Observe first:** start from the user's compiled stock MP maps; inspect resolved collision header/chunks, `level.spawn` ladder/semantic records, `level.game`, existing nav and material definitions. Check for matching genuine SDK sources and perform a bounded one-arena decompile/import experiment if useful; a reconstructed workspace is not the original project. Record converter version/configuration and matching asset overrides.
- **Deliver / seam:** select Route A (genuine sources or a validated reconstructed SDK workspace) or Route B (new compiled-collision baker) for the first arena; record provenance, permitted regions, effective agent profile and required routes. Keep original compiled collision as the validation reference. Do not depend on the unverified in-game grid editor document or confuse the in-repo compiled-file converter with a scene decompiler.
- **Stock prep candidate implemented / Windows pending.** The checked-in `mp_atp` preset uses the cooked map and player starts to drive the standing navigation and cover bake. Play with Bots supplies its reusable armed stalker profile for maps without an authored living Deathmatch stalker. Portable staging uses synthetic cooked inputs. [Stock map runbook](multiplayer-checkpoints/w0.md#prepare-stock-mp_atp-for-play-with-bots).
- [ ] **Complete when:** the chosen input set is reproducible and the generation gap is explicit; re-estimate any new compiled-map baker/cover/export work before treating navigation as ready.

### MP-101 — Read runtime map collision without losing geometry or materials

- **Kind / runs / depends:** TDD; `P` for isolated format/geometry cases, `W`; MP-010, MP-100.
- **Red:** ordinary/chunked collision representations of the same fixture yield equivalent triangles and collision queries. Missing chunks, invalid vertex indices, unsupported versions, duplicate coordinate transforms and inconsistent material mapping fail explicitly. Render-only surfaces never become floors; invisible actor blockers remain barriers.
- **Green / seam:** reuse [CFormIO](../../src/xrCore/FormatParsers/LevelCForm/CFormIO.h) or runtime CDB extraction; validate filename conventions and flattened index semantics against actual [ObjectSpace loading](../../src/xrCore/Collision/xr_area.cpp). Freeze effective VFS collision/material inputs and hashes; do not import `level.geom` as navigation truth.
- **Portable slice implemented / Windows pending.** `ArenaNavPack` reads a regular collision file or its descriptor and numbered parts. It resolves face indices against the combined vertex buffer in file order and preserves winding, world coordinates, and the original 14-bit material IDs. The reader rejects missing parts, invalid lengths or versions, inconsistent counts, nonfinite vertices, and out-of-range indices before returning triangles. The fixtures went RED on material loss and cross-part references over base `d0e32d6fe`. The real packer initially rejected the split fixture and now produces the same ladder links for both layouts. Targeted Debug, Release, and ASan/UBSan tests passed on macOS. The engine's material table remapping, NPC surface filters and real-map VFS parity remain Windows work. [Reader](../../src/utils/ArenaNavPack/CFormReader.cpp), [tests](../../src/test/multiplayer/portable/ArenaCFormTests.cpp).
- [ ] **Complete when:** fixture and actual-map probes agree with Windows runtime static collision and the selected NPC collision filters, including chunked assets and addon/archive overrides, without manual scale/origin corrections.

### MP-102 — Generate or import a layered walk grid for the NPC capability profile

- **Kind / runs / depends:** TDD + existing-tool characterization; `P/W`; MP-100–101.
- **Red:** flat/ramp/stair/low-ceiling/narrow-door/two-floor fixtures produce reachable nodes only where the measured stalker profile fits. Seed expansion stops at arena bounds, forbidden areas, walls and unsupported ledges. Node projection distinguishes vertical layers; missing seeds and unreachable required regions are reported. A future player-controller fallback needs its own profile validation/rebake, not silent reuse of NPC clearance.
- **Green / seam:** Route A: characterize the SDK snap-list/seed generator and import its authored grid; if decompiled, compare candidate paths/materials against original compiled collision. Route B: implement a bounded offline collision sampler/generator using the same fixture contract. Measure step/slope/clearance from actual NPC movement/physics; existing compiler defaults are not proof of traversal. Capability characterization may begin before full MP-070 integration to avoid a navigation/bootstrap dependency cycle.
- **Portable SDK import slice implemented / Windows pending.** `ArenaNavPack` retains native node IDs and directed links from authored `level.ai` versions 8, 10, 11, and 13. It reads version 13's four-byte XZ field, projects a point to a unique node center within its horizontal cell and the caller's height tolerance, and checks required points from one or more seeds with optional node exclusions. The corrected native fixture initially failed on the version-13 offset over base `1f7f73db9`. The audit fixtures also went RED before implementation. Targeted Debug, Release, ASan/UBSan, and packer staging checks passed on macOS. This checks authored walk topology. MP-100 route selection and the measured runtime capability profile remain open. [Importer](../../src/utils/ArenaNavPack/WalkGrid.cpp), [fixtures](../../src/test/multiplayer/portable/ArenaWalkGridTests.cpp), [audit runbook](multiplayer-checkpoints/w0.md#mp-102-authored-walk-grid-audit).
- **Portable seeded generation implemented / Windows pending.** `ArenaNavPack --generate-walk-grid` samples layered standing candidates from regular or split CForm. It uses explicit bounds, seed height tolerance and standing dimensions to flood continuous, supported planes. The sampler follows four native directions, checks swept clearance and support rails, honors forbidden boxes and preserves invisible actor blockers. It reports invalid seeds and unreachable required points, and writes a node recipe for native writing, cover baking and W1 staging. The slice supports flat floors and continuous planar ramps. `--roughness` accepts uneven terrain within a height bound by fitting a plane per node, blending neighbor planes at the bisector and stepping between sloped planes. Exact planar rules remain the default. On stock `mp_atp` it reaches 20 to 27 of 40 deathmatch starts, depending on body width and step limits. The unit and packer fixtures failed before implementation. Eleven targeted tests passed in Debug, Release and ASan/UBSan on macOS, along with W1 staging and the runbook example. Controller parity remains open. [Generator](../../src/utils/ArenaNavPack/WalkGridGenerator.cpp), [tests](../../src/test/multiplayer/portable/ArenaWalkGridGeneratorTests.cpp), [runbook](multiplayer-checkpoints/w0.md#generate-seeded-walk-nodes-from-cform).
- **Portable directed steps implemented / Windows pending.** `--steps` sets independent step-up and step-down heights for adjoining flat treads. The generator requires an unbroken support seam across all three travel rails and checks the full lower-tread vertical sweep plus the upper-height horizontal sweep. It retains a clear same-plane link first, then selects the smallest clear step and leaves equally close targets unresolved. The fixtures cover stair chains, one-way native export, hidden and mid-sweep obstructions, forbidden volumes and gaps. The unit and packer fixtures failed before implementation. Eleven targeted tests passed in Debug, Release and ASan/UBSan on macOS, along with W1 staging and the runbook example. [Step runbook](multiplayer-checkpoints/w0.md#generate-and-audit-directed-steps).
- **Portable flat-ramp joins implemented / Windows pending.** The generator connects adjacent standing nodes across a continuous seam between a flat floor and a ramp, including footprints that span the seam at a node center. It checks all travel rails for joined support and clips the standing sweep and forbidden volumes to the two floor planes. Clear same-plane continuations take precedence. One seam per move is supported. Gaps and raised ramp lips remain outside this slice. The unit and packer fixtures failed before implementation. Eleven targeted tests passed in Debug, Release and ASan/UBSan on macOS, along with W1 staging and the runbook example. [Ramp runbook](multiplayer-checkpoints/w0.md#generate-and-audit-flat-ramp-joins).
- **Portable ramp-to-ramp joins implemented / Windows pending.** The same rail and clipped sweep checks now connect two nonparallel ramps where their support meets continuously. Both ramps must meet the configured slope limit. A proven seam keeps one standing node at a shared center. The fixtures cover grade changes, crests, valleys, oblique seams, local headroom, unsupported rails, and parallel height offsets. The unit and packer fixtures failed before implementation. Eleven targeted tests passed in Debug, Release and ASan/UBSan on macOS, along with W1 staging and the runbook example. [Ramp-to-ramp runbook](multiplayer-checkpoints/w0.md#generate-and-audit-ramp-to-ramp-joins).
- **Portable walk-surface model implemented / Windows pending.** One model replaces the earlier planar, seam and tread rules. The generator walks the body's feet over the collision surface along its center line and both sides. The feet step onto the highest face within the step limits that is below the head. The body must have room above the ground it walks on and over every change in feet height. The model handles sills, lips between ramps, steep risers, stairs with several risers per cell, and continuous terrain without roughness. A crouching body can pass under a walkway that a standing body steps onto. The new sill, flight and riser fixtures failed before implementation. Fixtures that encoded the old planar and tread rules now expect steps and terrain to connect. On Windows, the 96 portable tests and the W1 packer fixture passed in RelWithDebInfo. On stock `mp_atp` with a height tolerance of 1.0, the generator reaches 26 to 29 of 40 deathmatch starts, depending on body width and step limits. The unreached starts are on boxes, on raised floors without walkable access, or have no standable layer within the tolerance. [Generator](../../src/utils/ArenaNavPack/WalkGridGenerator.cpp), [surface](../../src/utils/ArenaNavPack/WalkSurface.cpp), [tests](../../src/test/multiplayer/portable/ArenaWalkGridGeneratorTests.cpp), [runbook](multiplayer-checkpoints/w0.md#generate-seeded-walk-nodes-from-cform).
- **Portable crouch routes implemented / Windows pending.** Opt-in `--crouch` adds a nested body profile, per-stance swept node and link checks, and stance changes at nodes cleared for both poses. The version 2 node recipe preserves separate directed links and crouch-only nodes. Standalone native writing rejects stance recipes because native `level.ai` has no stance field. The fixtures cover low and narrow passages, mixed routes, differing layer destinations, steps, ramp joins, and deterministic output. Unit and packer fixtures failed before implementation. Eleven targeted tests and the W1 packer fixture passed in Debug, Release and ASan/UBSan on macOS. The runbook example also passed. Stance-aware runtime loading and controller parity remain open. [Crouch runbook](multiplayer-checkpoints/w0.md#generate-crouch-only-routes).
- **Crouch route packaging implemented / Windows pending.** W1 staging consumes v2 recipes and writes a standing-only native `level.ai` with `level.navstance` keyed by final native node IDs. The v3 manifest binds both files and retains authored ladders with standing-capable endpoints. The validator and W1 fixtures failed before implementation. Eleven targeted tests and the W1 packer fixture passed in Debug, Release and ASan/UBSan on macOS. The staging runbook example verified both asset digests. [Staging runbook](multiplayer-checkpoints/w0.md#stage-a-crouch-route-package).
- **v3 loading and stance-aware planning implemented / Windows pending.** The dedicated loader binds the effective stance attachment alongside native standing adjacency. The bounded planner tracks node and pose, emits stationary crouch and stand actions, and preserves directed walking and ladder steps. The new fixtures failed before implementation. Eleven targeted tests and the W1 packer fixture passed in Debug, Release and ASan/UBSan on macOS. The W0 evidence checks also passed. [Routing runbook](multiplayer-checkpoints/w0.md#validate-v3-loading-and-stance-route-planning).
- **Fixed-step NPC stance physics implemented / Windows pending.** `TryChangeNPCStance` probes the proposed native geometry at the current feet position and commits only after a clear result at a completed simulation step. It preserves feet position and velocity and limits each body to one probe per step. The new fixtures failed before implementation. Seven targeted tests passed in Debug, Release and ASan/UBSan on macOS, and a detached ODE primitive smoke check passed. [Physics API](../../src/xrPhysics/PHCharacter.h).
- **Stalker stance dimensions bound to the bake / Windows pending.** Generated stance recipes carry both clearance envelopes in their version 3 header. Staging preserves them in the version 2 stance attachment and hashes the result. The planner checks the effective configured boxes and live NPC shape against these bounds. Profile-less packages and crouch mismatches retain standing routing under their standing admission rules. The unit and W1 fixtures failed before implementation. Eleven targeted tests and the W1 fixture passed in Debug, Release and ASan/UBSan on macOS. The runbook example verified both packaged envelopes and the file hashes. [Profile runbook](multiplayer-checkpoints/w0.md#generate-crouch-only-routes).
- **Stalker stance transitions wired / Windows pending.** The motor stops at the transition node, waits for a fresh grounded and settled sample, and uses the bound dimensions for the fixed-step resize. Confirmed changes update locomotion and rebuild from the live shape. Blocked changes preserve the current stance and temporarily exclude that action. The movement and navigation package fixtures failed before implementation. Twelve targeted tests and the W1 packer fixture passed in Debug, Release and ASan/UBSan on macOS. [Windows validation](multiplayer-checkpoints/w0.md#validate-v3-loading-and-stance-route-planning).
- **Confirmed stance replicated / Windows pending.** Dedicated stalkers publish confirmed standing and crouching in their spawn and periodic snapshots. Replicas apply stance at the corresponding sample tick and hold a matching leg idle until the normal leg track can take over. The portable fixtures cover legacy encoding, late join, out-of-order and missing updates, blocked stand, ladder precedence, and death cleanup. [Two-client stance validation](multiplayer-checkpoints/w0.md#validate-replicated-crouch-and-stand).
- [ ] **Complete when:** the selected route generates a reproducible native-grid candidate from verified geometry and its graph reachability agrees with the actual controller on the fixture set. Record any intentionally excluded components.

### MP-103 — Author and validate traversal and tactical annotations

- **Kind / runs / depends:** TDD; `P/W`; MP-100–102, MP-109.
- **Red:** a jump/drop/ladder/door link is rejected when endpoints, direction, ability, landing clearance or map identity are invalid. A disconnected platform remains unreachable without a valid explicit link. Cover/avoid/arena annotations cannot refer to deleted nodes or regions outside the allowed bounds.
- **Green / seam:** versioned traversal authoring schema source schema and typed link/area validation. Keep walking adjacency separate from action links; validate selected actions through the actual NPC movement/physics path. Reuse existing scene annotations through an importer only where their semantics match.
- **Portable validation slice implemented / Windows pending.** `ArenaNavPack --check-annotations` validates the versioned authoring file against the selected map/version, `stalker-v1`, and the compiled grid's GUID and SHA-256. It checks bounds, directional ladder endpoints, finite costs, unique records, and cover/avoid/arena anchors. A ladder needs a unique active spawn and supported, clear landings at the exact authored nodes. Unsupported jump, drop and door links fail explicitly. The validator and CLI fixtures went RED before implementation over `0aa9283b1`. Targeted Debug, Release, ASan/UBSan, and packer staging checks passed on macOS. The audit is read-only. MP-104 tracks annotation remapping. Runtime attachment and controller acceptance remain open. [Validator](../../src/utils/ArenaNavPack/Annotations.cpp), [fixtures](../../src/test/multiplayer/portable/ArenaAnnotationTests.cpp), [runbook](multiplayer-checkpoints/w0.md#mp-103-traversal-and-tactical-annotation-validation).
- [ ] **Complete when:** authored links and areas survive generation/remapping and every included traversal action has a reproducible controller test; no link teleports the bot or invents a route through a wall.

### MP-104 — Bake cover and serialize a valid native level.ai

- **Kind / runs / depends:** TDD; `P/W`; MP-100–103.
- **Red:** a known wall/open field produces the intended low/high directional cover differences; final node sorting remaps all walk/traversal references. Test native version/link limits, GUID change, quantized bounds/heights/planes and corrupt output. Loading the result with the actual engine loader must preserve geometry/reachability/cover within declared tolerance.
- **Green / seam:** Route A uses non-draft `xrLevelBuilder` AI compilation with preserved `build.prj`/`build.aimap`; Route B supplies a tested collision-based cover adapter and native writer, reusing [compiler_save.cpp](../../src/utils/xrLevelBuilder/xrAI/Compiler/compiler_save.cpp) concepts. Preserve source-to-output remapping for dependent artifacts.
- **Portable serialization and remapping implemented / Windows pending.** `ArenaNavPack --write-walk-grid` emits native versions 10, 11 and 13 from baked nodes and a new GUID. It keeps both packed cover bands and the plane, quantizes positions, and stably sorts XZ while rewriting each walk slot. The command reports the exact output identity and source-to-output node IDs. The typed annotation remapper verifies the source GUID and SHA-256, maps traversal endpoints and tactical anchors, and binds the result to the candidate. The native-byte, remapping and packer fixtures failed before implementation. Seven targeted tests passed on macOS in Debug, Release and ASan/UBSan, along with the W1 fixture and the runbook example. Route selection and the Windows engine round trip remain open. [Writer](../../src/utils/ArenaNavPack/NativeGridWriter.cpp), [tests](../../src/test/multiplayer/portable/ArenaNativeGridWriterTests.cpp), [runbook](multiplayer-checkpoints/w0.md#mp-104-native-walk-grid-candidate).
- **Portable collision cover implemented / Windows pending.** `--write-walk-grid --bake-cover` samples both native cover bands from quantized centers. It reads regular or split CForm and uses the named material library's visual transparency by persisted ID. Fixed horizontal probes write native directional exposure. The fixtures cover open ground, low and tall walls, translucency, stacked floors and a node that snaps across a wall. The unit and packer fixtures failed before implementation. Eight targeted tests passed in Debug, Release and ASan/UBSan on macOS, along with W1 staging and a runbook smoke test using the checked-in material library. Real-map tactical parity and dynamic visibility remain Windows work. [Baker](../../src/utils/ArenaNavPack/CoverBake.cpp), [tests](../../src/test/multiplayer/portable/ArenaCoverBakeTests.cpp), [runbook](multiplayer-checkpoints/w0.md#bake-static-cover-from-collision).
- **Portable staging and packaging implemented / Windows pending.** W1 bakes cover and the native grid inside the staging directory. The packer matches the baked source to the original native GUID, SHA-256 and node count, remaps authored endpoints and anchors, and checks them against the final native positions and collision. The unchanged v2 package carries only the validated ladder directions and binds the exact asset snapshot. W1 retains the remapped authoring file and publishes the pair only after validation. The synthetic fixture exercises regular and split CForm, one-way and two-way traversal, stale sources, invalid final references, walk-only baking and staging cleanup. The staging and annotation export fixtures failed before implementation. Ten targeted tests passed on macOS in Debug, Release and ASan/UBSan, along with the W1 fixture and the runbook example. [W1 fixture](../../src/test/multiplayer/checkpoints/TestW1Fixture.ps1), [runbook](multiplayer-checkpoints/w0.md#stage-a-baked-grid-and-authored-traversal).
- [ ] **Complete when:** a Windows-loaded `level.ai` matches the baked fixture and no stale node/GUID reference survives compilation. Draft/no-cover output is explicitly development-only for tactical bot acceptance.

### MP-105 — Route and climb directed ladder links on the arena walk graph

- **Kind / runs / depends:** TDD; `P/W`. Uses the MP-005d native grid loader. Windows acceptance needs a two-floor arena and an authoritative stalker from MP-005. MP-106 owns full package freshness and MP-109 owns semantic extraction.
- **Red:** require mixed and chained routes across separate floors, independent up/down links, and rerouting around an occupied ladder. Reject duplicate directions, invalid node IDs, stale grid GUIDs, and malformed costs. Exercise the motor against a blocked exit, loss of the live ladder, and grounded arrival on the wrong floor. The reviewed portable suite reproduced missing routing and traversal first. A follow-up case reproduced a blocked exit waiting for the full climb deadline.
- **Implemented:** the server binds authored `level.navlinks` records to the native grid and live climbable instances. Bounded routing keeps walk nodes and ladder actions in the same result. The native detail builder receives the walking segment. The NPC physics body mounts, climbs, and dismounts under a reservation shared by both directions. Walking resumes after normal gravity and ground contact return at the selected exit. Failures release the reservation, temporarily exclude that ladder, and replan from the bot's actual position. [Portable tests](../../src/test/multiplayer/portable/ArenaLadderTests.cpp)
- [ ] **Complete when:** the [Windows ladder check](multiplayer-checkpoints/w0.md#mp-105-ladder-routing-and-traversal) builds and records real climbs and recovery on the authoritative dedicated server using the native grid and its ladder links. Portable routing and simulated physics transitions passed locally. Windows engine and gameplay acceptance are pending.

### MP-106 — Package nav beside the exact matching map and reject stale data

- **Kind / runs / depends:** TDD; `P/W`. The packer consumes the cooked grid and optional MP-105 link source. MP-101 measures the agent capabilities and MP-109 validates live ladder geometry.
- **Red:** verify missing and corrupt packages, wrong map/version/profile, stale grid GUID, changed effective collision descriptor or part, changed materials/spawn/respawns, invalid part counts, truncated payloads, and invalid node references. The validator and staging checks failed before implementation. The staging review also exercised cleanup on failure and preserving an existing package.
- **Implemented:** the v2 package ties each input and the traversal payload to SHA-256. The dedicated loader resolves asset bytes through the map and material VFS aliases before publishing navigation. `ArenaNavPack` shares the runtime validator, and W1 stages the package and hash manifest in a temporary sibling directory before installing the map. The split collision cache now changes when a consumed part changes. The agent field identifies the current `stalker-v1` capability profile. [Portable tests](../../src/test/multiplayer/portable/ArenaNavigationPackageTests.cpp), [staging tests](../../src/test/multiplayer/checkpoints/TestW1Fixture.ps1)
- [ ] **Complete when:** the [Windows package check](multiplayer-checkpoints/w0.md#mp-106-package-validation) records a matching pair loading under the selected map's effective VFS and a corrupt or stale fixture failing with the map, file, and reason in the dedicated log. Portable and synthetic staging checks passed locally. The Windows engine run is pending.

### MP-107 — Bootstrap nav on the authoritative dedicated server

- **Kind / runs / depends:** TDD; `P/W`. Uses MP-005d and MP-106. A live pending-path check needs an authoritative stalker from MP-005.
- **Red:** validate bot options and order navigation before listener startup. Fail missing and corrupt input before any bind or internal connection attempt. Hold a queued request through teardown and reject it both between maps and after the next generation is ready. The portable startup and lifetime suite went RED before implementation. The Windows evidence tests also went RED before fault injection and rejection checks were wired.
- **Implemented:** dedicated DM accepts `bots=1` and the W1 alias. It prepares collision and validates the MP-106 package before creating match entities or opening the listener. The normal level load reuses prepared collision. Omission or `bots=0` preserves the legacy human-only startup. During teardown, the arena closes to new path work until consumers release their reservations and queued builders. Deferred callbacks check their generation before touching path data. The next arena gets a new generation even when the same map reloads. [Startup tests](../../src/test/multiplayer/portable/DedicatedArenaNavigationTests.cpp), [Windows evidence tests](../../src/test/multiplayer/checkpoints/TestW0Evidence.ps1)
- [ ] **Complete when:** the [Windows bootstrap check](multiplayer-checkpoints/w0.md#mp-107-dedicated-bootstrap-and-map-reload) records valid startup, pre-listener rejection, an assertions-disabled rejection, and repeated map load and teardown with a live stalker. The portable and synthetic runner checks passed locally. Windows engine acceptance is pending.

### MP-108 — Prove generated paths work through native stalker movement

- **Kind / runs / depends:** TDD + visual integration GATE; `P/W`; MP-005, MP-070, MP-100–107, MP-109.
- **Red:** exercise stale physics samples, unsupported feet, wrong-floor and off-axis arrival, partial motion against a blocker, and eventual recovery. Assert that a closed or flickering door cannot stall indefinitely. Exercise alternate typed routes, simultaneous exclusions, cooldown expiry, goal changes, and map reload. The reviewed portable suite initially failed on grounded arrival and shared recovery. A follow-up test reproduced an unbounded wait when a door repeatedly changed state.
- **Implemented:** authoritative dedicated stalkers follow the native walk edges in the typed route. The fixed physics step moves the native character through static and dynamic collision. The cursor advances after a fresh sample places grounded feet within the waypoint's horizontal and vertical tolerances. Ladder mount waits for this confirmation at the entry. Walk stalls and door waits exclude the directed walk edge, while a failed ladder temporarily excludes both directions of that ladder. The same planner replans from the body's grounded position and preserves the retry interval when no bypass exists. Script goals use the arena's height-aware projection. [Portable tests](../../src/test/multiplayer/portable/ArenaMovementTests.cpp)
- **Windows checkpoint:** the [route check](multiplayer-checkpoints/mp-108.md) exercises stairs, doors, crowds, ladders, unreachable goals, and map reload against the complete world physics and a replicated native stalker. The test-only revision is `67ad822a8`. Opt-in walking traces report observed body movement, ladder logs carry the generation, and the collector records the revision and staged map hashes.
- [ ] **Complete when:** the required-route suite passes on a dedicated Windows server after a fresh bake and after reload, with a proven authoritative stalker fixture. Preserve the capture, native/package hashes, GUID, and fixture/controller settings. Portable controller and evidence checks passed. Windows build and gameplay evidence are pending.

### MP-109 — Extract semantic ladders, validate links, and replicate stalker climbs

- **Kind / runs / depends:** TDD; `P/W`; MP-100–102 for offline extraction. Windows execution also depends on MP-023, MP-031, and MP-070.
- **Red:** exercise stock CoP and current editor packets, rotated and reversed boxes, a climbable slant, an out-of-profile slant, disabled or duplicate names, and malformed state. Check native stacked nodes, missing support, wall obstruction, and an underside triangle. The initial bake tests and automatic staging failed before implementation. A follow-up test caught the underside being accepted as floor support.
- **Implemented:** `ArenaNavPack --extract-ladders` reads the exported `climable_object` records, reconstructs the same oriented volumes and endpoints as the live object, and ranks nearby native nodes on each landing layer. It checks walk connectivity, standing clearance along the approach, and upward-facing support from the matching CForm. It packages both directions of each supported pair and reports rejected candidates. Spawn, grid, collision, and material hashes use the existing package manifest. [Portable bake tests](../../src/test/multiplayer/portable/ArenaLadderBakeTests.cpp), [staging tests](../../src/test/multiplayer/checkpoints/TestW1Fixture.ps1)
- **Climb pose tests:** the test-first run failed on phase sampling, stock animation selection, and replica state. The reviewed cases cover both directions, zero-length transitions, blocked motion, a missing clip, wire validation, late join, late or reordered updates, and cleanup. A follow-up test caught an exit frame wrapping to the first frame.
- **Climb pose implementation:** the ladder motor reports phase and travel from the physics body. The native stalker samples its full-body ladder clips from that travel, and a stalled body holds its frame. The server captures the state before the network thread exports it. Bot-enabled dedicated DM sends a versioned position, facing, and climb pose in the stalker's spawn and periodic object updates. Replicas interpolate within each phase, bind updates to the current spawn, and clear the climb track on grounded exit, cancellation, death, or teardown. Use the same engine revision on the server and clients. [Portable pose tests](../../src/test/multiplayer/portable/ArenaStalkerPoseTests.cpp)
- [ ] **Complete when:** the [Windows ladder extraction check](multiplayer-checkpoints/w0.md#mp-109-semantic-ladder-extraction) records candidates on a real stock or SDK arena, and the [MP-109 Windows runbook](multiplayer-checkpoints/mp-109.md) verifies native mount, ascent, descent, dismount, blocked recovery, late join and reload with the cooked assets. Portable extraction, landing validation, pose and synthetic staging passed locally. Windows engine and visual acceptance are pending.

## Requirement-to-test map

| Requirement or major risk | Primary work items |
| --- | --- |
| macOS editing/tests, Windows engine validation | MP-001–004, MP-010–013, MP-086–087 |
| Early one-stalker/two-client feasibility before larger rewrites | MP-005, then production hardening MP-070 |
| Real GameNetworkingSockets direct IP | MP-012, MP-020–029, MP-082 |
| 32 total humans/bots, separate connection load | MP-023, MP-033, MP-070, MP-078–079, MP-082–085 |
| Simple DM rules, loadout, respawn, score and spectator | MP-004, MP-033–038, MP-057, MP-062, MP-079 |
| Config/console operation, coherent active-match joining and repeated-arena rounds | MP-022–023, MP-035, MP-037–039, MP-087 |
| Authoritative commands/state and bounded timing | MP-030–036, MP-040–041, MP-046, MP-050, MP-084 |
| Client prediction, reconciliation and remote interpolation | MP-040–047, MP-060, MP-081 |
| Historical hit validation and projectile compensation | MP-050–058, MP-061–062, MP-081 |
| Weapon-based and presentation hybrids | MP-059–062, MP-077, MP-081 |
| Optional distance-based hybrid | MP-066–067; selected explicitly at MP-061 |
| Preferred native-stalker DM integration, knowledge, tactics, traversal and skill | MP-070–079, MP-088 |
| Generate nav from SDK sources or compiled MP collision, attach and load it on the server | MP-071, MP-100–109 |
| Recognize stock-map ladders, build valid links and execute NPC climb actions | MP-103, MP-106, MP-108–109; human climb prediction separately in MP-041/047 |
| Robust receive/lifetime behavior in Shipping | MP-020–029, MP-034, MP-050, MP-084–086 |
| Later Steam identity/invites/relay | MP-090–094 |

## Start here and record progress

The first useful delivery is MP-001 plus MP-010, followed by MP-002/003/004 and MP-011/012/013 as prerequisites become available. Restore the two-client Windows baseline and complete MP-005 before larger engine networking/controller/prediction rewrites. Portable MP-020 schema/codec tests can proceed independently: start with one hand-authored legal packet and one truncated-packet failure, implementing one checked field at a time. Then follow the production dependencies, including MP-039 for the confirmed console/configuration workflow.

Use this completion note in the change description or append a compact entry under its item:

```text
Item: MP-...
State: open | in progress | implemented / unverified | implemented / Windows pending | Windows build passed / runtime pending | done | deferred
Validation batch / Windows checkpoint:
Provisional dependencies and platform evidence still required:
Behavior selected for this cycle:
Red: command, observed failure, fixture/seed
Green: command, result, commit/configuration
Deferred Windows comparison SHAs and actual execution order, if applicable:
Refactor: change and rerun result
Windows/real-peer/human evidence as required:
Artifacts/content/hardware revision:
Remaining cases, limits or decision dependencies:
```

Do not check an implementation item complete solely because this document exists or a proposed test name has been added. The intended output of each item is tested production behavior plus reproducible evidence.
