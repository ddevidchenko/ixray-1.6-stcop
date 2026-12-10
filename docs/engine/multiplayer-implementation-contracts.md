# Multiplayer implementation contracts

Status: proposed implementation contract, 19 November 2026, source baseline `2cd274927`. No protocol, test target or engine behavior below is implemented by this document. User decisions are separated from engineering defaults that can be revised with test/profiling evidence.

Parent: [modern multiplayer plan](multiplayer-modernization-plan.md). Behavior: [bot design](multiplayer-bot-ai-design.md). Implementation: [TDD work items](multiplayer-tdd-work-items.md).

Development/validation cadence: [Mac work and Windows milestones](multiplayer-development-workflow.md). Portable checks run during local development; Windows integration evidence is collected for coherent exact-revision checkpoint candidates, with pending platform status retained honestly.

Every Windows check ships with its scripts, checkpoint configuration, short instructions, expected results/manual observations and automatic diagnostic collection as part of the implementation. This is required from MP-001/002 onward, before requesting the user's execution; only remote triggering is optional. See the [test-kit delivery contract](multiplayer-development-workflow.md#required-deliverables-for-every-checkpoint).

## Confirmed first playable scope

- Existing stalker NPC brain and body, proved early with two clients before larger networking/prediction changes: MP-005. Continue on that route when it passes; production hardening remains MP-070.
- Join an active match through loading/synchronization and a brief spectator stage. Repeat one arena automatically; changing maps restarts the server.
- Server configuration/local console and client console controls. Existing gameplay HUD, scoreboard and results remain necessary.
- Humans and bots share health, armor, damage and weapon rules; NPC movement is retained and tuned.
- Spawn with basic equipment; collect weapons and ammunition on the map. Exact equipment, item locations and pickup timers belong to the selected arena/rules profile.
- Configurable defaults: automatic respawn after five seconds, two seconds of protection ending on firing, and rounds ending after twenty minutes or fifty frags, whichever is first.
- Select the arena after inspecting compiled maps/navigation inputs. Reference PC: AMD Ryzen 7 5700, 32 GB RAM, RTX 3080. Client/server cohosting is not specified; report isolated and combined workloads separately.

Hitscan, retained ballistics and hybrids remain subject to MP-061's comparison. These contracts support all three without treating them as equivalent collision or compensation implementations.

## 1. Early proof and production integration are different gates

MP-005 uses the existing two-client Windows baseline and a valid minimal navigation fixture. It demonstrates actual NPC movement, weapon use, damage, scoring, death and respawn. Temporary integration is allowed only in an explicit development/prototype mode, with a list of adapters to remove or harden. Do not weaken normal peer admission or grant ordinary network clients a trusted damage/spawn path to make the demo pass.

Do not wait for complete prediction, historical collision or production navigation tools before attempting this proof. A missing fixture requires preparing one; it does not demonstrate that the NPC planner is unsuitable. A failed proof remains an open gate with specific evidence. Record the unmet requirement and attempted adaptation before considering a retained controller/brain fallback.

MP-070 later verifies the same route with the production protocol, roster/life identities, admitted weapon actions, snapshots, dedicated poses and hit history. Passing MP-005 does not check off MP-070 or establish thirty-two-bot capacity.

## 2. Identity and lifetime

The following are application identities. They do not authenticate a peer and do not replace binding a received request to its admitted transport connection.

| Identity | Proposed wire representation | Lifetime / rule |
| --- | --- | --- |
| `ServerSessionId` | Nonzero `u64` | Fresh on each server process/session startup; generated through a platform randomness seam |
| `WorldEpoch` | `u32` | Advance at every authoritative round/world reset, including the same map. Restart before reuse on wrap; do not accept a previous epoch |
| `ConnectionEpoch` | `u32` | Server-assigned admission generation within the session; a reconnect does not inherit its predecessor's identity |
| `ParticipantId` | `u32` | Human or bot roster identity; stable across its respawns. A replacing human gets a new identity |
| `EntityRef` | `u16 ObjectId`, `u32 Generation`, `u32 LifeId` | Explicit mapping to the engine's object slot, its reuse generation and the combatant life; checked before lookup/use |
| `SnapshotId`, `CommandSequence`, `ActionId`, `StateEventSequence` | Separate `u32` counters | Different namespaces; bounded serial-number comparisons/windows and wrap tests, not plain unbounded integer ordering |
| `MapGeneration`, `NavRequestId` | Internal runtime IDs | Navigation/job lifetime; changing round invalidates bot work even when static graph data remains loaded |

Every gameplay message is bound to session, world epoch and connection admission. Global public event IDs may be reused across recipients; ordering/watermarks are for each recipient's filtered state-event stream. A socket handle is not a participant, and an entity/life ID is not a round ID.

Initial handshake messages have an explicit unbound state. They may establish identity/content/admission only; zero or peer-chosen IDs cannot authorize gameplay. Invalid future epochs do not advance local state: only an accepted server transition can do that.

### Combatant identity registry

The match owner serializes a fixed registry of 32 combatants. Adding a combatant assigns a nonzero participant ID for the server session. The registry serves humans and bots. Bots acquire a participant ID without a connection. Connection admission, combatant eligibility, and spectator capacity are managed by their respective owners.

The owner binds a free engine slot to a combatant after creating its body. Each successful bind starts that participant's next life in the current round and takes the next generation from a counter shared by all slots in that round. This keeps reuse safe without retaining old slot entries. A combatant can have at most one active body. Lookup and retirement require the exact session, world epoch, slot, generation, and life. A rejected operation leaves the registry intact.

Retiring a body leaves the participant available for respawn. Removing a participant checks its session and releases both the body mapping and its capacity place. Removing a participant remains valid across rounds in the same session. A round advance retires all body mappings and resets generation and life counters while preserving the registered participants. Participant, generation, and life counters issue nonzero values and stop at exhaustion. A newer round supplies fresh body counters and a fresh server session supplies a fresh participant counter. The world epoch never wraps within a session. [Identity types](../../src/xrNetServer/Multiplayer/CombatantIdentity.h), [registry](../../src/xrGame/Multiplayer/CombatantRegistry.h).

### Admitted connection binding

The match owner records an accepted human admission in the combatant registry on its serialized turn. The operation creates a fresh participant and stores the transport handle, server session, and admission epoch on the same entry. The admission owner supplies its assigned epochs in commit order. Duplicate live handles, zero handles, stale or unassigned epochs, foreign sessions, and full capacity leave the registry intact. Connection epochs remain distinct across rounds and stop at exhaustion.

The transport owner captures the local admission identity from the receiving connection before queuing data or a disconnect. At application time, the exact local identity must still match the registry. The packet must also claim the current session, current world epoch, and the same connection epoch. After lookup, the command handler checks readiness and the active body.

Disconnect checks the local identity and releases that participant and any active body mapping together. It can arrive across a round change in the same session. Round advance preserves connection bindings and invalidates old-world packets. A new admission may reuse a freed handle with a newer connection epoch and its own participant ID. [Local connection identity](../../src/xrNetServer/Multiplayer/JoinTypes.h), [registry](../../src/xrGame/Multiplayer/CombatantRegistry.h).

### Legacy loading and admission during endpoint migration

The game owner advances the legacy connection in loading turns. A remote client waits up to 60 monotonic seconds for the game description, then receives a fresh 60-second authentication window. Direct single-player waits for the local registration result. A result processed on the deadline takes precedence over timer expiry. Transport loss takes precedence over either result. Authentication completes only after the legacy configuration gate and starts clock synchronization. Deadline handling uses the loading state directly.

The SteamNet client and server lease one process runtime. The first live lease fixes the process identity and the final release shuts down GNS. Owner-polled endpoints keep the legacy receive paths. The server owns its listener and receive group. The client owns its outbound connection and polls it directly. Normal server disconnect closes accepted peers before releasing the listener and lease. The endpoint destructor releases any remaining native handles without calling into the game.

During loading and play, the owner pumps at most 64 native datagrams per endpoint before dispatching the shared GNS status queue. The callback records up to 64 distinct incoming requests. If that batch fills, GNS rejects additional arrivals as session full. After the callback returns, the owner retires closed connections, revalidates pending handles against the live listener, and then applies the legacy policy in order. Duplicate and capacity checks precede the ban list, address filter, and password. The hosted candidate remains subject to capacity and bans. The existing IP and password exceptions stay in the legacy policy. [Loading driver](../../src/xrGame/Level_network.cpp), [transport poll](../../src/xrNetServer/LegacyGnsTransport.cpp), [portable tests](../../src/test/multiplayer/portable/LegacyStartupTests.cpp).

### Legacy multipacket receive framing

A legacy datagram fits in 32 KiB and begins with the one-byte single or merged tag followed by the little-endian 16-bit decoded byte count. The active format carries an encoding marker. Raw bodies must have exactly the declared length. A packed body carries a four-byte little-endian CRC-32/ISO-HDLC checksum immediately before the LZO block. Validate the checksum over exactly the transmitted block bytes before decoding. LZO uses the declared decoded size as its output capacity, rejects invalid or unconsumed input, and must produce exactly the declared length before the record pass. Both peers need this checksum rule and the same optional dictionary for packed traffic.

Each legacy game record contains at least a 16-bit message type and occupies fewer than 16 KiB. Merged bodies prefix each record with a little-endian 16-bit length. Validate the entire decoded body before handing any record to the receiver or writing the receive trace. The validated cursor borrows the bytes until dispatch completes. [Legacy framing](../../src/xrNetServer/Multiplayer/LegacyMultipacket.h), [live receiver](../../src/xrNetServer/NET_Common.cpp).

### Legacy clock synchronization during endpoint migration

The loading owner polls synchronization once per loading turn after a remote connection is accepted. During play the frame owner polls the same attempt for console resync. The owner cancels before releasing the client connection. Direct single-player completes without sending a probe.

For a remote connection, send one legacy ping when the transport accepts it. If the endpoint is busy, the owner has five monotonic seconds to send. A rejected send or a send deadline fails the attempt. An accepted send opens a separate five-second reply window. The receive path records the first matching echoed timestamp. The owner applies the signed offset using half the round trip and the existing 32-bit wire clock. If the reply window expires, the owner completes with its prior offset. The clock state belongs to the loading or frame owner. The receive worker only records the matching sample. [Clock state](../../src/xrNetServer/Multiplayer/LegacyClockSync.h), [portable tests](../../src/test/multiplayer/portable/LegacyClockSyncTests.cpp).

### GNS callback ownership

The transport process owner opens, polls, and closes the endpoints. One callback pump calls GNS for the shared interface and routes notifications to the live listener or outbound connection. Outbound setup installs the pump callback and a fresh local generation at native connection creation. The listener allocates an inbound generation after checking the current native connection. A queued terminal callback must still identify that connection and generation. A native inbound connection that closes before acceptance is released without publishing a game event.

Each endpoint has its own receive group and inbox. The pump enqueues the connect before assigning the native peer to that receive group. The receive worker can then enqueue packets for that generation. Apply the pump result before draining either inbox. An overflow or receive-group failure requires closing and cleaning up the affected endpoint. The other endpoint can keep polling and draining its own events. Explicit connection close can deliver a reason to the peer. Destroying a listener releases accepted handles and can leave peer-side closure to the native timeout. [Callback pump](../../src/xrNetServer/Multiplayer/GnsCallbackPump.h), [deterministic routing fixtures](../../src/test/multiplayer/gns/GnsCallbackPumpTests.cpp).

### Transport event inbox

The endpoint assigns each connection a positive local transport generation that fits GNS's signed 64-bit connection user data. Keep that generation fixed for the life of the native connection. Record it before publishing any event for that connection. Publish connect before enabling packet receipt on the endpoint's poll group. The receive worker takes the generation from the returned GNS message, copies the bytes, and releases the native buffer. Connect and disconnect producers use the generation of the connection that caused the event. The transport generation identifies the native connection before admission and is independent of the admission epoch carried on the wire.

The endpoint inbox uses a fixed number of caller-owned slots. Each slot holds one event and up to the wire datagram limit of packet data. A single owner drains in enqueue order under an event budget, with application outside the queue lock. The owner registers the generation on connect and matches the handle and generation for packets and disconnects. A retired connection's packet may reach the queue after its disconnect and is rejected by that check.

When enqueueing would exceed capacity, the inbox discards its backlog and reports overflow on subsequent reads and writes. The game owner closes the affected endpoint, retires all its peers, and then resets the inbox. This recovery also applies if an overflowing event is a disconnect. [Bounded inbox](../../src/xrNetServer/Multiplayer/TransportInbox.h), [GNS receive bridge](../../src/xrNetServer/Multiplayer/GnsReceive.h).

### Owner-side transport event routing

The game owner binds each version-one endpoint inbox to a fixed table of local transport peers. The loading owner registers the outbound handle and generation before callback pumping. A matching disconnect completes that attempt even if native connect never arrived. Packets require a confirmed connection. Existing pending attempts may confirm in native order. Unsolicited connect events for a listener are published in generation assignment order.

The owner consumes stale and duplicate events within the same budget as delivered events. A full peer table asks the owner to close the newcomer without admitting it. Keep the highest observed generation across a rejected connect, retirement, and endpoint reopen. A newer generation competing with a live handle is an endpoint fault. Inbox overflow and handle conflict stop the drain. After closing the endpoint and stopping its producers, retire each remaining active or pending peer once and reset the inbox. An event already popped can finish before the owner sees a later producer overflow. [Owner router](../../src/xrNetServer/Multiplayer/TransportEventRouter.h), [routing checks](../../src/test/multiplayer/portable/TransportInboxTests.cpp).

## 3. Version-one wire contract

Use explicit little-endian primitives, UTF-8 length-prefixed strings and checked reads/writes. A wire table is not a packed C++ structure. Freeze numeric message tags, field order and independent golden byte vectors in MP-020 before implementing each message family; update this contract alongside those vectors.

Version-one common envelope in byte order.

| Field | Encoding |
| --- | --- |
| Magic | Four fixed bytes `IXMP` |
| Protocol version | `u16` equal to `1` |
| Message type | `u8` |
| Flags | `u8` equal to `0`. All bits are reserved for this slice. |
| Payload byte length | `u16`, must match the actual complete message |
| Server session | `u64` |
| World epoch | `u32` |
| Connection epoch | `u32` |
| Message sequence | `u32`, scoped to direction/message stream; not a substitute for command/action/state-event IDs |

The following tags are assigned for version one. Additional tags become valid as their message families are specified. The receiver rejects every other tag.

| Message type | Tag |
| --- | --- |
| `ClientHello` | `0x01` |
| `ServerWelcome` | `0x02` |
| `AdmissionReject` | `0x03` |
| `ClientMapLoaded` | `0x04` |
| `ReadyAcknowledgement` | `0x05` |
| `BaselineBegin` | `0x06` |
| `BaselineChunk` | `0x07` |
| `BaselineEnd` | `0x08` |
| `ServerJoinBarrier` | `0x09` |
| `CatchUpStateEvent` | `0x0a` |
| `SnapshotBatch` | `0x0b` |
| `CombatantBarrierChunk` | `0x0c` |
| `PlayerInput` | `0x0d` |

The envelope codec checks the complete message size and framing. Payload decoders and the admission state machine validate fields and identity before dispatch. The returned payload view borrows the receive buffer for the duration of decoding. [Codec](../../src/xrNetServer/Multiplayer/WireEnvelope.h), [independent golden frames](../../src/test/multiplayer/portable/WireEnvelopeTests.cpp).

