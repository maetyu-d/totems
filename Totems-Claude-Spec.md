# Totems
## C++ implementation specification for Claude Code · version 1.1

**Build a desktop live coding instrument in which the performer plays by rearranging nested Scheme expressions.** Every visible totem is an editable piece of the program. SuperCollider SynthDefs provide all sound generation. Totems is a working title. The design takes its starting point from Dave Griffiths’s Scheme Bricks. The language, interaction rules and performance guarantees below are new design decisions.

## 1. Instructions to Claude Code

Read this file in full and inspect the repository before making changes. Respect existing build conventions where compatible. In an empty repository initialise the targets in §12. Implement the vertical slices in order, running the corresponding tests before proceeding. Continue through the working desktop application. Keep the project buildable between slices. Record decisions, actual commands, failures and untested platforms in BUILDING.md. Deliver source, fixtures, example projects, SynthDef sources and build scripts, automated tests and a short performer guide. A rendered mock-up or a console interpreter alone fails acceptance.

The first build with audio must demonstrate one gesture. While a voice fires every fourth tick, lift its entire Play expression and drop it into a second When that fires every third tick. The sound changes rhythm without resetting the clock. The original timbre and all nested control expressions travel with it. The destination flashes when heard. Undo restores the original relationship on a subsequent tick. Both When forms for this exercise belong to the first Run as shown in Example A. The parked second root is for experimenting with cross-root moves.

### Scope

- Desktop C++20, CMake 3.24+, Qt 6 Widgets, QPainter, Qt Network, Qt Test and CTest. Target macOS 13 on Intel and Apple Silicon, and Windows 11 x64 with MSVC. Use a compatible Qt 6.8.x kit on these targets. Support headless core tests on Linux. Pin the tested patch version in build documentation.
- Run a dedicated local scsynth child. Use sclang offline to compile definitions. No dependency on the SuperCollider IDE during performance. Provide an explicit silent simulation mode with the same evaluator, clock and visual feedback.
- The main window contains a free canvas of totems. Exclude patch cords, timelines, piano rolls, mandatory text editors, permanent inspectors and track strips. The internal language is a deliberately small Scheme dialect. No general Scheme runtime required.
- Ship timing, list processing, functions, sound events, direct manipulation, persistence, undo and bounded self-editing. Reserve geometry-driven pitch, colour opcodes, autonomous moving agents and spatial collisions for separate experiments. Panning, zooming or tidying a score must leave its sound unchanged.

## 2. What the performer sees

The following geometry is authoritative and sufficient without any external image. The Scheme Bricks screenshot, if supplied, illustrates the intended nesting. Reproduce its organising principle with original rendering. A slender vertical column of coloured, square-cornered rectangles steps inward at each nesting level. The left edge and bottom lip of each enclosing expression remain visible. Read from the top down, following containment. There are no displayed parentheses. In the leftmost 12 px strip of a form, clicking selects the enclosing form even beside a nested child. The first row names the operation. Each argument occupies a row or a complete inset totem. An expression can be as short as one number or as tall as a whole instrument.

**Window.** Start at 1280 × 800 logical pixels, usable at 960 × 600. Near-black canvas #090909. One 36 px bar with Run/Stop, BPM, ticks per beat, beat counter, server status and Panic. One transient bottom line for the selected expression, its current value or an error. H hides chrome while keeping keyboard controls active. No decorative gradients, shadows, borders between every row or idle animation.

**Geometry.** Custom QWidget with a world-to-screen transform. At scale 1 use 16 px medium monospaced type, 24 px row height, 8 px horizontal padding, 12 px child indent and 6 px bottom lip. Increase row height if font metrics require it. Measure labels using the actual font. Atom width is max(56, text advance + 16). A form’s width is max(header width, 12 + widest child + 6). Height is header + sum of child heights + lip. Align siblings at the same x. Allow their right edges to differ. Use the same cached layout rectangles for drawing, hit testing, drop previews and accessibility. Draw outer fills first, text above fills, feedback last.

| Role | Fill | Text | Additional distinction |
|---|---|---|---|
| Form, even depth | #FF9000 | Black | Operator header |
| Form, odd depth | #BD4900 | White | Inset and lip |
| Binding or reference | #6634BD | White | Name |
| Integer | #C91636 | White | Signed digits |
| Decimal | #174BC0 | White | Decimal point |
| Instrument or control keyword | #FFCF00 | Black | Instrument name or leading colon |
| Empty slot | Canvas | White | Dashed outline and expected role |

Allow monochrome and adjustable text scale. Focus uses a double black/white outline. Armed roots show a filled triangle and parked roots an open square. A disabled form has a slash. These marks must survive monochrome mode. Show errors at the smallest responsible node with an underline and plain-language description. Avoid whole-screen flashes. At event onset brighten the Play header edge for 100 ms and mark its root. Reduced motion uses a steady recent-activity marker and count.

**First launch.** Open a stopped, editable example at a readable scale. Put a running-capable root on the left, a second, parked Run containing an empty When beside it and spare expressions on the right. Fit the view once. Leave clear space for a new totem. Never move the camera automatically during performance. Store viewport separately from program state.

## 3. Editing gestures