This header is 30 bytes. Start with an application-message cap of 1,100 bytes including it, leaving 1,070 payload bytes. Measure actual UDP/GNS overhead against the parent's roughly 1,200-byte target; the allowance is not a transport guarantee. Large initial state uses bounded chunks. Do not enable compression in the new envelope until a measured need and decompression limits/tests exist; legacy envelopes retain their separately checked compatibility path.

Initial limits: participant names up to 32 UTF-8 bytes, logical map identifiers up to 64 bytes, bounded credentials up to 128 bytes, at most four recent commands and eight pending discrete action records per input message. Reject invalid UTF-8, unknown required tags/bits, bad lengths/counts, nonfinite/out-of-profile values and unsupported versions before state mutation. Never log credential payloads.

### Payload field encoding

| Field | Encoding |
| --- | --- |
| Integers | Fixed-width little-endian `u8`, `u16`, `u32`, or `u64`. Signed `s8` and `s16` use two's complement. |
| Finite scalar | Little-endian IEEE 754 binary32. Signed zeros and subnormals retain their bits. Encodings with an all-ones exponent are rejected. |
| Text | A little-endian `u16` byte count followed by that many UTF-8 bytes. The caller supplies the field's byte limit. The primitive accepts empty text and U+0000 as Unicode scalars. Field codecs enforce any additional text policy. |