| Intent | Pointer | Keyboard or equivalent |
|---|---|---|
| Select | Click deepest visible header or atom | Arrows traverse visible preorder up/down, parent left, first child right |
| Create | Double-click canvas or a slot | N at focus or view centre, searchable form chooser |
| Change value | Double-click atom, or scrub horizontally | Enter edits, Return commits, Escape cancels |
| Move | Drag a header with descendants | X picks up, arrows select target, Enter places, Escape cancels |
| Duplicate | Alt-drag | D duplicates with fresh IDs |
| Detach | Drop on empty canvas | Shift+D detaches beside containing root |
| Arm or park | Click root mark | A on selected root |
| Collapse | Click disclosure mark | C toggles subtree |
| Delete | Context action | Delete or Backspace |
| Navigate | Middle drag or blank-space drag, wheel zoom | = and − zoom, I/J/K/L pan up/left/down/right, F frames selected or all |
| Transport | Bar controls | Space starts/stops, Escape twice within 500 ms panics |
| History | Context menu | Platform undo and redo shortcuts |

A toggles the selected Run root only. D requires a selection. With no selection these keys do nothing. Tab outside pickup cycles through roots. Escape clears selection when no gesture is active. Suppress global shortcuts while editing text except Panic. In pickup mode expose Before, After, Replace, Wrap and Empty Canvas as named destinations via Tab. Provide click-to-pick-up and click-to-place without holding a button. All drag operations must be possible one-handed without a modifier. Expose an accessible tree through QAccessible including role, value, child count, armed state, errors and available actions. Never announce every tick automatically.

- Begin drag after 5 logical pixels. Keep a ghost at the source and render the lifted subtree under the pointer. Freeze source geometry until the gesture ends. Edge pan within 24 px. Highlight the precise insertion line or replacement outline. Reject insertion into descendants.
- A gutter between children inserts into a variadic region. A fixed slot accepts a compatible replacement. Preserve displaced expressions as parked roots at the nearest free location to the right. Wrap inserts the selected expression into the chosen form’s first compatible slot. Mark missing required arguments with holes. No silent coercion between events, names and numbers.
- Empty canvas parks a detached expression. Only complete top-level Run forms can be armed. A newly created or duplicated root starts parked. Example files ship with the first Run armed and the transport stopped. Moving a whole root across empty canvas changes position only and preserves arming. Selecting Park explicitly silences it from the next unsealed tick. A detached child is never independently audible. A previous valid version containing that child can still play if detachment left a required hole. Detached pieces retain their internal structure and may contain free references. Show unresolved references when attempting reinsertion. Never execute loose Play or Edit fragments.
- A pickup is provisional. On release apply removal and insertion in one draft transaction. Escape, focus loss during drag or invalid target restores the original. One drag gives one undo entry. A scrub on an atom starts with its small right-edge handle. Dragging elsewhere on an atom moves it. A scrub uses 6 px per integer step or 0.01 decimal step, reversible from its initial value. Coalesce preview commits to one per tick and history to one per gesture.
- Empty variadic When/Run bodies are legal silence. Removing a required operand leaves a hole. When a complete form is dropped onto an occupied slot, replace it without first creating a hole. Preserve the last valid running version of an incomplete root with a visible **Playing Previous Version** badge. For a cross-root transaction validate all affected armed roots together. If any fail, hold the entire transaction until repaired or explicitly discarded. Keep Stop, Panic and Park effective even during invalid edits. Offer Restore Playing Version. Park always removes that root from the next unsent tick.
- Only lexical bindings established by ancestry apply. On moving a reference into a different binding of the same spelling, preview the new binding and require an explicit Rebind action. Provide a rename command that updates resolved uses while avoiding capture.

## 4. Program model

Use an immutable ordered expression forest. Each node has a persistent UUID, a tag and either a payload or ordered child IDs. Forms store the operator separately. Every non-root has exactly one parent. No cycles or shared mutable children. Moves preserve identity. Copies regenerate all IDs and remap references to copied internal edit targets. Use explicit root order for evaluation. Append new roots last. Provide Move Earlier and Move Later in the root menu. Dragging a root never changes priority. Drawing order and canvas coordinates are independent.

Keep DocumentDraft, validated PerformanceSnapshot, live transport state and view state separate. Resolve lexical references and instruments during validation. Compile to a compact instruction stream or indexed immutable tree with source IDs. The evaluator must never inspect widgets. Use structural sharing or release superseded snapshots on a non-scheduler thread.

The following notation is for tests, documentation and optional clipboard interchange. The normal editor displays the same trees as totems. Use UTF-8, parentheses, whitespace and semicolon-to-end-of-line comments in fixture files. Parse numeric literals in the C locale. Identifiers are case-sensitive ASCII letters followed by letters, digits, hyphens or underscores. Reserve built-in names. Reject unknown forms with source offsets. Do not evaluate pasted host code.

### Example A · first gesture fixture

~~~scheme
(run
  (when (zmod clock 4)
    (play pulse :freq 220 :amp 0.08 :dur 0.11))
  (when (zmod clock 3)))
~~~

Play is a single orange parent with an instrument leaf and three labelled control rows. Each row groups a keyword with its value subtree. A control row moves as one unit between compatible Play forms. In canonical storage use a Control node with keyword payload and one value child. Flatten to keyword/value pairs for fixture export. Missing controls use the instrument defaults.

### Example B · computation inside a control

~~~scheme
(run
  (let ((step (at (list 0 1 2 3 4) clock)))
    (when (zmod clock 2)
      (play pulse
        :freq (* 110 (pow 1.5 step))
        :cutoff (+ 400 (* 100 (mod clock 11)))
        :dur 0.16))))
~~~

At tick 2, step is 2, frequency is 247.5 Hz and cutoff is 600 Hz. The list advances with the global tick even when When is false. Drag the entire cutoff calculation into a compatible control to change what it modulates. This example uses an unbounded-in-octave chain of fifths over five steps. No implicit equal-tempered pitch conversion.

## 5. Language contract

Values are finite binary64 numbers, booleans true/false, immutable lists, lexical closures and Unit. Preserve integer spelling for display. Require exact integral values within ±(2^53−1) for integer arguments. No implicit truthiness. Evaluate arguments left to right except special forms. Zero-based indices. Bindings are immutable. Bodies execute in order, returning the last value or Unit if empty.

| Form | Semantics |
|---|---|
| (run body…) | Top-level tick callback. Evaluate each armed root once per tick in stored order. |
| clock, beat, time, bpm, tpb | Tick index from zero, fractional beat, elapsed scheduled seconds, current tempo and ticks per quarter note. |
| (when test body…), (if test yes no) | Evaluate only selected branch. When returns Unit. |
| (do body…) | Sequence expressions. |
| (let ((name value) …) body…) | Evaluate initialisers in outer scope, then bind simultaneously. Reject duplicate names. |
| (lambda (args…) body…), (call fn args…) | Lexical capture, exact arity. Reject cyclic definitions. No implicit global variables. |
| (+ a b …), (* a b …), (- a b), (/ a b), (pow a b) | Arithmetic. Division by zero or nonfinite result fails locally. |
| (mod a m), (zmod a m) | Euclidean integer remainder and remainder-equals-zero, m positive. |
| (= a b), (< a b), (> a b), (and a b), (or a b), (not a) | Numeric comparisons and short-circuit boolean logic. |
| (list items…), (len xs), (at xs i) | Ordered list, length, wrapped integer lookup including negative indices. Empty lookup fails. |
| (cycle xs), (map fn xs) | At index clock, or apply a pure unary closure to each item. |
| (rand lo hi) | Uniform from lo inclusive to hi exclusive. Equal bounds return lo. Reject inverted bounds. |
| (play instrument :key value …) | Evaluate numeric controls and append one event at this tick. Return Unit. |
| (rotate target k), (swap targetA targetB) | Queue bounded structural edits under §7. Return Unit. |

Represent Let binding pairs and Lambda parameters as dedicated rows. Provide templates for all forms, with role-specific chooser filtering. Play, Rotate and Swap are effects. Forbid them in tests, controls, initialisers and Map. Infer purity for lambdas, guard dynamically where needed. Validate statically knowable errors before publishing. On runtime failure discard this root’s staged events and edits for this tick, continue others and deduplicate diagnostics by node and error. Retry next tick.

Deterministic Rand uses the first 53 bits of SHA-256 of the concatenation of project seed (uint64 big endian), node UUID (16 RFC-order bytes), tick (uint64 big endian) and zero-based invocation count for that node this tick (uint32 big endian), divided by 2^53. Map in binary64 and cap at nextafter(hi,lo). Editing an unrelated branch must leave random draws stable. Use a tested library implementation.

Limits per project are 16,384 nodes, depth 64, 128 armed roots and 256 list elements per list. Per root per tick allow 4,096 evaluated nodes, 32 call frames, 32 events and 8 edit requests. Charge visits, list construction and Map iterations. Use a capped 256 KiB evaluation arena per root, reset after copying output. Cap global tick output at 128 events and 32 edits. Reject entire overflowing root contribution in stable order. Surface a budget indicator. Never hang the transport on hostile input.

### 5.1. Decisions for the compiler and chooser

The table in §5 is the exhaustive operator set for release 1.1. Time, clock, beat, bpm and tpb are reserved read-only symbols spelled in lower case. Run cannot be nested. Play schedules an onset without advancing time. All voices are finite. There is no implicit looping of a body within a tick. Keep the surface syntax closed to host-language evaluation.

- Numbers match the regular expression `-?[0-9]+([.][0-9]+)?([eE][+-]?[0-9]+)?`. Reject overflow. Keep arbitrary finite results as doubles. For Rand require a finite difference, and return the lower endpoint directly for equal bounds. Use the high 53 bits of the digest interpreted big-endian. Numeric equality is exact. Require finite Pow with 0 raised to 0 defined as 1. The character operators +, -, *, /, <, >, = are reserved operator tokens outside the identifier rule.
- Plus and multiply take at least two arguments. Let and Lambda require a nonempty body. Empty parameter and binding lists are legal. An empty Do yields Unit. All named built-ins have the exact arity shown unless marked variadic. A trailing ellipsis indicates zero or more entries except for the stated minima. Variable lookup searches outward. Closures expire at tick end. Map preserves order and length, takes a pure unary closure and accepts an empty list. Cycle of an empty list fails. Each nested list also consumes arena bytes.
- Use a conservative effect check. Literals, references and Lambda construction are pure. Mark effectful bodies at closure creation. Propagate known effects through Call. In pure contexts reject an unknown effect unless the evaluator checks the resolved closure before invocation. Put the guard at Play and both edit primitives too. Evaluating arguments must never leak events from a failed root.
- Play takes a literal instrument key followed by zero or more distinct keyword/value pairs. Required holes are invalid even in untaken branches. Validate static types where known, and check dynamic values at use. A missing Edit target is a diagnosed no-op, preserving all other effects. Target is syntactic only and has no value outside an edit operand. Fixture label maps belong to the fixture loader only.
- Generate the chooser and validator from a single descriptor table with operator, argument roles, repeated-group sizes, result kind, purity and defaults. New Run and When have an insertion gutter. New When defaults to (zmod clock 4). New Play defaults to sine with no overrides. Arithmetic templates start with numeric holes. Let has Add Binding, Lambda has Add Parameter, and both offer Add Body. Display editable name and value rows together. Include constants, variables in scope, boolean literals, target picker and every control from the manifest. Never rely on typing source to finish a fixture.
- For binding rows use the UUID of the declaration as the resolved symbol identity. A renamed binding updates all corresponding reference spellings atomically. A copied subtree keeps external references only if resolution agrees at the destination. Warn on Rebind. Orphan references may remain in a parked fragment. A clone with automatic targets outside its copied subtree retains original target IDs but cannot mutate another root.
- Render collapsed headers with hidden child count and activity marker. Inserting into a collapsed target expands it first. Provide a keyboard-accessible context action for every gesture, including global Freeze, Restore Playing Version, instrument import, tempo editing and source-free target selection. Retain a discoverable Show Controls action while chrome is hidden.