Each operation checks its input before advancing the reader or writing output bytes. A decoded string borrows the payload buffer. Message codecs can read into a local cursor and publish decoded fields after checking the complete payload. [Payload codec](../../src/xrNetServer/Multiplayer/WirePayload.h), [UTF-8 syntax](https://www.rfc-editor.org/rfc/rfc3629.html#section-4).

Additional initial engineering defaults, configurable within validated limits and subject to fixtures/profiling:

| Limit | Starting value / handling |
| --- | --- |
| Admission / map-loading / synchronization deadlines | 10 / 120 / 30 monotonic-wall-clock seconds; report the failed stage separately |
| Initial-state staging | At most 4 MiB and 8,192 records per peer; at most 4,096 chunks, each carrying at most 1,024 baseline-data bytes |
| Catch-up state events | At most 4,096 queued relevant events per synchronizing peer, within the owner-provided byte capacity. Overflow triggers a newer baseline. |
| Snapshot waiting/unknown references | At most eight pending batches and 256 entity references per peer; keep latest useful state and request repair/rebase rather than growing indefinitely |
| Rebase attempts | Three accepted attempts per connection in a rolling 60-second window. The next valid attempt closes with a synchronization failure reason. |

Per-peer limits also require a server-wide allocation/work cap derived from the selected arena and maximum concurrent loading peers. These defaults bound an individual peer; they do not promise that multiplying every maximum by every connection is an acceptable memory/CPU load. MP-022/037 must record that aggregate cap before their stress gates pass.

### Message families and delivery

| Family | Required semantic fields | Delivery and ownership |
| --- | --- | --- |
| Client hello/admission, server welcome/reject | Build/protocol, content/rules identity, requested display name, bounded admission data; assigned session/connection, map, effective rates and rules | Reliable, bounded deadlines; transport/simulation admission state machine |
| Initial-state begin/chunk/end | Baseline ID, session/epoch, capture tick, event watermark, checked record/chunk counts and total byte count | Reliable, bounded staging; no gameplay side effects from partial state |
| Map loaded / join barrier / ready acknowledgement / activation | Bound map-loaded confirmation, baseline/barrier ID, accepted snapshot tick and state-event watermark | Reliable; only the server activates a participant |
| Player input | Command sequence/tick, move/look/held buttons, repeated unacknowledged discrete action records | Unreliable with bounded redundancy; simulation validates and retires each command/action once |
| Action result | Action ID, accepted/rejected/expired, execution tick, reason and resulting shot ID where applicable | Reliable result; same result on duplicate requests |
| Runtime entity-state batch | Snapshot ID/tick, current monotonic server clock anchor, required state-event watermark, typed length-bounded self-contained entity records | Unreliable; latest useful state per entity/life, no waiting for a lost previous batch |
| State event / round transition | Per-recipient state-event sequence, durable event ID, tick, referenced participants/entities, checked typed payload | Reliable and idempotent; replicated state remains the recovery authority |
| Accepted shot / impact | Shot/impact identity, shooter/life, execution/impact time, weapon profile, origin/direction or trajectory/material result | Public effects may be lossy; action result, damage/death and inventory/score convergence must remain durable |

GNS delivery does not establish application causality across message classes. Valve documents that reliable ordering is guaranteed on the same lane, while different lanes and unreliable messages can arrive in a different order. Hence readiness, epochs and watermarks are required even when reliable messages exist. [Valve socket interface](https://github.com/ValveSoftware/GameNetworkingSockets/blob/master/include/steam/isteamnetworkingsockets.h).

Start with one ordered reliable control/state stream per peer plus independently sequenced unreliable gameplay state. Use a small number of GNS lanes only if supported by the pinned dependency and justified by measurements; application queues/limits are required either way. Do not assume today's upstream headers match this checkout's packaged library.

### Reliable outbound submission

The version-one transport owner uses one reliable FIFO for each peer generation. Its slot span, encoded byte budget and maximum pending age are supplied by the owner. One submission call offers the oldest frame to GNS at most once. GNS acceptance retires the frame from the application queue. Buffer refusal keeps the frame with its original enqueue time. At the age limit the owner receives a close-required result before another send can begin. Slot or byte exhaustion and terminal GNS errors also require closure. The owner can record the queued count, bytes, oldest age and first failure before retiring the queue with the connection. These metrics describe application backlog. Native send-buffer pacing applies the following traffic ceilings. The integrated transport still needs measured production budgets. [Queue](../../src/xrNetServer/Multiplayer/ReliableSendQueue.h), [GNS adapter](../../src/xrNetServer/Multiplayer/GnsReliableSend.h).

### Native send-buffer pacing

The peer owner serializes native submissions. Sample GNS pending reliable and unreliable bytes and sent but unacknowledged reliable bytes before each attempt. Retransmission moves reliable bytes between these counters. The allowance charges the encoded frame plus conservative reliable framing overhead. Lifecycle, admission, barrier declarations and durable events use a reliable control ceiling of 8,800 bytes. Commands, live snapshots and view cues share an unreliable gameplay ceiling of 4,400 bytes. Baseline and combatant barrier chunks use a reliable bulk ceiling of 1,116 bytes. Cosmetics may submit when the native counters are empty.

The bounds reserve space at the sender. Control and bulk still share one ordered reliable stream, so a later control frame can wait for retransmission of an earlier bulk frame. The owner must keep bulk production outside the control FIFO and emit dependent declarations in transfer order. A refused reliable frame stays with its producer for retry. A refused snapshot can be discarded. A terminal native status requires retiring the peer. The ceilings are initial limits for the small combatant captures. Validate the production bulk budget against measured RTT, fixture size and synchronization deadlines before accepting large transfers. [Policy](../../src/xrNetServer/Multiplayer/OutgoingTraffic.cpp), [GNS bridge](../../src/xrNetServer/Multiplayer/GnsOutgoingSend.h).

### Client hello

A `ClientHello` uses envelope tag `0x01` and carries protocol version `1` in the envelope. The server session, world epoch, and connection epoch are zero for this unbound message. The envelope carries the caller's message sequence.

| Payload field in order | Encoding |
| --- | --- |
| Build compatibility ID | 32 opaque bytes |
| Content manifest ID | 32 opaque bytes |
| Rules ID | 32 opaque bytes |
| Requested display name | `u16` byte count followed by up to 32 UTF-8 bytes. Empty means the client supplies no display preference. The field rejects an embedded U+0000. |
| Credentials | `u16` byte count followed by up to 128 opaque bytes. A count of zero carries no credentials. |

The payload length is 100 through 260 bytes. The decoder consumes the complete payload and rejects missing fields and trailing data. Admission compares the claimed compatibility IDs against the server's expected values and verifies credentials before assigning connection identity. [Codec](../../src/xrNetServer/Multiplayer/ClientHello.h), [independent golden datagram](../../src/test/multiplayer/portable/ClientHelloTests.cpp).

### Server welcome

A `ServerWelcome` uses envelope tag `0x02`. The server assigns a nonzero session and connection epoch. The world epoch may be zero for the initial world. The envelope carries the server's message sequence.

| Payload field in order | Encoding |
| --- | --- |
| Content manifest ID | 32 opaque bytes |
| Rules ID | 32 opaque bytes |
| Logical map ID | Little-endian `u16` byte count followed by 1 to 64 UTF-8 bytes. The field rejects an embedded U+0000. |
| Gameplay, physics, snapshot, and input command rates | Four positive little-endian `u32` values in millihertz, in that order. For example, 37.5 Hz is `37500`. |
| Respawn delay and spawn protection | Two little-endian `u32` durations in milliseconds, in that order. Zero represents no delay or no protection respectively. |
| Round time limit and frag limit | Two little-endian `u32` values, milliseconds then frags. A zero value disables its criterion. |

The payload spans 99 to 162 bytes and the decoder consumes it completely. The client resolves the map against the verified content manifest. Timing and rules profiles validate the advertised settings before use. [Codec](../../src/xrNetServer/Multiplayer/ServerWelcome.h), [independent golden datagram](../../src/test/multiplayer/portable/ServerWelcomeTests.cpp).

### Admission reject

An `AdmissionReject` uses envelope tag `0x03` during unbound admission. The server session, world epoch, and connection epoch are all zero. The envelope carries the server's message sequence and a payload of exactly one `u8` reason.

| Reason | Byte | Meaning |
| --- | --- | --- |
| `MalformedHello` | `0x01` | The hello failed wire validation. |
| `UnsupportedProtocol` | `0x02` | The peer's protocol version is unsupported. |
| `IncompatibleBuild` | `0x03` | The build compatibility ID differs. |
| `IncompatibleContent` | `0x04` | The content manifest ID differs. |
| `IncompatibleRules` | `0x05` | The rules ID differs. |
| `CredentialsRejected` | `0x06` | Required credentials are absent or invalid. |
| `ServerFull` | `0x07` | No eligible match slot is available. |
| `ServerBusy` | `0x08` | The pending-admission limit has been reached. |
| `AdmissionTimedOut` | `0x09` | The initial admission deadline expired. |
| `InvalidState` | `0x0a` | The request is invalid in the current admission state. |

All other reason bytes are reserved and rejected. Client presentation maps these codes to local text. When peers have no shared envelope version, connection failure diagnostics surface the incompatibility. MP-022 owns the state transitions and selects the reason. [Codec](../../src/xrNetServer/Multiplayer/AdmissionReject.h), [independent golden datagram](../../src/test/multiplayer/portable/AdmissionRejectTests.cpp).

### Client join confirmations

Both messages travel from the client on the reliable control stream. The envelope carries the message sequence and the server-assigned session, world epoch, and connection epoch. Session and connection must be nonzero. World epoch zero is valid.

`ClientMapLoaded` uses tag `0x04` and has an empty payload. The client sends it after loading the arena assigned by `ServerWelcome`.

`ReadyAcknowledgement` uses tag `0x05` and has a 16-byte payload in this order.

| Payload field | Encoding |
| --- | --- |
| Baseline ID | `u32` |
| Barrier ID | `u32` |
| Accepted snapshot tick | `u32` |
| State-event watermark | `u32` |

The decoders require the exact payload size and return owned values. Bind a decoded confirmation to the tracker for the receiving transport connection. `PeerJoin` checks the current identity and compares the acknowledgement with the server-declared barrier. [Codec](../../src/xrNetServer/Multiplayer/ClientJoin.h), [independent datagrams and readiness handoff](../../src/test/multiplayer/portable/ClientJoinTests.cpp).

### Server join barrier

The server sends `ServerJoinBarrier` on the ordered reliable control/state stream, scoped to the receiving peer by the bound envelope. Its exact 16-byte payload uses the four fields in the [ready acknowledgement layout](#client-join-confirmations) in the same order. The server and client use their own envelope message sequences. The barrier ID names the staged snapshot and the event watermark identifies the last event the client must apply before that snapshot. The server queues the declaration before any event beyond its watermark. The public roster transfer uses the [combatant barrier chunk layout](#public-combatant-barrier-chunks).

The declaration and acknowledgement have distinct tags and decoders. A declaration only supplies the barrier values. The client checks the current identity and baseline, applies the required state, and sends the acknowledgement. [Codec](../../src/xrNetServer/Multiplayer/ClientJoin.h), [handoff test](../../src/test/multiplayer/portable/ClientCatchUpTests.cpp).

### Public combatant barrier chunks

The server sends bound `CombatantBarrierChunk` frames on the ordered reliable control/state stream after the declaration. Each frame starts with the same 16-byte barrier identity, followed by these fields.

| Payload field in order after the barrier | Encoding |
| --- | --- |
| Total public record bytes | `u32` |
| Total public record count | `u16` from 0 through 32 |
| Chunk index | Zero-based `u16` |
| Record stream bytes | The canonical chunk of the complete public roster |

Every chunk repeats the same declaration and totals. The byte count must be possible for the declared number of [public combatant records](#public-combatant-record-bodies), including their framing. A nonempty roster uses up to three chunks at successive 1,024-byte offsets with the exact remaining tail, as in the baseline transfer. A full frame is 1,078 bytes. An empty roster uses one header-only chunk with both totals and the index set to zero. [Chunk codec](../../src/xrNetServer/Multiplayer/CombatantBarrier.h), [golden and transfer tests](../../src/test/multiplayer/portable/CombatantBarrierTests.cpp).

### Catch-up state event

The server sends `CatchUpStateEvent` on the ordered reliable control/state stream. The envelope binds the receiver's session, world, and connection. Its message sequence is independent of the per-recipient state-event sequence. The first event kind, `0x01`, retires one combatant body. It carries exactly 35 payload bytes.

| Payload field in order | Encoding |
| --- | --- |
| Selected baseline ID | `u32` |
| State-event sequence | `u32` |
| Durable event ID | Nonzero `u64` |
| Server tick | `u32` |
| Event kind | `u8` equal to `0x01` for combatant despawn |
| Participant ID | Nonzero `u32` |
| Engine object slot | `u16` from 0 through 65,534 |
| Object generation | Nonzero `u32` |
| Life ID | Nonzero `u32` |

World epoch, baseline ID, ticks and sequences allow zero. The durable event ID identifies the same event when sent to different recipients. The decoder returns owned event fields and a view of the checked frame for catch-up retention and application. Keep the datagram alive and unchanged until the queue copies the bytes or the client finishes applying them. The world adapter resolves the exact body in the current world and checks its participant before retiring it. The portable replica registry applies despawns to checked body identities. Other event kinds, live delivery, and engine world application follow separately. [Codec](../../src/xrNetServer/Multiplayer/CatchUpDespawn.h), [wire and handoff tests](../../src/test/multiplayer/portable/CatchUpDespawnTests.cpp).

### Live snapshot batch

The server sends `SnapshotBatch` on the unreliable state stream using the bound envelope for the receiving peer. The payload starts with a 22-byte header.

| Payload field in order | Encoding |
| --- | --- |
| Snapshot ID | `u32` |
| Authoritative server tick | `u32` |
| Monotonic server clock anchor | `u64` milliseconds from a server-session monotonic origin |
| Required applied state-event watermark | `u32` for this recipient |
| Record count | `u16` from 1 through 32 |
| Records | In order, each with a `u8` kind, a `u16` body byte count and that many body bytes |

The current framing assigns `0x01` to public human combatants and `0x02` to public stalker combatants. It rejects unknown kinds, empty bodies, missing records and trailing bytes before returning a cursor. The 1,100-byte frame cap includes all headers and records. Zero is valid for the clock anchor, snapshot ID, tick and watermark. Batches can share a tick and arrive in any order.

The header is copied. Record views borrow the unchanged datagram. The typed decoder validates the [public combatant record bodies](#public-combatant-record-bodies) in the whole batch before the receiver applies any record. Current connection and world checks, body lifetime, tick ordering and applied-event gating belong to the receiver. [Batch codec](../../src/xrNetServer/Multiplayer/SnapshotBatch.h), [framing tests](../../src/test/multiplayer/portable/SnapshotBatchTests.cpp).

#### Outbound public combatant captures

The version-one owner gives the queue all relevant public combatants for one receiver and server tick. The queue checks the complete capture and packs up to 32 unique combatants into at most three 1,100-byte datagrams. Packets share the capture ID, tick, clock anchor and required event watermark. Each uses its own envelope message sequence. On success the caller advances its sequence base by the number of encoded datagrams. Individual packets can arrive and apply independently.

The newest valid capture replaces any unsent remainder. An empty capture discards the remainder and advances the latest tick without sending a packet. Durable lifecycle messages carry despawns. Equal, stale and ambiguous ticks cannot refresh the pending age. The session owner retires the queue when its peer/world identity or live readiness is invalidated.

Each submission attempts one packet. A transient GNS refusal consumes that packet and lets the owner consider the remaining packets on later turns. The unsent remainder expires at the configured monotonic age measured from staging. The queue exposes pending packet count, wire bytes and age. It requests an unreliable no-delay send and distinguishes refusal from native acceptance and connection failure. The [native pacing budget](#native-send-buffer-pacing) bounds native buffering after submission. [Queue](../../src/xrNetServer/Multiplayer/SnapshotSendQueue.h), [GNS adapter](../../src/xrNetServer/Multiplayer/GnsSnapshotSend.h).

### Initial-state baseline transfer

The server sends `BaselineBegin`, `BaselineChunk`, and `BaselineEnd` on the reliable control/state stream. The envelope carries the message sequence and the receiving peer's bound session, world epoch, and connection epoch. World epoch zero is valid.

`BaselineBegin` has a 20-byte payload in this order.

| Payload field | Encoding |
| --- | --- |
| Baseline ID | `u32` |
| Capture tick | `u32` |
| State-event watermark | `u32` |
| Total baseline-data byte count | `u32` |
| Record count | `u16` |
| Chunk count | `u16` |

A declaration allows at most 4 MiB, 8,192 records, and 4,096 chunks. The declared chunk count equals the total byte count divided by 1,024 and rounded up. An empty baseline has zero bytes, records, and chunks. A nonempty baseline declares at least one record. The transfer header caps the record count at the declared byte count. Record framing is checked after assembly.

`BaselineChunk` carries a `u32` baseline ID, a zero-based `u16` chunk index from 0 through 4,095, and 1–1,024 opaque baseline-data bytes. The envelope length delimits the data. In a declared transfer, the encoded record stream is split at successive 1,024-byte offsets. The final chunk carries the remaining bytes. `BaselineEnd` carries the `u32` baseline ID alone.

The sending owner retains one immutable encoded source and submits at most one Begin, chunk, or End per turn while its control queue is empty. The transfer consumes an envelope sequence only on native acceptance. Deferred reliable work retains its cursor and can use the next available sequence when retried. The transfer has an owner-supplied monotonic deadline and is retired when the selected baseline or connection changes. [Sender](../../src/xrNetServer/Multiplayer/BaselineSend.h).

Decoded chunk data borrows the datagram. The transfer owner checks the identity and baseline ID against the active declaration, checks each chunk against its declared offset and length, and verifies completeness and the encoded records before publishing a baseline. Aggregate staging limits and readiness remain with the transfer and world owners. [Codec](../../src/xrNetServer/Multiplayer/BaselineTransfer.h), [independent datagrams](../../src/test/multiplayer/portable/BaselineTransferTests.cpp).

### Pending admission decision

The connection owner starts one pending tracker per connection with an absolute monotonic deadline, initially 10 seconds after connect. A hello received at or after the deadline expires before validation. The same deadline applies while waiting for a slot. Expiry reports a reason once when the peer enters `Closing`.

The tracker validates the complete unbound hello and compares build, content, and rules IDs in that order against server requirements. A protected server requires nonempty credentials and calls its verifier with the borrowed bytes. An open server skips credential verification. The first verified hello produces a slot request carrying the message sequence and borrowed display name. The connection owner supplies the assigned identity for the welcome and the roster supplies the reservation.

The peer remains `AwaitingSlot` if another hello arrives before expiry. Such a hello yields `InvalidState` for diagnostics and leaves the original request intact. The initial terminal failure tells the caller to send one rejection. Calls after `Closing` yield `InvalidState` without another rejection. [Portable tracker](../../src/xrNetServer/Multiplayer/PendingAdmission.h), [deterministic tests](../../src/test/multiplayer/portable/PendingAdmissionTests.cpp).

### Pending admission capacity

The connection owner starts each peer through one configured pending limit before processing a hello or consuming match resources. `TryBegin` returns `ServerBusy` at capacity without creating a tracker. Zero capacity rejects every attempt. Each `AwaitingHello` or `AwaitingSlot` tracker consumes one place, and neither a repeated hello nor a premature completion releases it.

The initial admission place is returned on `Admitted`, `Closing`, or destruction while still pending. Moving a tracker transfers its place. The connection owner deduplicates starts per connection, serializes tracker operations and keeps the limit alive until all pending trackers release it. Poll deadlines even when no packets arrive and process expiry before new starts on the same turn. The transport owner closes rejected peers promptly. The pending limit and the roster capacity govern different stages of admission. [Tracker and limit](../../src/xrNetServer/Multiplayer/PendingAdmission.h), [capacity tests](../../src/test/multiplayer/portable/PendingAdmissionLimitTests.cpp).

### Admission completion

Complete the handoff on one serialized owner turn while the peer is `AwaitingSlot`. The owner supplies current welcome settings and the server-assigned session, round and connection identities. The tracker checks the initial deadline first, then verifies that the welcome carries the content and rules IDs from the accepted hello and can be encoded.

The roster can provisionally hold one eligible slot. The reliable welcome queue copies the encoded packet while the reservation is held. Successful queueing commits the reservation and moves the peer to `Admitted`. The roster owns that committed reservation through loading and releases it on disconnect or later failure. A failed queue operation publishes no packet and cancels the hold. Adapter calls stay on the owning turn without reentering admission. An eventual transport failure after successful queueing follows normal disconnect cleanup.

No eligible slot yields `ServerFull`; expiry yields `AdmissionTimedOut` once. These reasons can be sent to the peer. Invalid welcome configuration and local queue failure close the connection with a local diagnostic. Repeated completion after a terminal transition returns `InvalidState` without another reservation or response. After `Admitted`, the initial deadline ends and loading/readiness have their own lifecycle. [Portable handoff tests](../../src/test/multiplayer/portable/AdmissionCompletionTests.cpp), [authoritative roster policy](multiplayer-bot-ai-design.md#population-joining-and-lifecycle).

### Input and discrete actions

`PlayerInput` uses bound envelope tag `0x0d` and the unreliable command delivery class. The payload is little-endian and contains a 12-byte header followed by the command records and then the action records. The total datagram is at most 186 bytes.

| Field | Encoding |
| --- | --- |
| Body | `u16 ObjectId`, `u32 Generation`, `u32 LifeId`. All parts must identify an assigned body. |
| Counts | `u8` command count from 0 through 4, then `u8` action count from 0 through 8. At least one record is required. |
| Command record | `u32 CommandSequence`, `u32 ClientTick`, `s8` forward, `s8` right, `u16` yaw, `s16` pitch and `u16` held-button mask. Exactly 16 bytes. |
| Action record | `u32 ActionId`, `u32` originating command sequence, `u8` kind and `u8` parameter. Exactly 10 bytes. |

Move axes run from −127 through 127. Positive means forward or right. Divide the pair by the larger of 127 and its Euclidean length to preserve partial input and cap diagonal speed. Yaw wraps over a full turn in 65,536 units. Signed pitch uses the same scale and accepts −16,384 through 16,384 inclusive, representing −90° through +90°. Held bits `0x0001`, `0x0002`, `0x0004`, `0x0008` and `0x0010` mean fire, aim, sprint, crouch and walk. Other bits are reserved. Client ticks are inputs to MP-032 scheduling.

Action kinds `1` through `5` mean fire press, reload, equip, interact and jump. Equip carries an inventory slot from 0 through 31. Other kinds require a zero parameter. The game owner validates the actual slot and action eligibility. Repeat pending actions until acknowledged or expired independently of command history. A packet can carry an action whose originating command has already retired.

Select the receive window using the admitted transport connection and active body. The decoded session, world, admission epoch and body must match that window exactly. Start both streams at zero for a fresh life. Each stream has its own owner-supplied floor and accepts unsigned forward distances 0 through 63, including across wrap. The first valid record for a serial wins. Keep unseen reordered records within the window and return them in packet order. Duplicate, retired and too-far-ahead records contribute no input. Only the owner advances floors, and an ambiguous or backward advance leaves both floors intact. Replace the window when the connection, world or body changes. Execution time, acknowledgements and action outcomes belong to MP-032 and the later weapon rules. [Codec](../../src/xrNetServer/Multiplayer/PlayerInput.h), [receive window](../../src/xrNetServer/Multiplayer/CommandReceiveWindow.h), [golden datagram and delivery trace](../../src/test/multiplayer/portable/PlayerInputTests.cpp).

The weapon state machine owns semi-auto versus held automatic fire and cadence. Repeated press records plus a held button cannot produce two first shots. A request too old for the execution policy expires explicitly; retry is not unlimited retroactive firing. Final timeout/window values are measured configuration at MP-032/053, not implicit network-library defaults.

### Discrete action results

An action result uses bound envelope tag `0x11` in the reliable control class. The receiver checks the envelope identity and exact active body before applying the result. The 34-byte little-endian payload follows the 30-byte envelope.

| Payload field in order | Encoding |
| --- | --- |
| Body | `u16 ObjectId`, `u32 Generation`, `u32 LifeId`. |
| Action result | `u32 ActionId`, `u64` completed tick, `u8` outcome, `u16` reason. Outcomes 1, 2 and 3 mean accepted, rejected and expired. |
| Shot | `u8` presence flag, then `u64 ShotId`. A flag of 1 carries a shot on an accepted action. A flag of 0 carries eight zero bytes. |

The producer stages delivery from committed results and offers one result per pump after queued control traffic drains. Native refusal keeps the same result pending. The sender advances the shared envelope sequence on native acceptance and confirms the exact delivery demand. The wait deadline uses the same monotonic time as the control queue and starts when the sender first sees the head. Backpressure and duplicate requests keep that deadline. Timeout and terminal failure preserve the producer's pending result for diagnostics.

A completed action retains its outcome until its serial window is retired. A retry of a pending result shares its delivery demand. A retry of a submitted result during grace stages one new demand behind the existing backlog. A local demand ID distinguishes that resend from earlier transport confirmations. Advancing the action floor requires every received outcome in the retired prefix to have passed to the reliable transport, with any pending resend also accepted. [Sender](../../src/xrNetServer/Multiplayer/ActionResultSend.h) [Portable delivery tests](../../src/test/multiplayer/portable/ActionResultDeliveryTests.cpp)

### View cue delivery

A survivor's view cues use bound envelope tag `0x12` in the unreliable snapshot class. The coordinator sends them only to the client that controls the struck body, once that client has taken control. Cues felt before then, and another survivor's cues, are not sent. Each published capture adds the body's cues to one pending frame per peer. The earliest four win, and the frame ages from its first cue. After queued control traffic and the action result, a pump offers the frame ahead of the next snapshot datagram. Native acceptance consumes the shared envelope sequence. A frame that the transport drops, or that has waited for the live snapshot age, is discarded rather than retried, since a late shake misleads more than a missing one. A transport failure closes the peer.

| Payload field in order | Encoding |
| --- | --- |
| Body | `u16 ObjectId`, `u32 Generation`, `u32 LifeId`. The body must be assigned. |
| Count | `u8`, 1 to 4. |
| Cue, repeated | `u16` length and 1 to 63 bytes of the effector section from `[A-Za-z0-9_.-]`, then an `f32` scale in (0, 1]. |

The payload holds at most 287 bytes. Decoding rejects an empty or oversized count, a malformed section or scale, an unassigned body and trailing bytes. The client presents cues only while active, from its coordinator connection and for its own body, and ignores a malformed frame. The native client rebuilds each effect from its own config section and plays it on the replica it views through. A section that its config lacks, or that lacks one of the effect's lines, plays nothing. [Codec](../../src/xrNetServer/Multiplayer/ViewCueMessage.cpp) [Sender](../../src/xrNetServer/Multiplayer/ViewCueSend.h) [Client session](../../src/xrGame/Multiplayer/CoopRenderedSession.cpp) [Playback](../../src/xrGame/ai/monsters/MonsterViewEffect.cpp) [Portable tests](../../src/test/multiplayer/portable/CoopViewCueDeliveryTests.cpp) [Coordinator tests](../../src/test/multiplayer/gns/CoopMapReplicationTests.cpp)

#### Worker action window retirement

The worker starts retry grace at the completed tick when it receives the first exact transport confirmation for a committed outcome. Grace runs through the configured action lifetime in completed ticks. A retry in grace can queue a resend. After grace, a pending resend still needs its own exact confirmation, and further retries leave the existing demand and grace deadline intact.

On each phased fixed-tick service, the worker retires the eligible serial prefix using the last completed tick. Each occupied slot in that prefix needs a committed result, confirmed delivery for all its demands, and elapsed grace. An eligible later result can close missing serials before it. The first occupied slot that fails those checks holds the floor at or before that serial. Empty slots beyond the last eligible result stay available for input. A retired serial cannot run again or queue another result. [Worker window](../../src/xrGame/Multiplayer/FixedTickPlayerActions.h) [Portable retirement tests](../../src/test/multiplayer/portable/FixedTickPlayerActionTests.cpp)

#### Worker action IPC

The existing map-gameplay exchange carries actions independently of held commands. In a request, header bytes 43 and 44 count action records and transport receipts. Movement records come first, then actions, then receipts. Each action carries the 26-byte map actor key, a `u32` input connection epoch and the 10-byte action record. Each receipt carries the actor key, epoch and a `u64` worker demand ID. A request can carry up to eight distinct actions and one receipt per survivor life, with bounds of 128 actions and 16 receipts per exchange.

In a capture reply, byte 43 counts result heads and byte 44 is zero. Heads follow the roster and portal records. Each head contains a `u8` roster index, `u32` input connection epoch, `u64` demand ID and the 24-byte action outcome and shot fields from the reliable result message. A capture has at most one head per roster actor. A result tick identifies the tick where the action committed and can precede the capture. Map exchanges without actions, results or receipts keep their existing byte layout.

The worker decodes the complete request before staging inputs. It matches world, worker incarnation, active lease, exact body and accepted input epoch before applying receipts and actions. It applies receipts first, so a retry can renew delivery demand for an outcome confirmed in the same exchange. The coordinator routes each head to its owning ready peer. After the reliable transport accepts it, the coordinator echoes the receipt while the worker still offers that head. Worker captures of the same demand keep that receipt available without repeating the LAN send. The receipt confirms transport acceptance, and the worker still owns outcome retention and serial retirement. [Map IPC codec](../../src/xrNetServer/Multiplayer/CoopWorkerMapGameplay.cpp) [Coordinator routing](../../src/xrCoopCoordinator/CoopMapReplication.cpp)

#### Worker view cue IPC

A monster view effect that the local player sees at once, a camera shake and screen post-process from one effector section, becomes a view cue on the struck survivor's actor on a worker. In a capture reply, byte 45 counts cue records; requests and replies without a capture keep it zero. Cue records follow the result heads in roster order and, for one survivor, in the order monsters recorded them. Each record contains a `u8` roster index, the 64-byte zero-padded effector section and a little-endian `f32` scale in (0, 1]. A section has 1 to 63 characters from `[A-Za-z0-9_.-]`; an effect whose section falls outside that charset makes no cue. A survivor keeps the first four cues since the last capture, so a reply carries at most 64. The capture takes each resident's cues once, a dead survivor's included, and a reply that is not delivered loses them, as it loses portal entries. The coordinator forwards them to the survivor's client as described in [View cue delivery](#view-cue-delivery). [View cues](../../src/xrNetServer/Multiplayer/CoopViewCue.h) [Map IPC codec](../../src/xrNetServer/Multiplayer/CoopWorkerMapGameplay.cpp) [View effect](../../src/xrGame/ai/monsters/MonsterViewEffect.cpp) [Portable tests](../../src/test/multiplayer/portable/CoopViewCueTests.cpp)

#### Worker NPC capture IPC

Map gameplay IPC version 10 uses header bytes 46 and 47 for stalker and mutant counts. These fields are zero in requests and rejected replies. In a capture, the fixed-width stalker bodies follow the last view cue, followed by the fixed-width mutant bodies. The total NPC count is capped at 128. The worker and coordinator must run matching builds.

The endpoint reads both NPC views for the same completed worker tick as the survivor samples. The coordinator validates the entire roster before replacing the previous one. An NPC keeps its type, body profile, and animation profile for its birth. Death remains final for that birth. A newer birth can reuse a retired slot. Interest is evaluated across both NPC types, with the nearest 16 selected for each peer. A reliable death precedes that peer's later poses or visibility exit. A late peer receives the corpse in its baseline or catches up the death from a retained event. [Worker reply](../../src/xrNetServer/Multiplayer/CoopWorkerMapGameplay.cpp) [Map registry](../../src/xrCoopCoordinator/CoopNpcRegistry.cpp)

#### Worker firearm execution

The map owner keeps one local executor per live shooter and firearm binding. The binding includes the exact shooter life and the firearm's object ID and registry birth. Equipment changes establish a new binding. The owner samples the muzzle after physics in `PoseHistory`, using the active tick as its stamp. The first valid sample is retained for that tick. Coordinates must be finite and the direction must be nonzero. The executor supplies a normalized direction to its backend.

During `Weapons`, the owner supplies the same tick and binding with the held trigger state and any admitted discrete press. An idle or release state can advance the backend once as well. A valid call consumes that binding's execution slot for the tick, even when the backend rejects the action. Stale intent or pose, another binding, and repeat calls leave the backend untouched. The backend uses the tick stamp and fixed tick duration for cadence and owns ammunition and shot creation. The existing player action window deduplicates incoming press IDs and publishes outcomes after commit. [Execution interface](../../src/xrGame/Multiplayer/WorkerFirearmExecution.h) [Action window](../../src/xrGame/Multiplayer/FixedTickPlayerActions.h)

The native magazine adapter binds an active local weapon to the registered shooter and weapon birth. A bound weapon takes trigger state through the executor and skips legacy fire advancement in `UpdateCL`. A discrete press starts a single shot or burst, automatic fire follows held input, and release cancels burst continuation. The adapter carries sub-tick cadence remainder into a shot fired as it becomes due. Idle time leaves no accumulated shot credit. The native magazine and chamber routines consume their own cartridges and use the worker pose for projectile origin and direction. The adapter can accept a cartridge without returning a shot ID. [Native adapter](../../src/xrGame/WeaponMagazined_Worker.cpp) [Cadence](../../src/xrGame/Multiplayer/WorkerMagazineFirearm.h)

Each IPC-bound survivor has a worker firearm lane for its current connection epoch. `PoseHistory` refreshes the world attachment from the solved character position on each tick, including catch-up ticks in one frame. It records that muzzle origin with the survivor’s aim direction. `Weapons` rechecks the equipped weapon’s registry birth and requires that tick’s pose. A missing pose rejects a due press without firing. A change of equipment or epoch ends the old weapon binding.

The lane uses held fire from the command applied in `Prepare` on that tick and resolves one due discrete action per tick. The action window uses one second of completed ticks for action lifetime and post-confirmation retry grace. Other discrete action kinds receive an unsupported result. The worker publishes press outcomes only after commit and retains them until the existing receipt and grace rules permit retirement. [Worker hookup](../../src/xrGame/xrServer_worker_survivor_ipc.cpp) [Firearm lane](../../src/xrGame/Multiplayer/WorkerPlayerFirearm.h)

### Human and native-NPC state

Human, stalker, and mutant combatants use distinct records under a common envelope. The codec writes portable fields. Each recipient routes the decoded record to the matching body type. A public record contains:

- Participant/entity/life reference and body/profile identity.
- Authoritative position/velocity as three checked `f32` values each for the initial prototype; body yaw and aim yaw/pitch encoded as bounded angles.
- Stance/movement/public-state flags, equipped weapon/profile, public weapon-action state and its start tick.
- Spawn-protection state/end tick as public match information.
- For NPCs: semantic locomotion/action animation state, phase/start tick, root-motion mode and traversal/climb state with a validated link reference when needed.

Own-player state additionally contains acknowledged simulated command, action results and complete restore state from MP-041, including own health/armor/ammo/timers. Do not send private inventory/health as an unconditional field of every remote record unless the rules explicitly make it public.

Spawn/baseline metadata maps stable body/animation profile IDs to resources. Match gameplay-relevant collision, rules, weapon parameters, hit-region definitions, skeleton/animation dependencies and enabled scripts through the content manifest. Cosmetic variation must not silently change exposed hit regions or muzzle/origin rules. NPC semantic animation IDs map to existing channels/motions; raw process pointers and unvalidated motion-table indices are not a portable protocol.

Clients interpolate the root and visual state. Client animation/root motion cannot move authoritative collision. The server evaluates the actual NPC pose required for muzzle/vision/hit volumes under the dedicated renderer; sending animation state does not remove that cost. If pose cannot be reproduced closely enough, fix the mapping or add a bounded corrective representation based on the measured mismatch.

Live batches may update complete entities independently rather than require every batch of a tick to arrive. Gate them on the applied state-event watermark; retain tombstones and reject old-life/old-tick records so a late snapshot cannot resurrect a despawned body. Unknown references can wait only in a bounded buffer or request repair; do not create an authoritative participant from an unsolicited snapshot fragment.

#### Public combatant record bodies

The `0x01` human record has exactly 63 body bytes. The `0x02` stalker and `0x03` mutant records start with the same fields and have exactly 89 and 88 body bytes respectively, including their extensions.

| Shared field in order | Encoding |
| --- | --- |
| Participant and body | Nonzero `u32` participant ID, `u16` slot from 0 through 65,534, nonzero `u32` generation and nonzero `u32` life ID |
| Body profile | Nonzero `u32` content profile ID |
| Position and velocity | Three finite `f32` coordinates for each vector, in X, Y, Z order |
| Body yaw and aim yaw | Two `u16` values, 65,536 units per turn |
| Aim pitch | `s16` in −16,384 through 16,384 inclusive, where the endpoints represent −90° and 90° |
| Stance | `u8` with 0 for standing and 1 for crouched |
| Public flags | `u8` with bits 0 for airborne, 1 for sprinting, and 2 for spawn protection. Stalker and mutant records use bit 3 for death. Mutant records support bits 0 and 3 and use bit 4 for cloaked and bit 5 for hidden. Both visibility bits clear means visible. The visibility bits are mutually exclusive and only apply to living bodies. Other bits are reserved. |
| Equipped weapon profile | `u32` content profile ID, with 0 for unarmed |
| Public weapon action | `u8` with 0 for idle, 1 for firing, 2 for reloading, 3 for equipping and 4 for holstering. Unarmed bodies use idle. |
| Weapon action start tick | `u32` |
| Spawn protection end tick | `u32`. The public flag records whether protection is active, including when the end tick wraps to zero. |

| Stalker extension in order | Encoding |
| --- | --- |
| Animation profile | Nonzero `u32` content profile ID |
| Locomotion and action channels | Each has a `u16` semantic ID, a `u16` normalized phase in units of 1/65,535, and a `u32` start tick. A zero semantic ID leaves that channel inactive and requires its phase and tick to be zero. |
| Root-motion mode | `u8` with 0 for simulation and 1 for animation-driven. Animation-driven motion requires an active channel. Simulation can use the profile's default pose with both channels inactive. |
| Traversal state | `u8` with 0 for none, 1 for climbing up and 2 for climbing down |
| Traversal link | `u32`, nonzero for climbing and zero otherwise |

| Mutant extension in order | Encoding |
| --- | --- |
| Animation profile, locomotion and action channels, root-motion mode | The same fields, order, and validation as in the stalker extension |
| Body pitch | `s16` in −16,384 through 16,384 inclusive, where the endpoints represent −90° and 90° |
| Body roll | `s16` with 65,536 units per turn and −32,768 representing −180° |

Mutants encode standing, idle, and zero weapon profile, action start tick, and protection end tick in the shared fields. They use the typed combatant stream for baseline and barrier rosters and live snapshots. Reliable catch-up uses tag `6` for spawn and `7` for death. A death event requires the death flag and updates the existing body. A spawn or capture can introduce an existing corpse to a peer. Concealment and reveal use the same body identity in baseline, barrier and live records. This flag change uses co-op admission rules 3 for unpinned content and 4 for pinned content. Map gameplay IPC version 10 requires matching worker and coordinator builds.

These encodings are portable protocol values. The game maps native engine states to them and resolves body, weapon, animation, and traversal IDs against the loaded content and current world before applying state. The wire codec validates field widths, finite transforms, reserved values, and legal field combinations. The typed batch decoder owns its result and rejects a repeated participant or object slot anywhere in the same datagram. [Typed codec](../../src/xrNetServer/Multiplayer/CombatantSnapshot.h), [golden and batch tests](../../src/test/multiplayer/portable/CombatantSnapshotTests.cpp).

## 4. Coherent active-match joining

Peer states: `Connected` -> `Admitted` -> `Loading` -> `Synchronizing` -> `ReadySpectator` -> `Active`. Any stage can close cleanly. Transport connection success is not gameplay readiness.

1. Validate admission and client-consumed content. Reserve the human combatant slot using the atomic bot-fill/replacement policy; a loading reservation counts once toward capacity. It has a bounded loading deadline and is released on failure.
2. Load the configured arena while the server and other participants continue. Do not spawn an uncontrolled living body during loading.
3. At an authoritative boundary, capture the initial public world plus this participant's permitted private state at tick B and state-event watermark E. Stage checked reliable chunks with a baseline ID and byte/record totals.
4. Retain subsequent relevant events and self-contained runtime state under bounded per-peer limits. After complete baseline validation, apply events in order and a declared barrier state at tick C covering its required watermark. Do not combine a baseline from one epoch with events from another.
5. The client acknowledges that exact baseline/barrier in the current session/epoch. The server sends activation/ready state and chooses a safe spawn under the shared rules. A brief spectator view is allowed once the world is coherent.
6. If catch-up grows beyond the configured cap, rebase at a newer boundary. Limit repeated rebases and disconnect with a useful reason if the peer cannot synchronize; never allow unbounded queues. Wrong/old acknowledgements cannot activate a body.

The client must not wait for the continually moving server to become perfectly current. The barrier is a specific finite state; subsequent permitted live updates continue normally. If a round changes during loading/synchronization, invalidate the old baseline/barrier and synchronize the new epoch. Start with fixed conservative caps in MP-022/037 fixtures, then publish their measured values in configuration/runbooks.

Existing `M_SV_CONFIG_NEW_CLIENT`, `M_SV_CONFIG_GAME`, `M_SV_CONFIG_FINISHED` and `M_CLIENTREADY` show integration points. Existing map-change receive handling can reconnect; seamless map rotation is outside this initial contract. [Server config/spawn flow](../../src/xrGame/xrServer.cpp), [client receive](../../src/xrGame/Level_network_messages.cpp), [client startup](../../src/xrGame/Level_start.cpp).

### Client-side baseline staging

The serialized connection owner supplies an exclusive buffer from its staging budget and binds the receiver to the current session, world, and connection. The receiver checks the declaration against the wire limits and available storage before tracking the transfer. It uses a fixed receipt bitmap and copies accepted chunks to their canonical offsets.

A matching duplicate declaration or chunk is idempotent while receiving. A conflicting duplicate fails and preserves the accepted data. A matching end received before all chunks fails and can be retried after the missing chunks arrive. Once all chunks arrive, a matching end yields one read-only view of exactly the declared bytes for record validation. The view borrows the reserved buffer while its receiver and baseline remain current.

A same-map round advance clears the declaration and receipt bitmap. The next world can reuse numeric baseline IDs, while frames for the old world fail the identity check. Record validation, event catch-up, and world publication follow byte assembly. [Stager](../../src/xrNetServer/Multiplayer/BaselineStaging.h), [staging tests](../../src/test/multiplayer/portable/BaselineStagingTests.cpp).

### Same-round baseline replacement

The connection owner selects a replacement for an active or completed receiver. The declaration must match the current session, world, and connection, have a newer baseline ID and capture tick, and carry the same or a newer event watermark. Compare all three counters in their own 32-bit serial spaces. A forward distance of 1 through 2³¹ − 1 is newer, including across wrap. Declarations that fail freshness, manifest, or storage checks preserve the existing transfer.

An accepted replacement clears receipt and completion state and keeps the existing buffer reservation. Both received chunks and the end frame must match the replacement ID. Complete use of borrowed baseline and record views before accepting a replacement. The server owner controls when to rebase, the retry window, and readiness for the selected barrier. [Receiver](../../src/xrNetServer/Multiplayer/BaselineStaging.h), [replacement tests](../../src/test/multiplayer/portable/BaselineRebaseTests.cpp).

### Aggregate baseline staging budget

A shared `BaselineStagingBudget` limits the sum of byte reservations and the number of outstanding buffers. Each reservation covers at most 4 MiB. A zero-byte baseline still uses one buffer place. The staging owner serializes reservation and release across receivers and keeps the budget alive through all reservations.

The owner acquires the reservation before taking backing storage. The receiver takes the move-only reservation and requires it to cover the full supplied span. A completed receiver keeps its reservation while record validation reads the buffer. A same-map world advance retains the reservation for reuse. Return the backing storage on the same owning turn that destroys the receiver. An abandoned reservation returns both charges at scope exit.

Owners supply the limits. Arena measurements and live allocation, queueing, and cleanup scenarios determine the production values. [Budget](../../src/xrNetServer/Multiplayer/BaselineStagingBudget.h), [capacity tests](../../src/test/multiplayer/portable/BaselineStagingBudgetTests.cpp).

### Baseline record validation

The assembled byte range contains exactly the declared record count. Each record has a `u8` kind, a little-endian `u16` payload byte count, and exactly that many payload bytes. The payload can be empty when the schema for that kind permits it. Chunk boundaries can fall anywhere in the stream, including inside a record header.

Validate the staged identity and baseline ID against the current connection and selected baseline. Check the manifest and exact byte count, then read every record using the supplied schema. The schema recognizes supported kinds and checks their payloads without applying world changes. Missing records, truncated headers or payloads, schema failures, and trailing data all prevent returning a cursor.

Successful validation returns an ordered cursor over the reserved immutable buffer. Consume it while the staged view is valid. Concrete record layouts, cross-record consistency checks, and committing world state belong to the import path. [Validator](../../src/xrNetServer/Multiplayer/BaselineRecords.h), [record tests](../../src/test/multiplayer/portable/BaselineRecordsTests.cpp).

### Public combatant baseline records

The public combatant capture uses the human and stalker [record body formats](#public-combatant-record-bodies) and their `0x01` and `0x02` kinds inside the reliable baseline record stream. Each capture holds zero through 32 combatants in stream order. Only one record can use a participant ID or engine object slot. The largest capture is 2,944 bytes, split into three chunks by the existing baseline transfer rules.

The encoder validates all bodies and cross-record identities before writing caller storage. It returns the exact manifest, including the chunk count. The decoder checks the admitted receiver first, then the selected baseline ID, capture tick, and event watermark. It validates the whole framed stream and the typed body values before returning owned records. The staged buffer can be released after decoding. The world owner resolves the content IDs and commits the imported world before confirming the baseline to the catch-up tracker. [Combatant baseline codec](../../src/xrNetServer/Multiplayer/CombatantBaseline.h), [typed and staged transfer tests](../../src/test/multiplayer/portable/CombatantSnapshotTests.cpp).

### Server-side join readiness

The connection owner starts `Loading` after queuing the accepted welcome. Loading expires after 120 seconds, and a current-session/world/connection confirmation starts the 30-second synchronization window. Use monotonic wall time. An event at the exact deadline expires the peer before applying that event. The owner can poll idle peers and receives the stage-specific failure once for connection and roster cleanup.

During `Synchronizing`, the owner selects an initial baseline for the current identity, then declares its staged barrier. The barrier must name the selected baseline and cover its capture tick and event watermark. The peer acknowledgement matches session, world, connection, baseline ID, barrier ID, snapshot tick, and event watermark exactly. A successful match moves the peer to `ReadySpectator` once. The world owner handles activation and spawning after that transition.

A same-map round advance must increase the world epoch without wrapping. It clears the selected baseline and the old barrier and preserves the outstanding loading or synchronization deadline. A loading confirmation must match the new epoch. A peer already waiting as a ready spectator returns to synchronization with a fresh synchronization deadline. Peer messages cannot advance the epoch. The portable tracker operates on checked values. The client confirmation layouts are defined in the wire contract. Snapshot capture, catch-up delivery, and live integration follow their snapshot work items. [Tracker](../../src/xrNetServer/Multiplayer/PeerJoin.h), [join tests](../../src/test/multiplayer/portable/PeerJoinTests.cpp).

### Server-side baseline rebase

During synchronization the server owner can select a replacement capture before or after declaring a barrier. The server and receiver use the same baseline ID, capture tick, and event watermark freshness checks. A replacement capture must cover the tick and watermark of any declared barrier because the acknowledgement may still be in flight. A successful rebase clears the earlier barrier and preserves the synchronization deadline. Declare a fresh barrier for the replacement before accepting readiness.

Only accepted replacements spend retry places. The tracker keeps the last three accepted attempt times across same-map round changes. A place opens at exactly 60 seconds after the corresponding attempt. A fourth valid attempt with all three places still charged moves the peer to `Closing` and reports `RebaseLimitExceeded` once. The synchronization deadline takes precedence at equality. The server owner uses the terminal reason to close the connection and return its resources. [Join tracker](../../src/xrNetServer/Multiplayer/PeerJoin.h), [server rebase tests](../../src/test/multiplayer/portable/PeerRebaseTests.cpp).

### Server catch-up event retention

The server owner binds a queue to one receiver identity and selected baseline. The queue starts from the capture watermark and accepts consecutive `u32` sequences in the receiver's filtered state-event stream, including across wrap. The owner supplies nonempty serialized event bytes within the 1,100-byte message cap. The queue copies them into exclusive caller-owned storage. Separate caller-owned length slots bound occupancy to at most 4,096 events. Both buffers can reuse space from retired events.

Peek copies the oldest event into the caller's send buffer. The owner commits its sequence on the same turn the reliable transport queue accepts that event. Only then does the submitted watermark advance and the storage return to the catch-up queue. Failed submissions can peek and retry the same event. Short output buffers leave both the queue and the output intact.

A valid event that exceeds the count or byte capacity makes the queue report `RebaseRequired`. The owner selects a replacement capture covering the latest observed event sequence before replacing the queue. The old queue stops sending and retiring events while continuing to track consecutive observations. The replacement starts from its new capture watermark in fresh logical state. Live capture, event codecs, and transport scheduling follow their snapshot work items. [Queue](../../src/xrNetServer/Multiplayer/CatchUpEventQueue.h), [retention tests](../../src/test/multiplayer/portable/CatchUpEventQueueTests.cpp).

### Client catch-up and barrier application

The client owner binds a tracker to the selected baseline and receiver identity. After checked baseline import succeeds, confirm the exact capture to initialize the applied event watermark. Each next event must match the identity and baseline and carry the consecutive sequence in the receiver's stream. The world adapter applies each checked event atomically and reports success before the watermark advances. The transport owner retains events awaiting import or application.

A barrier may arrive before import. It must cover the selected capture tick and the current event watermark. The client applies events through the exact declared watermark and defers later events until the staged barrier snapshot is applied. Successful snapshot application yields the exact ready acknowledgement. A transport retry can reuse that acknowledgement while keeping the barrier applied once. Later events can proceed after snapshot application.

For a same-round rebase, the replacement must cover the applied event watermark and any applied barrier tick. A successful rebase resets import confirmation and the previous barrier. The owner replaces the tracker on an accepted world change. Concrete world application and transport integration remain with the engine owners. [Client tracker](../../src/xrNetServer/Multiplayer/ClientCatchUp.h), [application tests](../../src/test/multiplayer/portable/ClientCatchUpTests.cpp).

### Client public combatant barrier staging

The client owner constructs a stager for the declared barrier after the catch-up tracker accepts it. The stager uses the same exclusive buffer reservation and canonical chunk assembly as baseline staging. All three receiver identity fields and all four barrier fields must match before any bytes are recorded. An identical duplicate is idempotent during assembly. Conflicting totals or fragments leave accepted bytes intact. The owner replaces the stager when its trusted connection, world, or barrier selection changes.

Completion requires every canonical chunk or the explicit empty chunk. It validates the complete public roster and returns an owned snapshot with the exact receiver and barrier. Invalid typed records prevent publication. The completed snapshot survives reuse of the transfer buffer. The owner passes it to [barrier application](#public-combatant-barrier-application) at the declared watermark. [Stager](../../src/xrNetServer/Multiplayer/CombatantBarrier.h), [staging tests](../../src/test/multiplayer/portable/CombatantBarrierTests.cpp).

### Public combatant barrier application

The client owner passes the owned staged roster to the barrier importer on the serialized world turn. The selected catch-up tracker and replica world must agree with the snapshot. The tracker requires the exact declaration, completed baseline import, and exact applied event watermark before invoking world application.

The importer uses the same atomic roster replacement as baseline import. It rejects stale captures, retired bodies, and conflicting identities before invoking the world callback. Success publishes the complete public roster and seeds active bodies and the full-capture tick at the barrier tick. A failed callback leaves the earlier roster and replica history intact and keeps the barrier retryable.

The tracker marks the barrier applied and returns the exact readiness acknowledgement after the roster commits. Later events and live ticks can then proceed. An acknowledgement retry supplies the current outgoing message sequence and reuses the applied barrier without reapplying its roster. Rebase invalidates the previous barrier, including when the replacement declaration reuses its numeric ID. [Importer](../../src/xrGame/Multiplayer/CombatantBarrierApply.h), [portable join handoff](../../src/test/multiplayer/portable/CombatantBarrierApplyTests.cpp).

### Public combatant baseline import

The client owner imports the complete active public combatant roster for the selected capture. An empty capture represents an empty roster. The import requires the selected connection and boundary and the matching replica world. The replica registry preflights all bodies before world application. It rejects a retired generation or conflicting identity and requires a changed body for an active participant to advance in generation and life. A capture must cover the last successful full-capture tick and each current body's applied tick in serial order. The full-capture tick stays available across a same-world reconnect even when the roster is empty.

The world callback resolves content and replaces the public roster atomically on the serialized owner turn. Failure preserves the old world, active registry, and retirement history and leaves the selected capture unconfirmed. On success the registry retires omitted and replaced lives and seeds every retained or new life at the capture tick. The catch-up tracker then confirms the applied event watermark exactly once. Duplicate capture delivery preserves later events and body updates. An accepted world advance clears the registry history and full-capture tick. [Importer](../../src/xrGame/Multiplayer/CombatantBaselineImport.h), [transaction tests](../../src/test/multiplayer/portable/CombatantBaselineImportTests.cpp).

### Client combatant replica identity

The client owner registers current bodies from trusted baseline or lifecycle data. Each active body occupies one of 32 places. A participant and an engine object slot can each have at most one active body. Repeating an exact active registration is idempotent.

The registry classifies snapshot references in the current session and world before the owner applies state. An exact active participant and body is current. A lower generation than a known active body in the same slot is stale. A different participant or life for the active slot and generation is a conflict. An unseen generation is unknown and can await lifecycle data. Invalid identities and references to another world fail classification.

An exact despawn removes the active body and records its generation for that slot. Any reference at or below that generation stays stale for the rest of the world, including a replayed registration. A despawn for a stale, unknown or conflicting reference leaves the state intact. The owner supplies 65,535 generation entries, about 256 KiB, so history covers the entire valid engine slot range. A verified world advance clears the history and active bodies. [Replica registry](../../src/xrGame/Multiplayer/CombatantReplicas.h), [tests](../../src/test/multiplayer/portable/CombatantReplicasTests.cpp).

### Live replica snapshot application

After applying the finite synchronization barrier, the client owner supplies the current admitted receiver identity and the locally applied event watermark. A live snapshot must match the receiver, the registry world, and an exact active body. Trusted registration can seed the body's last applied tick from imported state. Duplicate registration preserves the existing tick.

Each complete update must be strictly newer than the body's last applied tick. Independent updates for different bodies can share a tick. Tick and watermark comparisons use 32-bit serial arithmetic. A duplicate or half-range tick is rejected. An absent or behind event frontier leaves the update pending, and a half-range watermark is rejected as ambiguous.

The owner serializes application with lifecycle changes. The callback applies the body's complete update atomically, reports failure without changing it, and does not reenter the registry. Only a successful application records the tick. Despawn and accepted world advance clear the affected tick history. Payload decoding, buffering, and application of the synchronization barrier stay with their owners. [Replica registry](../../src/xrGame/Multiplayer/CombatantReplicas.h), [snapshot tests](../../src/test/multiplayer/portable/ReplicaSnapshotTests.cpp).

### Typed live snapshot dispatch

The dispatcher accepts a fully decoded combatant batch. Its receiver identity must match the catch-up tracker, and the replica registry must belong to the same session and world. Baseline import and barrier declaration can finish before live dispatch opens. Dispatch opens after the barrier applies successfully and rejects any batch whose tick does not strictly follow that barrier in serial order. This protects state imported at the barrier even if a replica's own tick still reflects the initial capture. Rebase closes live dispatch until the replacement barrier applies.

Records are checked independently against the live event watermark and per-body registry. A typed world callback receives the decoded public state and batch header for an eligible human or stalker. Each outcome refers to the record in the same position in the batch. Unknown bodies, unapplied events, and failed applications are visible to the owner for deferral or repair. The next successful retry skips any body that already applied that tick. A late batch can still carry useful state for another body. The owner resolves content before updating engine entities and can use the bounded queue for deferrals. [Dispatcher](../../src/xrGame/Multiplayer/ReplicaSnapshotDispatch.h), [end-to-end portable tests](../../src/test/multiplayer/portable/ReplicaSnapshotDispatchTests.cpp).

### Bounded live snapshot retry

The client owner dispatches a decoded batch immediately and retains records waiting for an applied event or a trusted registration. The queue owns up to eight batches and selects only unresolved records, at most 256 references across the retained batches. A successfully applied record retires obsolete held updates for that body. An unknown body with an ambiguous event watermark consumes no queue capacity. A failed world callback reports repair and leaves its tick unapplied.

For the same participant, body, and required event watermark, retain the newest deferred tick and keep the first copy at an equal tick. Different required watermarks can make an older update useful sooner. When the owner retries, evaluate the newest batch tick first by distance from the applied barrier. For batches sharing a tick, try those with applied event requirements first. Recheck the registry and applied event watermark for each selected record. The per-body gate then drops already-applied or retired records.

When a new batch cannot fit, preserve the existing held records and report repair. Accept a replacement at capacity if it frees a whole batch slot. Records applied immediately still take effect even if another record in the same batch exceeds the queue. A trusted change of connection, world or applied barrier clears held work on the next queue operation. Foreign packets cannot change that scope. The owner schedules retries after event and lifecycle application and handles repair or rebase requests. [Queue](../../src/xrGame/Multiplayer/ReplicaSnapshotQueue.h), [portable tests](../../src/test/multiplayer/portable/ReplicaSnapshotDispatchTests.cpp).

## 5. Round and spawn behavior

Proposed phase defaults: load -> wait for the first active human/bot -> running -> results/intermission -> reset -> next round, waiting again if no combatants remain. Bots can start/run a match without humans. Results/intermission starts at ten seconds, configurable; this duration is an engineering default rather than a user-selected value.

Running ends when twenty server minutes expire or a participant reaches fifty frags. Freeze the result at one authoritative boundary; resolve any same-tick tie through the documented MP-053/061 policy. Initial tie default is a shared result, not connection order or an unrequested overtime system. Timers use server gameplay time, not client clocks.

At reset, advance `WorldEpoch`, stop old actions/jobs, clear active projectiles and old prediction/history/event baselines, reset scores/inventory/pickups, and publish new lives/state. Preserve admitted connections and static nav readers when their map generation is unchanged. Administrative round restart follows the same reset path. Changing maps requires a new server process/session.

Shared configurable spawn defaults are five seconds after authoritative death and two seconds of protection. Engineering interpretation: an accepted firing action clears protection before that shot participates in combat; a rejected/dry-fire request does not. Pickup collection alone does not cancel protection under this initial rule. Replicate a visible protection cue so humans and bot perception have the same permitted information. Test expiry and firing on the same tick, using explicit ordering.

Admit all eligible fire requests for a tick first, then clear every accepted shooter's protection in one pass before evaluating that tick's affected collisions. This prevents an iteration-order advantage. Retain protection start/end times with the entity life; cancellation shortens the end to the authoritative execution tick, not an arbitrary client timestamp. Historical hitscan/impact queries evaluate that life protection interval at the approved target-query/impact time, while present-life and current health/death checks still guard damage application. Do not rewind live health or grant a new life damage from the previous one.

Choose spawn locations through a bounded shared allocator, considering blocked volumes, occupied landings and recent danger. That allocator may inspect world state for spawn validity, but must not transfer hidden enemy positions into the new NPC's memory. Configure basic equipment and real map weapon/ammo pickups; no buying menu is required. Exact items, pickup cooldowns and hit-region multipliers are MP-004/061 content decisions.

## 6. Native-NPC integration checklist

MP-005 identifies the problems; MP-033/035/038/070 resolve them for production:

| Path | Required adapter/check |
| --- | --- |
| Roster and ownership | A stalker has a participant/player-state representation without a socket. Internal simulation ownership is separate from the visible killer/victim identity |
| Respawn/loadout | Existing DM respawn uses `ClientID`, client data and an actor server entity. Add a participant/body factory path for NPCs rather than casting a stalker into that actor path |
| Damage/armor/weapon handling | Use the same MP health, armor, damage, spread/cadence and material policies. Audit legacy NPC rank/stance dispersion and bone protection; retain intended aim skill without multiplying damage/toughness |
| Frags/deaths/results | Resolve shooter/victim participant from generation/life-safe entities, including NPC-owned projectiles and disconnected owners |
| Relations/group memory | Configure independent FFA hostility; prevent accidental ally relations, shared hidden enemy knowledge or squad target allocation among opponents |
| Spectator/HUD/kill feed | Actor-only filters cannot silently exclude NPCs. Represent their name/profile, weapon, score, death and protection state |
| Poses/animation/climbing | Dedicated CPU pose and NPC animation/traversal state feed real hit volumes and remote presentation; ordinary non-SP stalker export/import is not assumed sufficient |
| Scripts/global actor assumptions | Trace enabled callbacks and `Actor()`/`cast_actor()` assumptions. Use explicit participant/body context in MP where required and keep SP behavior isolated |

The actor/client coupling is directly visible in [DM respawn](../../src/xrGame/game_sv_deathmatch.cpp); mode-specific synchronization is visible in [stalker networking](../../src/xrGame/ai/stalker/ai_stalker_net.cpp) and [server spawn sync](../../src/xrGame/xrServer.cpp). This checklist does not label every actor-specific path a bug: many should remain human-only, while shared rules need adapters.

## 7. One authoritative tick owner and phase order

Implement one MP driver in the authoritative `CLevel` world context hosted by the dedicated process. `xrServer` routes/owns server entities but is not itself the full NPC/physics simulator. Proposed execution owner: the GameThread world phase, coordinated with frame barriers. Transport workers only queue data; the primary thread collects client input/presentation and does not concurrently mutate the authoritative MP world.

This requires controlled integration, not an extra callback alongside current stepping. `CPHWorld::OnFrame` already advances physics via a frame registration, `CLevel::OnFrame` advances bullets, and the GameThread scheduler runs NPC scheduled work. Retire/reroute the affected MP callbacks when the driver takes ownership; preserve SP and unowned legacy paths. [Physics world](../../src/xrPhysics/PHWorld.cpp), [level frame](../../src/xrGame/Level.cpp), [GameThread](../../src/xrEngine/EngineThreading.cpp), [frame registration](../../src/xrEngine/device.cpp).

The standalone co-op worker starts with `CLevel` driving scheduling and physics from the primary-thread frame callback. The worker scheduler receives one simulation-time pass per completed or attempted tick, and the worker physics world skips automatic frame registration. Its driver uses three explicit 150 Hz substeps per due 20 ms tick. Worker startup takes over the scheduler at its current time and teardown preserves outstanding scheduler delays. IPC stays on the outer loop, and map capture ticks come from completed driver ticks. The outer frame reconciles direct retirements from frame callbacks before updating live objects. [Worker frame](../../src/xrGame/Level.cpp) [Scheduler](../../src/xrEngine/xrSheduler.cpp) [Physics](../../src/xrPhysics/PHWorld.cpp)

`Boundary` takes one FIFO batch of queued non-combat worker events. It applies the existing registry lifetime checks and reconciles a nonempty batch before the scheduler and physics run. World events queued by application, reconciliation or later phases wait for the next due boundary. An overflow or failed reconciliation stops this worker tick without publication or replay. The generic clock still supports deferring a boundary that has not changed the world. [Worker event routing](../../src/xrGame/xrServer_worker_events.cpp) [Fixed-tick driver](../../src/xrGame/Multiplayer/WorkerFixedTickDriver.h)

After the world batch has reconciled, `Boundary` processes delayed game events, updates the game rules and services due respawns once. The result reconciles before scheduling and physics, and queue validation catches overflow from both the rules and reconciliation. Rule-generated world events stay queued for the next boundary, while rule-generated combat events can resolve later on the same tick. The legacy rule deadline calculations use the existing engine clocks. [Worker rule pass](../../src/xrGame/xrServer.cpp) [Worker boundary](../../src/xrGame/xrServer_worker_events.cpp)

Worker startup enables clip metadata loading before game assets load. A headless worker reads duration and hearing metadata from the existing Ogg assets and skips the PCM cache. The worker backs `ref_sound` playback and feedback with logical emitters. It sets their simulation time before applying `Boundary` and advances them in `Decisions`. A delayed voice starts at the first due turn and gets its full clip duration from that turn. It emits one pulse at the start and repeats every 500 ms of simulation time while active. A later phase that starts a voice leaves its first pulse for the next `Decisions`. Deferred stop cancels a worker voice immediately. Headless playback has no fade to finish. [Logical emitter](../../src/xrSound/WorkerSoundEmitter.cpp) [Playback timing](../../src/xrSound/WorkerSoundTimeline.h) [Worker Decisions](../../src/xrGame/Level.cpp)

Worker maps load the optional `level.som` for hearing occlusion. The same `Decisions` turn registers the pulses through the native listener query and occlusion checks, then dispatches the resulting notifications before scheduling. Two-dimensional worker sounds use the source object’s world position. Pauses and frames without a due tick do not advance voices. Emitter stop, expiry, rewind and source release cancel pending pulses. Detaching the handler ends the worker voices and clears the queue. Ordinary levels keep frame playback, pulse generation, registration and dispatch. [Audio queue](../../src/xrSound/SoundEventQueue.h) [Listener registration](../../src/xrEngine/IGame_Level.cpp)

Worker stalkers share one perception clock across hearing, sight, hit records and danger selection. The clock reads the active fixed tick during a phase and the last completed tick between phases. Sound and hit cues that promote a sight record use the same tick clock and the worker tick duration. Memory ranking, retained visibility windows, danger cutoffs and hit-based enemy inertia compare simulation timestamps. Hearing decay uses elapsed simulation milliseconds between cues and keeps the configured per-cue multiplier. Ordinary levels keep frame-time perception. The existing save fields store elapsed ages and restore them against the active clock. Lua memory and danger accessors retain the original frame timestamp of each observation for compatibility with `time_global()`. [Clock policy](../../src/xrGame/Multiplayer/PerceptionClock.h) [Record timestamps](../../src/xrGame/memory_space.h) [Danger selection](../../src/xrGame/danger_manager.cpp)

Enemy selection records its accepted change and last active selection on the perception clock. The switch inertia window includes its final millisecond, and only hits with a later timestamp count as new for reselection. A selected enemy refreshes the post-combat wait, which expires when its age reaches the configured duration. The planner can bypass the wait after losing the selection. The initial zero timestamp uses the origin of the level’s clock. [Enemy timing](../../src/xrGame/Multiplayer/EnemySelectionTiming.h) [Native planner retention](../../src/xrGame/Legacy/StalkerPlanner/stalker_property_evaluators.cpp)

Native worker combat actions capture the perception clock at initialization and report the deadline reached on the first due turn at or after their configured inertia. Changing an action’s inertia applies to the same start, and restarting an action captures a new start. First-turn checks use the same clock. Frame actions continue to use their frame start. Look-out can refresh its posture when 5000 simulation milliseconds have elapsed. Throw completion stamps the stalker and squad together, and grenade selection waits until both configured intervals have passed. [Action deadline](../../src/xrGame/ActionDeadline.h) [Look-out and grenade timing](../../src/xrGame/Multiplayer/StalkerCombatTiming.h)

The worker squad location manager stamps new and repeated warnings on the shared perception clock. A warning at a matching position restarts the interval and retains the longer configured duration and the larger radius. Within its radius and member mask, a timed warning multiplies the cover score by the fraction of the interval elapsed. The factor reaches one at the deadline, and a zero-duration warning is neutral. `Decisions` visits each group once after `Boundary` succeeds and removes expired warnings before sound registration and scheduling. A timed warning is removed on the first tick past its deadline, with the existing cover invalidation for affected members. A warning tied to a registered source object can outlive its penalty and uses timed retention once that source is gone. Ordinary maps use their frame clock and existing squad update cadence. [Warning timing](../../src/xrGame/Multiplayer/DangerLocationTiming.h) [Native danger locations](../../src/xrGame/agent_location_manager.cpp) [Decision order](../../src/xrGame/Multiplayer/StalkerAuthority.h)

On a worker scheduler turn, the shared squad update becomes eligible after 1000 simulation milliseconds and runs once when a member next requests it. Grenade registration transfers the original observation time to the assigned member. The member checks the reaction delay from detection, with zero allowing an immediate reaction once assigned. A friendly alarm adds its existing 1000–1500 ms playback delay to the fuse time the grenade reports as remaining when the member reacts: tick time on workers and frame time on ordinary maps. A disarmed grenade supplies no delayed alarm, and its cover warning keeps the base interval. [Squad timing](../../src/xrGame/Multiplayer/SquadTiming.h) [Grenade assignment](../../src/xrGame/agent_explosive_manager.cpp) [Native reaction](../../src/xrGame/ai/stalker/ai_stalker_misc.cpp)

Worker squad wound and death reports capture the shared perception clock when registered. A duplicate pending report keeps the first timestamp. The squad copies that timing into the assigned member’s reaction. The member can respond on its first eligible planner turn at or after 2000 simulation milliseconds from registration. The planner uses the observed member’s current life state to select the wounded or tolls cue, with the original 2000–3000 ms sound playback delay. Ordinary maps use frame time for the reaction delay. [Registration and assignment](../../src/xrGame/agent_corpse_manager.cpp) [Shared reaction timing](../../src/xrGame/Multiplayer/SquadTiming.h) [Native reaction](../../src/xrGame/ai/stalker/ai_stalker_misc.cpp)

The worker scheduler collects observations from due stalkers. After it succeeds, `Decisions` visits those stalkers in object ID order to select from known enemies and request distribution when a target is missing or wounded. A squad consumes its periodic and fallback requests together, at most once per tick. Requests made after that pass remain pending. The existing native assignment rules publish masks for target selection without changing sight, sound or hit memory. Due stalkers apply the assignments before their scheduled combat planners run. Continuations recheck registry birth and readiness. Ordinary maps retain legacy synchronous distribution and memory sharing. [Worker squad timing](../../src/xrGame/Multiplayer/WorkerSquadEnemyDistribution.h) [Native scheduling](../../src/xrGame/xrServer_map_worker.cpp) [Assignment consumption](../../src/xrGame/memory_manager.cpp)

An authoritative scheduled worker stalker turn in `Decisions` records its own baseline on the shared perception clock. The brain and movement planner receive the same elapsed simulation milliseconds. The first turn after initialization uses one 20 ms tick. Later turns cover the elapsed ticks since that stalker’s previous scheduled turn, including ticks when it was not due. Script-controlled turns advance the baseline under the existing script gate. A duplicate visit on the same tick supplies no second planning update. Ordinary maps continue to use frame elapsed time. [Planning clock](../../src/xrGame/Multiplayer/WorkerStalkerPlanningClock.h) [Scheduled stalker turn](../../src/xrGame/ai/stalker/ai_stalker.cpp)

After the scheduler succeeds, the worker starts or updates weapon plans for ready, living local stalkers in object ID order, using each stalker’s latest goal. It rechecks each candidate’s registry birth before planning. Ordinary maps use the scheduler fallback to initialize a plan and use frame updates to advance a running plan. The planner uses the firing-cycle interface to request or cancel fire for the equipped target weapon. The native adapter delegates to the inventory and reads cycle start and burst completion from the weapon. The aim and queue-wait actions rearm completed bursts. The native weapon state changes still enter through the worker’s ordered world queue. [Decision ownership](../../src/xrGame/Multiplayer/StalkerAuthority.h) [Worker stalkers](../../src/xrGame/xrServer_map_worker.cpp) [Native planner](../../src/xrGame/ai/stalker/ai_stalker.cpp) [Firing-cycle interface](../../src/xrGame/Multiplayer/StalkerFiringCycle.h)

In `Prepare`, each ready worker stalker with an interactive body can submit one steering command from its solved position. Route selection still checks native doors, obstacles and blocked progress. A grounded body advances the waypoint cursor only within the waypoint tolerance. The motor caps the command by the remaining distance and the physics substep. The three owned substeps apply ordinary route motion. `PoseHistory` updates the stalker position, spatial registration and eye origin before sampling equipment. Scripted root motion uses the native animation controller and seeds the body at the fixed-tick handoff. Jump and forced physics retain body control. [Steering policy](../../src/xrGame/Multiplayer/WorkerCreatureSteering.h) [Native route and motor](../../src/xrGame/movement_manager_physic.cpp) [Portable tests](../../src/test/multiplayer/portable/WorkerCreatureSteeringTests.cpp)

Worker monsters share this steering, without the stalkers' dynamic obstacle decisions. `OwnsWorkerCreature` selects the authoritative stalkers and mutants on a map worker; rats keep their frame drivers. In `Prepare`, after the stalkers, the worker collects the ready, living monsters in object ID order and rechecks each registered life. For each monster it opens the tick's route attempt, runs the monster control pass with the 20 ms update delta, and then stages and follows the route. A request made inside the attempt belongs to it, including the retry delay after a failure. `PoseHistory` publishes the monster positions, body yaw and pitch, scripted root motion, bones and eye before stalkers sense them, and only for the roster steered on that tick. `UpdateCL` no longer runs the control pass or sets the transform of worker creatures. Worker-owned creatures play their animation tracks on the tick. Before publishing, each monster advances its tracks by 20 ms, reports animation ends and plays the parts selected in `Prepare`. After the stalker poses, the worker checks the monsters' animation events and plays their footsteps, in the same roster order and only for the tick it published. Melee hits are `GE_HIT` events that `ResolveAndCommit` applies on the same tick. [Roster](../../src/xrGame/Multiplayer/WorkerMonsterTicks.h) [Creature steering](../../src/xrGame/Creature.cpp) [Monster control](../../src/xrGame/ai/monsters/basemonster/base_monster.cpp) [Portable tests](../../src/test/multiplayer/portable/WorkerMonsterTicksTests.cpp)

Worker-owned monsters run every ability on worker ticks. A hidden poltergeist has no physics body: its movement manager flies it along its route by one tick in the `Prepare` control pass, `PoseHistory` publishes the flight position, and hiding or showing destroys or creates its body in the scheduled turn, before the tick's physics. Burer and poltergeist object telekinesis and the burer gravi wave run in the monster's `Prepare` control pass, so their impulses join that tick's physics and the wave's strike joins its combat batch. The anti-aim ability detects its enemy's aim on scheduled turns and strikes the player it detected. A worker survivor pays stamina for the weapon in hand, and only the local player on an ordinary level drops it, plays the kick and sees the camera shake. The pseudogiant stomp fires in the monster animation event stage and hits every survivor in its ring with the native `GE_HIT`; survivors pay stamina under the same local-player rule, as they do for monster melee and jump hits, and each records the stomp's view effect, weakened like the hit, as a view cue. A controller takes monster enemies under control and strikes its enemy with the control hit's telepathic `GE_HIT` on scheduled turns; a struck survivor records the hit's view effect as a view cue, and its melee drains its authored stamina hit from a struck survivor under the same rule. Its psy tube holds one survivor at a time, starts on scheduled turns, pushes the survivor at the glide in the animation event stage and strikes with a telepathic `GE_HIT` in that tick's combat batch; the worker leaves the survivor's weapon in hand and runs no suicide mode, and only the level's own player or a legacy client presents the tube. An authored controller aura runs a hit cycle for each live survivor inside it, measured on scheduled turns and advanced in the controller's `Prepare` control pass, so its telepathic hits join that tick's combat batch; its sounds and screen effects stay with the local player. A bloodsucker's vampire attack restrains one free survivor at a time through the survivor's `SurvivorRestraint`, starts on scheduled turns and bites with its animation's melee hit, which joins that tick's combat batch; its hunger grows once per tick in the `Prepare` control pass, and only the held player, when it is the level's own, sees the grasp and the bite. A bloodsucker's cloak updates once per tick in the same pass, plays its change sound on every level and keeps the default model on workers; AI sight, hit immunity and the hidden gait read the cloak. A psy dog requests its phantoms as local spawns, which the worker applies at the next `Boundary` with the running game's type; each slot admits one phantom, and a dog that loses its enemy or dies dismisses every phantom, including those on their way. A phantom's appearance effect is a view cue for the survivor it attacks. Aura damage is measured at the player whose condition updates and dealt per 100 ms period of the perception clock, with the player as the hit's source; aura effects play only for the local player. A jump launches when its glide animation starts in `PoseHistory`; while physics alone moves the body, the steering plan releases AI control and the worker drives it with zero speed, as frames do. A thrown object hits the body it touches first with the native `GE_HIT`, and only the local player on an ordinary level reacts on its HUD. A weapon either monster holds decides its bursts in that pass and fires primary cartridges on the worker firearm lane, with the holder's life as the shooter. A poltergeist keeps a detection level for each target and updates its enemy's level in the same pass. Its attack and telekinesis read the enemy's level. A flamer starts flames at its enemy on scheduled turns, and each tick advances them after the monster animation events, so their hits read solved positions and join the tick's combat batch. Ordinary levels update detection per frame and also measure the local actor, who alone sees the psi effect. [Flight](../../src/xrGame/Multiplayer/PoltergeistFlight.h) [Impact rules](../../src/xrGame/Multiplayer/TelekineticImpact.h) [Detection](../../src/xrGame/Multiplayer/PoltergeistDetection.h) [Flames](../../src/xrGame/Multiplayer/PoltergeistFlames.h) [Gravi wave](../../src/xrGame/Multiplayer/GraviWaveTravel.h) [Anti-aim](../../src/xrGame/Multiplayer/AntiAim.h) [Stomp](../../src/xrGame/Multiplayer/PseudogiantStomp.h) [Hit recoil](../../src/xrGame/Multiplayer/MonsterHitRecoil.h) [Phantom slots](../../src/xrGame/Multiplayer/PsyDogPhantoms.h) [Influence damage](../../src/xrGame/Multiplayer/InfluenceDamage.h) [Vampire](../../src/xrGame/Multiplayer/BloodsuckerVampire.h) [Cloak](../../src/xrGame/Multiplayer/BloodsuckerCloak.h) [Portable tests](../../src/test/multiplayer/portable/PoltergeistFlightTests.cpp)

In `PoseHistory`, the worker synchronizes the roster’s solved positions before any stalker evaluates sight. Every ready local stalker, including an unarmed one, advances its sight action, head and torso look, and recoil using the current 20 ms tick. Sight action deadlines use simulation milliseconds. The worker refreshes the aim bones and eye transform before resolving the current equipment and capturing its muzzle. Script and smart-cover calls select sight goals for the next eligible pose pass. [Pose pass](../../src/xrGame/Multiplayer/WorkerStalkerSight.h) [Native stalker](../../src/xrGame/ai/stalker/ai_stalker.cpp)

A worker stalker admits one route preparation attempt per `Prepare` tick. Level and detail builders complete synchronously under that attempt, and steering checks the request revision before using the path. Changing the goal, patrol settings or restrictions supersedes the earlier attempt and its cooldown. A failed current build with no usable route sets a 1000 ms cooldown on the perception clock. A usable result clears the cooldown. Speculative detours leave failure timing to the accepted rebuild. Arena route exclusions age on the worker clock during preparation and use the same request admission. Frame-owned maps retain their deferred path work. [Route retry policy](../../src/xrGame/Multiplayer/WorkerRouteRetry.h) [Native publication](../../src/xrGame/movement_manager_physic.cpp) [Builder ownership](../../src/xrGame/detail_path_builder.h)

Worker blocker contacts are captured during the owned physics collision pass and stamped for that substep’s completion. Temporary passage is granted against the latest valid contact at a completed substep boundary. Collision checks use the completed count before each substep, so a valid grant covers its final substep. Contacts and grants expire after the first boundary at or past their configured 250 ms and 1200 ms lifetimes. The worker world advances this count only after its owned substeps. Probes and pauses supply no elapsed substeps. Ordinary physics worlds continue to use frame time. [Blocker timing](../../src/xrPhysics/PHCharacterAvoidanceTiming.h) [Character collision hooks](../../src/xrPhysics/PHAICharacter.cpp)

Worker static obstacle refresh chooses one radius in `Prepare` and uses it for both the candidate merge and the active query check. The initial wider scan becomes eligible 1000 simulation milliseconds after worker startup. Later 100 m scans are spaced from the last scan that ran. A stalker that resumes scanning after the deadline gets one wide scan on its first eligible turn. Intervening scans check the 2 m radius. Ordinary maps retain their frame radius policy. [Refresh timing](../../src/xrGame/Multiplayer/ObstacleRefresh.h) [Query integration](../../src/xrGame/static_obstacles_avoider.cpp)

Worker `Prepare` stages stalker route attempts before checking conflicts between the routes that are ready to move. The native query samples both predicted routes with the existing oriented collision boxes. In object ID order, passing routes make their conflicting neighbours wait. A passing route can read its candidate lives repeatedly during the current tick. Results include registry births and are replaced on the next tick. A route that is rebuilt during obstacle processing needs a new decision before it can steer. Scripted and physics-only bodies retain their existing movement ownership. [Decision publication](../../src/xrGame/Multiplayer/WorkerDynamicObstacleDecisions.h) [Native collision query](../../src/xrGame/moving_objects_dynamic_collision.cpp) [Route admission and steering](../../src/xrGame/movement_manager_physic.cpp)

A passing worker route with dynamic candidates chooses one radius for the candidate merge and active query check from the shared simulation clock. Wide scans are eligible every 1000 simulation milliseconds from startup or the last wide scan. Wait, absent and empty decisions do not consume the interval. Each stalker's static and dynamic avoiders track their own last wide scan. [Refresh policy](../../src/xrGame/Multiplayer/ObstacleRefresh.h) [Query integration](../../src/xrGame/dynamic_obstacles_avoider.cpp)

A worker stalker requests a pose for each door that intersects its route in `Prepare`. The first request in stalker ID order selects the pose for that tick. Matching requests share the transition. When those requests stop, the service restores the earlier script goal. One native use call starts an unsatisfied transition. A rejected script action is held for the life of that claim. `PoseHistory` checks the current door callback after the solver substeps. Registration generations and motion revisions prevent retired doors and replaced callbacks from publishing completions. A route can advance from the next `Prepare` after confirmation. [Transition service](../../src/xrGame/Multiplayer/WorkerDoorTransitions.h) [Worker phase hooks](../../src/xrGame/Level.cpp) [Door callback adapter](../../src/xrGame/doors_manager.cpp)

Worker `ph_door` sections stamp activation with the shared simulation clock, and scheduled `on_timer` checks use the same clock. A loading door rebases the existing signed 32-bit activation offset when the packet is read, before its callbacks register. Worker saves clamp offsets to that field’s range. Ordinary sections use frame time and `on_game_timer` uses game time. [Script clock binding](../../src/xrGame/script_game_object_inventory_owner.cpp) [Section timer regression tests](../../src/test/multiplayer/portable/WorkerDoorScriptTimingTests.lua)

The worker game calendar advances after the tick boundary succeeds and before `Decisions`. The current game-time factor scales each fixed interval. Changing the factor preserves the current time and its fractional remainder. Explicit calendar changes start a new interval. Worker `game.get_game_time()` exposes this calendar to `on_game_timer`; a door still evaluates the deadline on its scheduled script turn. Worker Deathmatch uses year 2001 with the configured map time of day to fit the packed Lua `CTime` field. [Clock policy](../../src/xrGame/Multiplayer/WorkerGameClock.h) [Game-state integration](../../src/xrGame/game_base.cpp) [Script clock](../../src/xrGame/xr_time.cpp)

The worker environment clock advances on the same accepted tick as the game clock, using the environment factor. Each clock carries its own fractional milliseconds. Environment time and factor setters affect only that clock. Worker `level.get_weather_game_time()` reads its time of day through the level API. [Paired worker clocks](../../src/xrGame/Multiplayer/WorkerGameClock.h) [Weather-time script read](../../src/xrGame/level_script.cpp)

A standalone worker initializes its weather timeline before loading map objects. After each accepted boundary it feeds the absolute environment time to the timeline and publishes keyframe names and times, fog, visibility distance and rain before `Decisions`. A normal cycle request waits for the current cycle’s next keyframe. During an effect it changes the return cycle. A forced cycle takes effect immediately at the current sample and cancels the effect. Each effect uses authored keyframe offsets with entry and exit fades scaled by the environment factor at start. The timeline consumes forward environment time across midnight and whole days. A rewind resamples the daily cycle, rebases a pending cycle change and preserves elapsed effect time. Pauses hold the last sample. Worker scripts use the existing cycle and effect APIs and can restore effects from remaining seconds. Manual keyframe overrides remain available to presentation sessions. [Timeline policy](../../src/xrEngine/WorkerWeatherTimeline.h) [Native boundary](../../src/xrGame/Level.cpp) [Environment adapter](../../src/xrEngine/Environment.cpp)

Weather manager callbacks can read the active or last completed worker tick in milliseconds through `level.get_worker_simulation_time()`. Ordinary sessions receive zero and use their frame timers. The Call of Chernobyl update gate and elapsed storm timers and the Shadow of Chernobyl map and day polling gate use that simulation sample. A late poll starts its next interval from the callback that ran. Weather rules still read the game calendar for hour and day changes. Shadow of Chernobyl saves keep the legacy frame deadline field, and a loading worker arms its runtime poll on the first update. [Script clock binding](../../src/xrGame/level_script.cpp) [LuaJIT fixtures](../../src/test/multiplayer/portable/WorkerWeatherScriptTimingTests.lua)

When supplied by the asset pack, `level_weathers.create_worker_update()` creates one callback per loaded worker map. The worker calls it in `Boundary` after world events, map clocks and the native environment sample. The first call initializes the map policy and installs its initial cycle. An active effect keeps playing with the new cycle as its return target. Clear Sky and Shadow of Chernobyl choose the first unconditional weather rule with no actor effects. Call of Chernobyl uses the bundled AtmosFear defaults for worker cycles. Call of Pripyat uses the authored weather graph and indoor settings. The native timeline supplies weather on maps with no worker hook. [Worker startup](../../src/xrGame/Level_load.cpp) [Boundary order](../../src/xrGame/Multiplayer/WorkerBoundary.h) [LuaJIT fixtures](../../src/test/multiplayer/portable/WorkerWeatherManagerTests.lua)

A worker reads the optional `level_weathers.get_worker_emission_policy()` at map startup. The policy supplies positive initial and recurring game-time ranges in seconds and authored day and night effects. Call of Pripyat supplies the three outdoor maps. Call of Chernobyl supplies eligible AtmosFear maps and uses the bundled frequency and enable settings. The scheduler samples the worker game clock after the weather update in each accepted Boundary. A rewind keeps the remaining delay. A forward jump can leave one emission due. Occupied weather or rejected playback holds that request for another tick. The environment clock owns effect progress. An accepted playback identifies the emission and starts its warning phase. This slice schedules phases, weather effects and the resulting gameplay atmosphere. [Emission scheduler](../../src/xrGame/Multiplayer/WorkerEmissionScheduler.h) [Worker setup](../../src/xrGame/Level_load.cpp) [Portable phase test](../../src/test/multiplayer/portable/WorkerEmissionSchedulerTests.cpp)

Each accepted Boundary exposes one emission phase through `level.get_worker_emission_phase()`. Warning begins on the tick that admits the weather effect. Impact and recovery begin after the configured numbers of 20 ms ticks. Call of Pripyat supplies 140, 35 and 15 seconds of warning, impact and recovery. Call of Chernobyl supplies 108, 102 and 12 seconds. A policy can override these durations in seconds. Omitted durations use the Call of Pripyat values. A paused or rejected tick supplies no phase progress. Game and environment time changes leave the phase deadlines intact. Weather expiry or replacement can release playback before recovery ends. If playback runs longer, the phase becomes idle at the recovery deadline and the next countdown begins when that playback ends. [Phase scheduler](../../src/xrGame/Multiplayer/WorkerEmissionScheduler.h) [Policy setup](../../src/xrGame/Level_load.cpp) [Portable phase tests](../../src/test/multiplayer/portable/WorkerEmissionSchedulerTests.cpp)

At startup, each worker reads the optional `level_weathers.get_worker_emission_shelter_config()` and loads the named LTX catalog from game config. A missing catalog declaration gives an empty query. An invalid declaration or unavailable catalog leaves the query empty and logs the load failure. The worker admits listed entries with no `condlist` or a literal `true`. `level.is_in_worker_emission_shelter(position)` reports whether any eligible live restrictor contains the supplied point using the native containment epsilon. It returns false for non-finite positions and outside a standalone map worker. Names are map-owned and geometry comes from the current registered objects on each call. Callers supply the solved world position when they need post-physics shelter. [Worker query](../../src/xrGame/Level_worker_shelters.cpp)

The scheduler supplies one damage pulse on the first impact tick. In `ResolveAndCommit`, the worker checks living, registered survivors and creatures in object ID order. It reads the solved character position when the physics controller owns movement and otherwise uses the current world position. Residents without a finite position or inside an eligible shelter receive no hit. A loaded shelter catalog is required. Each exposed resident receives one psychic hit at 1.0 power, with native protection and no attacker, weapon, bone or impulse. The shared combat queue validates the exact target birth on admission and again during application. Overflow stops the tick before the batch applies. Damage and environmental deaths are visible after the tick commits. An environmental death records a victim death with no kill or suicide credit. [Impact selection](../../src/xrGame/Multiplayer/WorkerEmissionImpact.h) [Native combat](../../src/xrGame/xrServer_worker_combat.cpp)

The authored anomaly definition adapter reads inline `[anomal_zone]` data or a config file named by `cfg`. Layer values override zone defaults. The adapter returns owned names, ordered artefact weights, starting artefacts, population limits, and patrol force data. An explicit empty starting-artefact list is valid. Omitted or all-zero weights resolve to uniform weights, and a conditional `coeffs_section` uses the authored base `coeff` list. The native reader resolves inherited LTX mine sections through `CInifile` and validates references against the supplied map field names, artefact settings and nonempty patrol paths. A valid zone can have fewer patrols than artefact slots. [Worker asset adapter](../../src/xrGame/Multiplayer/WorkerAnomalyAssets.cpp)

The anomaly state owner receives validated definitions and an initial layer for each registered zone birth. A spawn reservation binds to the current layer and one of its authored patrols. Pending slots and live artefacts share the layer’s population cap. A changed layer cancels pending slots, and live artefacts retain their original site and count against the new layer even when they exceed its cap. A queued spawn must still have its reservation before it creates an item. Spawn failure releases the slot. Successful reconciliation replaces the reservation with an association for the exact artefact birth. A successful worker attachment or exact-birth destruction releases that association. Zone retirement removes its associations and reservations. Reservation serials are unique for the worker owner’s lifetime. [Anomaly state owner](../../src/xrGame/Multiplayer/WorkerAnomalyState.h)

During standalone map load, the worker can fill empty patrol storage from the raw editor patrol chunk in `level.game`. It checks chunk bounds, versions, path names, point records and links before calling the native loader. A missing chunk supplies no paths. Invalid or compressed patrol data logs a diagnostic and leaves patrol storage empty. Arena patrol points retain their authored positions and use the local level graph when one is available. After a successful reconciliation that spawns an anomaly marker or field, the worker validates live zone definitions against the available fields and patrols. Each current, validated zone birth registers at layer one. Already registered births retain their state, and a zone with missing references can be retried after a later relevant spawn. [Native patrol load](../../src/xrGame/Level_load.cpp) [Zone registration](../../src/xrGame/xrServer_map_worker.cpp)

On the first tick that returns an emission to idle, the scheduler queues one internal world marker keyed by the emission's start tick. The marker shares the world and combat queue limit and carries the current registry birth watermark. On the next accepted Boundary, the worker applies and reconciles ordinary world events before the marker. It samples capacity after those events and applies final field and mine states for current births. A field stays enabled when any registered zone's active layer requires it. Zones born after the marker keep their layer and receive no spawn requests from it. [Scheduler](../../src/xrGame/Multiplayer/WorkerEmissionScheduler.h) [Worker queue](../../src/xrGame/Multiplayer/WorkerLocalEvents.h)

The refresh chooses an authored layer per eligible zone in object ID order. Within the selected layer it chooses one weighted artefact per authored respawn try, limited by free capacity, and chooses an authored patrol and point for each spawn. The batch checks the worker event limit for planned spawns before changing layers or field states. The server creates the records at the selected patrol points, reconciles the live objects, and binds patrol force and the slot to the exact artefact birth. Rejected creation frees the slot. Failed reconciliation stops the tick before publication. The two asset packs leave zone binding to the worker in standalone maps. [Recovery planner](../../src/xrGame/Multiplayer/WorkerAnomalyRecovery.h) [Native recovery](../../src/xrGame/xrServer_worker_recovery.cpp)

Before any stalker evaluates sight, the map worker records one solved body position per ready, living registered character with an interactive body. Fire-object sight can offset its native aim point horizontally by the difference between the two latest positions of that exact object ID and registry birth. Both samples must be from adjacent simulation ticks, including the current `PoseHistory` pass. Missing and non-finite samples break the pair. A forced transform or scripted motion handoff invalidates the previous sample, and travel over one metre in a single tick suppresses lead across that jump. Objects without current solved history use the native aim point. [Target history](../../src/xrGame/Multiplayer/WorkerTargetHistory.h) [Native target sampling](../../src/xrGame/xrServer_map_worker.cpp)

After recording solved target positions in `PoseHistory`, each ready worker stalker advances the active animation cycles and effects once with the 20 ms tick, releases completed blends through the native callbacks, and updates animation selection. The root-motion controller samples its authored transform from the current blend in the same pass. `Prepare` can seed the scripted body from that transform on the next tick. Sight and bone evaluation follow track playback, then muzzle capture resolves the current equipment. A replaced visual or retired life skips capture for that pass. Native frame playback resumes for death and keeps its elapsed time from the handoff. [Playback clock](../../src/Include/xrRender/AnimationTrackClock.h) [Worker pose integration](../../src/xrGame/xrServer_map_worker.cpp)

Worker footstep timing uses the active blend’s forward playback interval and authored step fractions. It records the crossed marks before selection can replace the blend and resolves the material sounds and native callbacks after the pose refresh. Each forward interval owns its end mark, and a zero mark belongs to the first forward sample of its loop. Material sounds and callbacks use the worker position regardless of the local camera. Rendered step particles remain on the presentation path. [Footstep timing](../../src/xrGame/Multiplayer/WorkerFootsteps.h) [Native step manager](../../src/xrGame/step_manager.cpp)

After pose capture and the monster animation events, the worker services each eligible stalker and mutant sound player once in `PoseHistory`, in object ID order. Sound requests use the active tick or the latest completed tick, and even a zero-delay request waits for the pose pass. A voice’s configured clip duration and stop delay begin with that first playback tick. The sound player follows the current named bone while native feedback is active and retires the voice at the simulation deadline. Death sounds can start and finish while the corpse remains registered, after a mutant leaves the steering roster. Rats and replicas keep frame playback. Existing mask and lifetime cleanup can stop a voice when its owner removes it. [Sound clock](../../src/xrGame/Multiplayer/WorkerSoundPlayback.h) [Native sound player](../../src/xrGame/sound_player.cpp)

For worker stalker primary cartridges, `PoseHistory` resolves the selected weapon and refreshes the world fire attachment with the solved body position. Native aim and the muzzle form one sample stamped with that tick, the stalker lifetime and weapon birth. `Weapons` resolves the current equipment again and consumes at most one pass for that sample. The native magazine and chamber routines advance at 20 ms, preserving burst completion, paired-barrel behavior, pump state and shot callbacks. Configured fire and reload recharge use the simulation tick of the last projectile launch. Missing poses or replaced equipment skip execution. Client-bound survivor input retains its own firearm cadence. [Worker stalkers](../../src/xrGame/xrServer_map_worker.cpp) [Native cartridge pass](../../src/xrGame/WeaponMagazined_Worker.cpp) [Portable tests](../../src/test/multiplayer/portable/WorkerStalkerFirearmTests.cpp)

For the underslung, RG6 and RPG7 launcher modes, the worker extends the pose sample with the registered loaded projectile. In `Weapons`, the worker checks the exact shooter, launcher and projectile births and both the live and authoritative ownership links. A successful commit consumes ammo and releases the native projectile for the next physics step. A refused or duplicate launch spends no ammo. The solver records the first valid contact. Fuse expiry uses ticks since launch and samples the solved projectile when no contact is pending. In `ResolveAndCommit`, the worker stops flight and activates the native explosion once, then advances the blast before the damage batch drains. Launcher unloads retire their loaded projectile through the world queue. [Lifecycle](../../src/xrGame/Multiplayer/WorkerProjectileLifecycle.h) [Native owner](../../src/xrGame/xrServer_worker_projectiles.cpp)

Hand grenades on a worker keep their fuse in `WorkerGrenadeFuse`. Arming counts from the active tick, or between ticks from the last completed tick, and arming again restarts it. Disarming keeps a pending detonation. In `Physics`, a contact applies the authored safe, delay and kick rules at the fuse's tick age. These are the rules ordinary maps apply. A disarming contact leaves a dud. A detonating contact disarms the fuse and requests detonation, as does a hit that detonates the grenade. In `ResolveAndCommit`, after launcher projectiles and before zones, the worker visits live registered grenades in ID order. It detonates a pending request or an expired fuse once through the native explosion and advances each explosion by 20 ms, with tick time for the gas blast and particle cadence. Its hits join the same tick's combat batch, and a grenade detonated by that batch explodes on the next tick. Workers do not route `GE_GRENADE_EXPLODE`, and neither the scheduler nor `UpdateCL` expires a worker fuse or advances its explosion. [Fuse](../../src/xrGame/Multiplayer/WorkerGrenadeFuse.h) [Native grenade](../../src/xrGame/Grenade.cpp) [Worker pass](../../src/xrGame/xrServer_worker_projectiles.cpp) [Portable tests](../../src/test/multiplayer/portable/WorkerGrenadeFuseTests.cpp)

The native worker stages movement by life, lease and connection epoch. In `Prepare`, the worker applies the newest held movement and aim once with the fixed tick duration. After 12 due ticks without newer input, the next tick uses neutral movement and releases held fire. `PoseHistory` synchronizes the actor to its solved position before sampling the muzzle. IPC snapshots report the serial only after the tick that applied it commits. Staging, skipping an unavailable actor and aborting a tick leave the existing acknowledgement in place. Repeating a bind in the current epoch preserves input and its acknowledgement. A newer epoch clears both. [Input lane](../../src/xrGame/Multiplayer/FixedTickPlayerInput.h) [Native actor](../../src/xrGame/Actor_Worker.cpp) [Worker hookup](../../src/xrGame/xrServer_worker_survivor_ipc.cpp)

The worker advances in-flight bullets once per `Weapons` phase. Each tick spends 20 ms multiplied by the configured bullet time scale. It divides that budget into equal substeps no longer than the interval set by the bullet frequency, using the existing console bounds for both settings. Every substep dispatches impacts and removals before the next one. Launches queued in the current tick become eligible after that pass, including launches from legacy NPCs. Hit dispatch queues damage for the same tick’s `ResolveAndCommit` phase. [Bullet manager](../../src/xrGame/Level_Bullet_Manager.cpp) [Bullet budget](../../src/xrGame/Multiplayer/WorkerBulletAdvance.h)

`ResolveAndCommit` takes one FIFO batch of queued worker hits and deaths after `Weapons`. All those weapon passes finish before native damage, death callbacks and score changes run. Snapshots publish after the batch completes and the clock commits. Combat events emitted while applying the batch wait for the next resolve phase. Registry birth stamps still fence reused IDs. The world batch in `Boundary` and the combat batch in `ResolveAndCommit` share the pending event and byte limits. Overflow before or during damage resolution stops the worker before publishing the failed tick. The driver cannot replay that tick. [Worker event queue](../../src/xrGame/Multiplayer/WorkerLocalEvents.h) [Native damage and death](../../src/xrGame/xrServer_worker_combat.cpp)

Logical tick contract at the proposed 50/150 Hz baseline:

| Phase | Work and state boundary |
| --- | --- |
| 1. Boundary/lifecycle | Drain bounded transport/control events; validate epochs/admission; apply scheduled round/config/roster/spawn changes. A reset occurs between ticks |
| 2. Evidence and decisions | Dispatch previous committed gameplay stimuli; capture coherent observations and run due bounded NPC planning. Select allowed human command state and NPC intent |
| 3. Prepare execution | Update allowed look/stance/movement and weapon intent/timers under one owner. NPC object handling queues fire intent; it cannot independently emit a second authoritative shot |
| 4. Movement/physics | Advance the owned world through exactly three 1/150-second substeps, including NPC bodies and supported contacts. Preserve required physics pre/post-step hooks |
| 5. Pose/history | Evaluate gameplay-relevant human/NPC poses and record the end-of-tick proxies/blockers, retaining the previous sample for swept queries |
| 6. Weapons/projectiles | Collect all admitted fire requests, clear their shooters' protection consistently, then derive validated query times and evaluate fire/projectile impacts against the selected history/rules. New launches do not receive an extra full tick of flight; query-time protection uses the life interval described above |
| 7. Resolve/commit | Apply deduplicated damage/death/score and inventory outcomes using the chosen same-tick trade/tie rules; commit authoritative stimuli and durable events once |
| 8. Publish | Build snapshots/owner acknowledgements after commit at the configured cadence; publish read-only diagnostics, then retire completed work |

Tick labels refer to a consistent boundary convention; MP-031 records it in clock fixtures. A human command's accepted fire/view times may select historical queries; an NPC fire request uses its admitted execution tick without fabricated latency. Preserve an explicit policy for same-tick deaths and ties through MP-053/061; packet arrival order cannot be that policy.

MP-031 must demonstrate one physics owner, one authoritative NPC execution path, one bullet/weapon advance and one event commit, including when render FPS changes or multiple ticks run in one frame. Add the smallest order-sensitive fixtures: movement changes a firing origin, a door blocks a shot, firing clears protection, and reset invalidates queued actions. Never infer correct order from visually smooth interpolation.

Initial overload policy: at most four catch-up ticks per outer update and at most eight ticks of accumulated simulation debt. Excess wall time is recorded as an overload pause; do not fabricate skipped physics ticks or give an actor extra movement credit. Gameplay timers advance only through simulated ticks, while network/admission/loading deadlines use monotonic wall time. Publish current tick/clock anchors so clients do not assume gameplay time advanced at wall-clock speed through a stall. Persistent slowdown/overload fails the performance gate; this policy bounds failure behavior rather than making it acceptable normal play. Verify it through real clock fixtures before MP-031 passes. It is not a promise of cross-platform ODE determinism.

## 8. Controls and configuration contract

MP-039 first inventories existing commands, then documents actual names. Proposed setting names are data contracts only until implemented.

| Setting/capability | Default / application point |
| --- | --- |
| Arena, bind/port, protocol/content profile | Startup; changing map requires restart |
| Round time / frag limit | 20 minutes / 50; stage edits for next round |
| Basic loadout / pickup roster and timers | Versioned arena/rules profile; stage edits for next round, restart if content identity changes |
| Respawn / protection duration | 5 seconds / 2 seconds; stage edits for next round |
| Results duration | Proposed 10 seconds; next-round setting |
| `BotFillTarget`, `MaxBots`, bot skill distribution | Validate and apply at a tick boundary; changes affect subsequent decisions/lives under documented policy, not retroactive shots |
| Status and diagnostics | Read effective/pending settings, participants/ready state, epochs, tick/input/network/AI costs |
| Restart round / stop server | Local server-owner controls; serialize through the lifecycle boundary and clean teardown |
| Client connect / disconnect / diagnostics | Numeric IP/port plus existing admission input; display rejection/loading reasons without logging secrets |

Use local configuration/console ownership initially; no new remote administration service is required. Invalid edits must not partially alter effective state. Reload/round reset is not a way to bypass content compatibility or capacity checks. Spawn, pickups and bot-fill changes remain authoritative and replay-safe.

## 9. Performance and completion evidence

The early wire representation favors diagnosable state over aggressive compression. For illustration, 32 combatant records averaging 64 bytes at 25 Hz already total 51,200 bytes/second, or 409.6 kbit/s, before headers/events. This is arithmetic, not measured record size or traffic. The former 100–250 kbit/s planning range is therefore an optimization goal to revisit, not a first-version acceptance cap.

Use a provisional **0.5–1.0 Mbit/s server-to-client planning allowance** for self-contained mixed human/NPC state, then measure actual batch sizes and event/pickup traffic. Thirty-two receiving clients would imply roughly 16–32 Mbit/s server egress before extra allowance. The normal 32-combatant limit still applies; 32 bots plus 32 human combatants is not an intended workload. Quantize/delta/interest-optimize only after correctness and measured bandwidth justify it.

All CPU/bandwidth values require actual Windows profiles on the supplied Ryzen 7 5700 machine, with isolated-server and cohosted-client settings identified. Keep rendering and server simulation costs separate. No such run was performed while writing these contracts.

Required evidence is in MP-005, MP-020/022/023, MP-031/035–039, MP-045/050/052/053/070 and MP-078–088. Concrete schema/golden-vector additions and timeout/buffer values must be versioned with the implementing work item; this document is not a passing test result.