## 6. Transport and publication

Default 120 BPM, 4 ticks per beat, beat = quarter note. Permit 20–300 BPM and 1–24 ticks per beat. Use integral BPM and integral subdivision. Change subdivision only while stopped. Tick duration in seconds is 60 / (BPM × tpb). At defaults the interval is 125 ms. Schedule tick zero with a start lead of max(100 ms, lookahead + 10 ms). Start sets clock to 0 and onset to steady_now plus that lead. Stop resets the next start. No local sleeps or implicit time advances within expressions.

Publish a pending revision marker immediately after edits and display its effective tick until onset. Use a dedicated scheduler thread with monotonic absolute deadlines. Accumulate high-precision elapsed time, rounding only at conversion to a deadline. Never drive playback from paint, Qt UI timers or successive relative sleeps. Apply a tempo change at the earliest unsent tick, preserving that onset and using the new interval for the following tick. Integrate elapsed seconds across tempo changes. Beat is clock / tpb.

**Tick sequence**

1. At onset minus lookahead (default 60 ms, configurable 20–200 ms while stopped), capture the latest published user transaction. A tick is sealed once claimed by the scheduler. Report the first affected tick back to the UI. Never resend a sealed tick.
2. Apply valid manual changes and eligible structural changes from the preceding tick as described below. Freeze one version for all roots. Evaluate in stable order. Each event carries generation, snapshot revision, root ID, Play ID, tick, onset, instrument key and resolved controls.
3. Admit events under the voice limits, encode one OSC bundle per onset and write to the dedicated connection. Queue matching visual records with the same onset. Commit structural proposals for the next tick. Increment clock even during silence.
4. On the GUI thread drain visual records against monotonic time plus adjustable display offset. If the source has disappeared, mark its surviving root or the transport. Never flash a new unrelated node. Distinguish scheduled indications from confirmed server health.

If less than 5 ms of lead remains before onset, drop the late tick, report it and advance. After a long stall jump to the next schedulable tick, counting omitted ticks. Do not replay missed events or mutations. On sleep/resume or a wall-clock discontinuity over 50 ms, stop, tear down the dedicated server and recalibrate before restarting.

**Thread ownership.** Use a UI thread for draft and layout, validation worker for candidate construction and a scheduler owning the active forest and local socket. Use bounded queues, revision numbers and explicit acknowledgements. A worker result may publish only if its draft revision is still current. Send ordinary edits as validated patches with expected node versions. On mismatch rebase from the last acknowledged forest and revalidate. Maintain a separate atomic emergency flag. Never let UI rendering, file access, socket waits or worker validation block a tick. Bound outbound backlog to 256 KiB. Stop with a visible error on transport queue overflow. Coalesce disposable view updates only.

### 6.1. Transaction state machine

Use one in-flight validated user patch at a time. Group subsequent overlapping edits into the next draft. Disjoint roots may continue running. At pickup protect all touched roots from automatic edits via an atomic lock set. Protection takes effect at the next unsealed boundary. Already sealed updates are part of the editing base. Render a pending badge if audible and edit versions differ. Use the scheduler’s acknowledged latest revision when starting a gesture, never infer the base from the last flash.

| State or operation | Required result |
|---|---|
| Stopped | Validate and publish synchronously from the performer's perspective, with no tick and no evaluation. Starting waits for outstanding validation. |
| Dirty and incomplete | Hold every affected armed root at its last valid version. Exclude parked roots from validity checks. Retain draft for repair. |
| Valid and queued | Compare expected revisions for every touched root together. Swap all or none at the next seal. Release protection after acknowledgement. |
| Stale | Reapply the user command by UUID against acknowledged data, validate again, or retain a visible conflict if a destination vanished. Never silently discard an edit. |
| Park or delete an armed root | A high-priority mute set takes effect before validation at the next seal. It also suppresses stale activation patches. Undo reactivation requires valid content. |
| Restore Playing Version | Discard the whole pending transaction across its affected roots, restore positions and displaced pieces from its checkpoint and retain explicit mutes. |
| Freeze | Drop unsealed mutations, prevent new ones, preserve manual editing. A previously sealed change remains effective. |
| Stop | Discard pending automatic proposals and future activity cues. Keep the latest acknowledged forest, even if a sealed cue was cancelled. Keep drafts and allow validation to finish. Reset tick, random invocation counts and time on the next start. |

**Overload.** Evaluate each root into a temporary buffer. A root exceeding its own budget or remaining global event/edit budget contributes nothing. Continue with later roots if capacity remains. Voice admission happens separately in order after successful evaluation. A rejected voice has no onset marker. A late tick still accepts manual changes and incoming edits at its boundary but produces no events or new edit requests. During a multi-tick skip apply incoming proposals at most once. Check the deadline both before evaluation and immediately before writing. Reserve no voice IDs for skipped ticks.

**Ownership detail.** Keep the QProcess supervisor on a control thread with its own event loop so Panic can terminate a blocked child independently. Move socket ownership to the scheduler before connecting, service replies during all waits including when stopped, and keep time-critical queue polling bounded to 1 ms. Publish snapshot handles through a bounded single-producer/single-consumer queue per producer. Return reclaimed arenas to the worker. If the patch queue fills, retain the newest draft for validation and show Pending. For a full event queue fail closed, invalidate playback and enter Fault. Never drop panic, mute or server fault signals.

## 7. Performer-controlled self-modification

A project-level Allow Edits switch defaults off. For project C explicitly enable Allow Edits and release Freeze to start the demonstration. The command name Edit refers collectively to Rotate and Swap. When off show inactive Edit headers and ignore their effects. Add a visible Freeze action that suspends future automatic proposals while the current forest continues playing. Keep ordinary manual editing available.

An edit target is a special reference leaf created by picking a visible node. Store its UUID and show a small labelled thumbnail. Hover or focus outlines the target. In test fixtures use (target label) with a separate label-to-node fixture map. References never imply tree ownership.

- Rotate accepts a nonempty List form and an integer. Rotate child expressions left by k modulo length. Negative rotates right. Preserve all child identities.
- Swap exchanges two distinct numeric literal leaves in the same root. Both must remain valid at their destinations. Preserve UUIDs with the moved leaves. For the first release both Rotate and Swap must target nodes within the proposing root. These deliberately limited operations keep the scheduler’s mutation cost bounded.
- All proposals read the same starting snapshot. They first affect tick t+1. The scheduler performs bounded copy-on-write changes to indexed child arrays. Never invoke the full editor compiler in a tick. Reject missing, incompatible, parked or protected targets. Lock a subtree while it is being dragged or edited.
- A manual edit to a root wins over all pending mutations touching it. For remaining proposals, first in root and traversal order wins on overlapping target subtrees, including ancestors. Reject a conflicting Swap in its entirety. Apply the whole-root budget check in §6.1 before choosing winners among admitted proposals. Record skipped reasons. Never mutate the snapshot being traversed.
- Mirror accepted deltas into the UI in revision order. If a draft is pending, merge disjoint deltas and keep local dirty roots protected until resolution. On revision gaps request a complete snapshot. Update visual order at the corresponding onset. Save the acknowledged structure. Group each uninterrupted automatic evolution between manual operations into a single undo checkpoint. Undo freezes evolution before restoring a checkpoint. Cap history at 200 entries or 64 MiB.

**Example C · automatic variation.** In the project fixture assign the label levels to the List node below. Store the actual target UUID in the document. In the chooser, create Rotate, pick the List header and enter 1. At tick zero cutoff is 400 Hz, then 900, 1800 and 400. Freeze holds the current cutoff.

~~~scheme
(run
  (play pulse :cutoff (at (list 400 900 1800) 0) :dur 0.08)
  (rotate (target levels) 1))
~~~

**Independent evaluator fixture.** A list with leaves [10,20,30] feeds At with constant index 0. Another expression rotates it left by one every tick. The first four observed values must be 10,20,30,10. Reversing the two expressions’ order leaves that trace unchanged. A manual replacement of the first value with 99 before tick 1 suppresses the queued rotation and yields 99 on tick 1.

## 8. SuperCollider backend

### Ownership and startup

Use a dedicated server per session for predictable node IDs and emergency control. Locate scsynth via saved path, PATH or explicit file picker. Launch using QProcess with an argument array, no shell. Request TCP only on a free loopback port, two output channels, zero input channels, 128 audio buses, no automatic SynthDef loading. Initial arguments are -t PORT -B 127.0.0.1 -o 2 -i 0 -a 128 -D 0. Check supported flags against the installed executable and log its version. Retry a port collision with a new port up to three times. Use the selected system output device and report actual sample rate from server status.

State machine is Offline → Starting → Connecting → Loading → Ready → Running. Any failure transitions to Fault with Retry and Simulate. No automatic audible resume. Keep the editor usable without a server. Poll startup for up to 10 seconds. Keep a bounded stderr log. Connect to the owned process only. Never send global server commands to a pre-existing user session.

### Wire contract

Use OSC 1.0 over loopback TCP. Prefix each outer packet with unsigned 32-bit network-order byte length. OSC strings are UTF-8, null-terminated and padded to four bytes. Use big-endian int32, float32, blobs and 64-bit timetags. Handle partial reads, multiple messages per read and partial writes. Reject frames exceeding 4 MiB. Test against independent byte fixtures. Use an asynchronous connection or nonblocking pump on its owner thread.

1. Request /status, await /status.reply. Send /notify 1 and await /done for /notify. Track /fail at every stage.
2. Send each compiled definition via /d_recv with one blob. Await /done for each in order, then /sync with a unique int32 token. Wait for matching /synced. An earlier /fail invalidates readiness even if /synced arrives. Use a 5 s timeout per stage. For every command interpret /fail as failure even when followed by /synced. Correlate only one asynchronous definition load at a time.
3. Create session group 100 at the head of root 0 with /g_new 100 0 0. Create voice group 101 at its head. Create master synth 102 at the tail of group 100. Reserve stereo bus 16/17 for voice output. The master reads it after all voices and writes hardware 0/1. Wait for node acknowledgements and a final sync.
4. For each Play use /s_new with string definition name, int32 unique node ID starting at 1000, int32 add action 1, int32 target 101, then name/value pairs. Set out to 16 and pass validated controls as float32. Example type tags for one control plus out are ,siiisfsf. Never expose out, target or node ID to arbitrary score expressions.
5. Use OSC bundles headed by the eight bytes of #bundle including its trailing null, then the NTP timetag, then length-prefixed OSC messages. Convert deadlines using paired system and steady clock samples. Add 2208988800 to Unix seconds and encode fractional seconds in units of 2^-32. Handle the NTP seconds rollover modulo 2^32. Keep absolute scheduling independent of clock corrections within a session. Verify using a loopback capture.
6. Monitor /n_go and /n_end. Count pending plus active nodes, excluding master. Cap voices at 64. Drop newest excess events with a counter. Reclaim reservations on failed creation or confirmed end. Measure lifetime from scheduled onset, including time spent waiting for /n_go. If a voice exceeds declared lifetime plus 500 ms, issue /n_free and report its definition. Send /status once per second even when idle. Enter Fault on three consecutive missed probes. Treat an ambiguous /s_new failure as a session fault and clear all reservations after teardown. Restart the session before signed node ID exhaustion.

**Stop and panic.** Suspend dispatch, invalidate the generation, drop unsent messages and visual records. On the owned connection send immediate /clearSched, /g_freeAll 101 and /sync in order. Await matching /synced before allowing restart. If Stop cannot drain and acknowledge within 500 ms, tear down the child and enter Fault. Panic additionally mutes master immediately via /n_set 102 gain 0, discards queued client frames and terminates the owned process if acknowledgement fails within 250 ms. If a partial TCP frame prevents immediate control, terminate the child. After any Panic destroy the session, clear pending start requests and require an explicit fresh start with a new child and normal initial gain. Never reuse a muted master. On close send /quit to the owned child and reap it. Test that scheduled notes cannot reappear after Stop. Audio already buffered at the device can finish.

### SynthDef authoring and discovery

Ship synthdefs/build.scd plus a CMake build_synthdefs target invoking sclang with a script path and output directory. Use SynthDef.writeDefFile, exit on success and signal errors with nonzero exit. No server boot during compilation. Stage the .scsyndef files with a versioned JSON manifest and copy them beside the app or into its resources. Editor and simulation builds must work without sclang. An audio distribution must include the built files. Never run arbitrary .scd files from an opened project.

~~~json
{
  "schema": 1,
  "key": "pulse",
  "def": "totems_pulse_v1",
  "file": "totems_pulse_v1.scsyndef",
  "maxLifetimeSec": 9,
  "controls": {
    "freq":   [440, 20, 18000, "Hz"],
    "amp":    [0.06, 0, 0.25, "linear"],
    "dur":    [0.2, 0.01, 8, "s"],
    "pan":    [0, -1, 1, "bipolar"],
    "cutoff": [1800, 40, 18000, "Hz"],
    "width":  [0.5, 0.05, 0.95, "ratio"]
  }
}
~~~

Each tuple is default, minimum, maximum, unit. Offer controls directly beneath Play with inline units and current evaluated values on focus. Reject duplicate or unknown keys. Clamp finite dynamic values to declared ranges with a visible warning. Reject nonfinite values before OSC encoding. Make clipped values inspectable. Store explicit overrides only. When changing instrument preserve compatible keys, park orphaned expressions and preview the change.

Implement these definitions using standard UGens. All voices are one-shots with a short attack, finite lifetime, envelope completion freeing the synth, stereo Pan2 and OffsetOut. Dur is total envelope duration in seconds. Bound filter frequency below 0.45 times actual sample rate. Avoid DC and uncontrolled feedback.

| Key | Implementation | Controls |
|---|---|---|
| sine | SinOsc with percussive envelope | freq, amp, dur, pan |
| pulse | Pulse through RLPF at fixed rq 0.4 | Common four plus cutoff and width |
| noise | WhiteNoise through BPF with rq 0.3 | Common four, freq is centre |
| master | In stereo, LeakDC, smoothed gain, Limiter, Out | Internal inBus 16, out 0, gain 0.5, ceiling 0.9 |

Start with a 5 ms limiter duration. Measure and document output latency including limiter and device buffering. Keep visual offset configurable. For custom instruments import a trusted compiled file plus manifest from the instrument manager. Validate paths, unique keys, ranges, file size and definition names. During build tests compare control names and defaults against SynthDesc generated from each definition. Require out and self-freeing behaviour. Changes to the registry take effect only while stopped. Missing definitions leave their trees intact and affected roots parked with a repair action.

### 8.1. Audio acceptance details

Use exact keys totems_sine_v1, totems_pulse_v1, totems_noise_v1 and totems_master_v1 as server definition names, with lower-case chooser keys as in §8. Reuse the four shared manifest tuples verbatim. For all voices set attack to min(0.005, dur / 4), release to dur minus attack, peak to 1 and curve to −4. Use doneAction 2 on the amplitude envelope. Multiply the source by amp and envelope before equal-power panning. Noise is intentionally stochastic. Determinism applies to control events, never to noise samples. Master uses out 0, inBus 16, starts at gain 0.5 and smooths gain over 10 ms. Make the internal master unavailable in the chooser. Validate the manifest control names, not custom DSP safety, and trust only instruments imported explicitly.

Test a known OSC timestamp by converting Unix second 1,700,000,000.25 to NTP seconds 3,908,988,800 and fraction 1,073,741,824. Use the integer timetag 1 only for immediate control bundles. For integration tests run the same OSC encoder into an NRT score file with relative timetags, load definitions before events, send a final timed command after the tails, and render at 48 kHz stereo float WAV. The real-time test separately verifies TCP delivery and cancellation. NRT alone cannot pass that gate.

## 9. Persistence and recovery

Save UTF-8 JSON with .totems extension through QSaveFile. Schema 1 contains project UUID, seed as a decimal string, tempo, subdivision, ordered roots, node records keyed by UUID, instrument requirements, edit permissions and view state. Store all top-level pieces, including loose atoms, as root records. Each root record holds node ID, x, y and armed intent. View holds zoom, pan, z-order and collapsed IDs. Node records encode form operator, ordered children, atom payload or target UUID as applicable. Encode numeric lexemes as strings. Persist draft holes and parked parts. Include a last-valid backup for incomplete roots and identify it in recovery UI. Do not persist sockets, server IDs, pending bundles, playback position or an active transport.

Validate before replacing the current document. Enforce 16 MiB input, size/depth limits, unique IDs, one parent, no orphan ownership, valid references and finite coordinates. Allow dangling edit targets as diagnosed inactive leaves. Reject newer schemas without rewriting. Autosave to app data every 15 seconds when dirty, rotating three generations. Offer recovery on next launch. Reopen stopped, automatic mutation frozen until explicitly enabled. Preserve the saved arm selection. No project open may launch supplied code or sound automatically.

### 9.1. Schema 1 field contract

Use these exact top-level keys. schema is integer 1. projectId is a UUID, seed is an unsigned decimal string, bpm and tpb use §6 ranges. roots is an ordered array of records with id, x, y and armed. nodes is a UUID-keyed dictionary. instruments is an array of records with key and def. allowEdits is a boolean. view contains zoom in [0.25,4], panX, panY, zOrder (all root IDs back to front) and collapsed (form IDs). recovery is null or the last acknowledged whole document with recovery set to null. Write recovery only when a draft differs from the playing structure. All UUIDs are lowercase canonical strings with hyphens. Pan is in screen pixels. Screen position equals world position times zoom plus pan.

Every node record has tag, value and children. Value is a string and children is an ordered array of owned UUIDs. Empty children are written as []. Use these node tags.

| Tag | Value | Owned children |
|---|---|---|
| form | Operator | Ordered operands. For Let or Lambda the first operand is a Bindings or Params group. For Play the first operand is an Instrument. |
| bindings, params | Empty string | Binding nodes or declaration leaves respectively |
| binding | Empty string | Declaration then initialiser |
| control | Key without colon | One expression |
| declaration, reference, instrument | Spelling | None |
| number, boolean | Literal spelling | None |
| target | Target UUID | None |
| hole | Expected role | None |

Built-in variables use reference. Re-resolve bindings after load. Reject structural corruption before opening. Incomplete semantically invalid drafts can open safely. If a held transaction has recovery data, reopen stopped with affected roots muted and offer Restore or Repair. Never arm the stale backup automatically. Apply the 16,384-node limit separately to draft and recovery. Reject duplicate JSON keys before map conversion. Ignore unknown display metadata only. Never overwrite the source file on load failure.

## 10. Required tests

| Test | Pass condition |
|---|---|
| Parser and renderer | Fixture round trip preserves semantics. Every point sampled at child centres resolves to that child at 0.5×, 1× and 2×. No clipped glyphs at 150% text. |
| Rhythm transfer | Example A fires at 0,4,8. Move before sealing 9. Next hits are 9,12,15. Undo before 16 yields 16,20. Same Play UUID throughout. |
| Incomplete edits | Remove a required control value. Last valid version continues with badge. Repair changes once. Park silences even while invalid. |
| Scope | Move a bound reference across shadowing scopes. Rebind is required. Rejected moves leave the original intact. |
| Evaluation | Example B tick 2 matches §4. Negative wrapped indices, short-circuit division guard, map purity and budget overflow are covered. |
| Time | Fake clock runs one million ticks at 137 BPM and 7 tpb with less than 1 µs cumulative error. Test tempo changes, stalled UI, skipped tick and wall-clock jump. |
| Mutation | §7 trace passes, same-target conflicts resolve deterministically, protected drag wins, freeze and undo restore exact identities. |
| OSC | Split headers, coalesced frames, malformed sizes, failed definition load, mismatched sync, scheduled bundle and disconnect all have regression cases. |
| Real server | Boot child, load definitions, start each voice, observe end, assert group order and no leaks. Capture a non-real-time SC render of isolated test sounds and check finite nonzero stereo output, bounded peak and silence after tails. |
| Stop | Queue a future event, stop before onset, wait past it and verify no node starts. Kill child mid-play and verify silent recovery. |
| Persistence | Save/reopen with collapsed forms, holes, detached pieces, fixed seed and auto edits. Simulation trace matches after restoring the same starting state. |
| Accessibility | Complete the first gesture, undo, create, edit, park and panic using keyboard alone and again using single clicks without drags. |

Run a ten-minute interactive soak at 120 BPM, 8 tpb, 16 armed roots, 2,000 visible nodes and 32 or fewer concurrent voices. Continuously pan, zoom and move subtrees. Record hardware, OS, audio settings, median and p99 frame and dispatch times, late events, memory and leaked voices. Target p99 frame below 33 ms and no missed deadlines on the reference system. Report measurements honestly. Simulation cannot establish audible output or hardware latency.

### 10.1. Machine-readable acceptance kit

Keep acceptance/ beside this spec. Implement the headless target totems_trace. Run it with a single argument giving the path to acceptance/cases.json. Read each fixture relative to that JSON file. The JSON file is an array of case records. lastTickInclusive is inclusive. Resolve paths as zero-based child indices starting at the Run form with path []. For label maps resolve paths to UUIDs once before evaluation. Before each numbered seal run any commands for that tick in file order. Move appends the source as the last child of the destination, resolving both before removing anything. Undo uses ordinary history. Freeze holds the current order and cancels incoming proposals. Start simulation armed with auto edits enabled and unfrozen, seed 0, 120 BPM and 4 tpb. Use the same production transaction engine and evaluator. Output one JSON object to stdout mapping each case ID to an array of [tick, selectedControlValue] pairs in event order, numbers before float32 conversion. Send diagnostics to stderr. Fail on unknown cases or invalid paths. The evaluator must never read the separate expected-traces file. Run python3 acceptance/check.py PATH_TO_TOTEMS_TRACE from the repository root. Compare scalars with absolute tolerance 1e-8 and require exact event count, order, tick and case set. Register with CTest where Python 3 is available. Keep independent native core tests mandatory.

## 11. Completion criteria

The delivered app opens Example A and can reach audible playback using an installed scsynth and bundled definitions. A performer can build Example B entirely from the chooser, tear off its cutoff expression, reuse it elsewhere, save and reopen. Include a third project demonstrating Rotate with Freeze and undo. Provide an illustrated or screenshot-based quick start, exact platform build commands, instrument authoring instructions, troubleshooting for missing devices and a verification matrix. Clearly distinguish verified and pending checks. No mandatory terminal interaction during performance.

## 12. Suggested repository and delivery order

| Target or path | Responsibility |
|---|---|
| src/core · totems_core | IDs, forest, fixtures, validation, evaluator, deterministic RNG, mutation |
| src/runtime · totems_runtime | Fake and real clocks, transactions, event admission and traces |
| src/sc · totems_sc | Child lifecycle, registry, OSC codec and connection |
| src/ui · Totems | Canvas, layout, commands, accessibility, history, project I/O |
| synthdefs/ and examples/ | Sources, manifests, generated resources and three projects |
| tests/ | Unit, offscreen UI, fake server, integration and soak harnesses |

1. Build the headless core and fixture runner. Print deterministic JSON event traces for a supplied tick count. Pass Examples A and B.
2. Build the canvas and direct editing in stopped mode. Confirm nested layout, hit testing, keyboard equivalence and project round trips.
3. Connect simulation, snapshot publication, flashes and history. Pass the first gesture test through actual UI commands.
4. Compile and package SynthDefs. Add real server transport, stop and recovery. Test with scsynth and report the audio environment.
5. Add bounded structural evolution and target picking. Run conflict, timing and persistence tests again.
6. Complete accessibility, packaging and soak tests. Check a clean build and document remaining limitations.

Provide CMake presets named dev and release. Support the following commands from repository root, with Qt discoverable through CMAKE_PREFIX_PATH.

~~~sh
cmake --preset dev
cmake --build --preset dev
ctest --preset dev --output-on-failure
cmake --build --preset dev --target build_synthdefs
ctest --preset dev -L integration --output-on-failure
~~~

Label real-server cases integration and mark unavailable prerequisites as explicit skips. A release verification job must require them. Document third-party licences and keep SuperCollider installation separate from the application package unless distribution arrangements are explicitly settled.

## 13. Claude Code handover

Read CLAUDE.md on entry if supplied. If only this file is available, create the three example fixtures from the Scheme listings above. For the fourth check freeze Example C before sealing tick 2 and expect cutoff values 400, 900, 900, 900. For the unmodified C expect 400, 900, 1800, 400. For A test ticks 0 through 20 using §10. For B test ticks 0 through 10 and compare frequency. Generate the equivalent acceptance files if missing. Never change the expected values to accommodate the implementation.

At each slice record build commands and observed results in BUILDING.md and mark completed, failed and unrun checks separately. On resuming, inspect actual source and tests before relying on previous notes. Continue toward §11 even if an unavailable hardware check must remain pending. Retain the totem interface and real SuperCollider path throughout. Do not substitute a different language, web UI or synthesiser backend.

## References

- [Dave Griffiths, Scheme Bricks performance, Make Art](https://archive.bleu255.com/makeart/chmod+x/?page=dave_griffiths&lang=en)
- [McLean, Griffiths, Collins and Wiggins, Visualisation of Live Code](https://slab.org/2010/05/29/visualisation-of-live-code/)
- [Fluxus manual, sequencing and clock operations](https://www.pawfal.org/dave/files/fluxus-documentation.pdf)
- [SuperCollider server architecture and OSC framing](https://doc.sccode.org/Reference/Server-Architecture.html)
- [SuperCollider server command reference](https://doc.sccode.org/Reference/Server-Command-Reference.html)
- [SuperCollider timing and latency](https://doc.sccode.org/Guides/ServerTiming.html)
- [SynthDef compilation and persistence](https://doc.sccode.org/Classes/SynthDef.html)
