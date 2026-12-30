# Building Totems

Status on 2026-12-29: every slice in §12 of the spec is built. Remaining work is on platforms and hardware that were not available. See [Verification](#verification).

## What you need

| | Used here | Needed for |
|---|---|---|
| CMake 3.25+, Ninja, C++20 compiler | Apple clang 21 | everything |
| Qt 6.5+ | 6.8.3 | everything; the headless preset uses only Core and Test |
| Python 3 | 3.9.6 | the acceptance check |
| SuperCollider | 3.14.1 | sound, integration tests, rebuilding SynthDefs |

The compiled SynthDefs are included, so building does not need sclang.

## Build and run

`build.sh` looks for Qt in `~/Qt` and for ctest beside cmake, then builds and runs the unit tests:

~~~sh
./build.sh dev
~~~

~~~sh
open build/dev/Totems.app
~~~

The commands from the spec, with Qt named explicitly:

~~~sh
export CMAKE_PREFIX_PATH=~/Qt/6.8.3
cmake --preset dev
cmake --build --preset dev
ctest --preset dev --output-on-failure
cmake --build --preset dev --target build_synthdefs
ctest --preset dev -L integration --output-on-failure
~~~

On this Mac ctest is not on the PATH. It is in `~/.local/opt/cmake/CMake.app/Contents/bin`.

`TOTEMS_TEST_DEVICE` names the output the sound tests use, for example `"BlackHole 2ch"`, which keeps them silent. Unset, they play quietly through the default output.

| Preset | Difference |
|---|---|
| dev | Integration tests skip, and say so, when scsynth is missing |
| release | Optimised. Missing scsynth or SynthDefs fail the integration tests |
| headless | Core, runtime and `totems_trace` only. No GUI |

The soak runs for ten minutes in a visible window and is left out of the presets:

~~~sh
build/dev/tests/soak 600
~~~

To make a Mac app that runs without Qt installed:

~~~sh
cmake --build --preset release --target package_app
~~~

## Where things are

| Path | Contents |
|---|---|
| `src/core` | Totems as data: operators, parser, validation, evaluator, edits, project files |
| `src/runtime` | Clock, engine, session with history, scheduler, `totems_trace` |
| `src/sc` | OSC, server handshake, the scsynth child process |
| `src/ui` | Layout, canvas, chooser, accessibility, window |
| `synthdefs` | Source, manifests and compiled instruments |
| `examples` | Six projects, written by the `make_examples` target |
| `tests` | Unit, offscreen UI, integration and soak |

An edit goes to the session's draft, is validated on a worker, and is sent to the engine as one message. The engine applies it between ticks. Simulation follows the same path and changes only the last step, where notes would go to scsynth.

## Decisions the spec left open

- A slow drift between the system clock and the steady clock moves the OSC timetag by at most 0.1 ms per tick. A jump over 50 ms, or a stall over 2 s, stops playback.
- Automatic edits appear when they are heard. Starting a gesture first brings the canvas up to date.
- A control's value sits beside its name when it is one word, and below when it is a block.
- scsynth is started with `-R 0` where supported, so it is not advertised on the network.
- scsynth 3.14.1 crashes on exit if notes are still sounding. Totems frees them and waits for the reply before asking it to quit.
- Saving during an edit stores the last playable version too, but only if the edit leaves a `run` unable to play.
- An imported instrument's file cannot prove that its voices end. One that outlives its declared lifetime is freed and named in the log.
- Qt 6.8 asks for Apple's AGL framework, which the macOS 26 SDK lacks. `cmake/gui.cmake` drops it from the link. The Qt installation is not changed.
- `acid`, `kick`, `clap`, `hat` and `pad` are supplied beside the three sounds §8 requires. They load from their manifests like any instrument, so the core still knows only the original three.
- Blocks have light and dark edges, and each totem a solid side. §2 rules out decorative shadows; the owner asked for these. **View, Flat Blocks** gives the §2 look, pixel for pixel. Neither changes block sizes. In six 10-second soaks (three each way, `TOTEMS_FLAT=1` for flat) the difference was within the noise: median paint 13.7 to 14.7 ms carved, 13.0 to 16.3 ms flat.
- A sounding `play` stands out from its place by 2 to 11 world pixels, by the square root of `:amp`, and falls back in 180 ms. The item a list is on stands 4 out. Only the drawing moves: layout, hit testing and drop targets stay put, and a totem being edited by hand keeps still. **Flat Blocks** and **Reduced Motion** both turn it off.
- While playing, only the parts that change are repainted (`test_ui` compares the screen with a whole repaint). More than 16 scattered parts are gathered into larger areas, because clipping to dozens cost more than a whole repaint.
- Handling has weight: a carried piece stands 9 world pixels up, neighbours part by 10 at an insertion line, and a dropped piece falls, lands and gives slightly in 240 ms while the old gap closes. §2 freezes the source geometry during a drag, so all of this is only drawn: `layoutOf`, which aiming uses, never changes, and the source gap stays open until release.
- Numbers with a range are drawn as bars in a recess, longer and thicker by value. Block sizes are unchanged. **Flat Blocks** restores the plain fill and turns the handling off; **Reduced Motion** turns off the handling only.
- Three 8-second soaks each way: median paint 11.1 to 16.1 ms with all of this, 10.3 to 11.8 ms flat. The 33 ms p99 frame interval was missed by all but one flat run.
- The canvas is a landscape: §2 asks for near-black #090909 without decoration, and the owner asked for this. The sky keeps that colour, every other tone is solid and darker than the blocks, and **Flat Blocks** gives the plain canvas. The ground is worked out from where armed totems stand and is not saved. Median paint in three 8-second soaks was 13.9 to 18.0 ms, and 7.0 to 16.2 ms flat. Arming moves nothing; **Stand on Level Ground** (G) does, as one undoable edit.
- The carved look is the default, which the owner asked for. It sets aside most of §2: its colours for each kind of block, its near-black canvas, and its rule against shadows and decoration. **View, Carved Totems** turns it off, and **Flat Blocks** still gives the §2 look, pixel for pixel. It lives in `src/ui/carved.cpp`.
  - Panels are painted by operation category (`Canvas::panelOf`), where §2 has orange and brown by depth. List ridges are painted right across except for their ends. The `run` body, faces and ridge ends stay bare. Numbers, names, sounds and controls start from the §2 colours but are brighter and differ in lightness as well as hue; `test_ui` checks at least 1.5:1 between neighbours.
  - The hour moves in every frame by `Canvas::sail`: at most 0.012 of the way from dawn to night per beat, easing in and out, at the tempo of the current tick or the project's when stopped. A late frame does not make it leap. The sun and moon are drawn at that hour in every frame, the shadows whenever they have moved by 0.4 pixels, and the sky and land whenever a colour has moved by two levels of 255. A shadow is its totem sheared, so `castShadows` works out each row's ends directly. Filling the outlines instead took 24 ms a frame against 6.
  - Drawing every totem in a new light in one go held up the main thread: on a busy Mac it caused frames of up to 636 ms and up to 16 late server messages in 8 seconds. So that picture is made in 10 strips between frames and shown when it is done (`Canvas::dawnStep`). `test_ui` checks that both ways give the same picture. While the view moves, no picture is kept.
  - Aiming, dragging and layout are the same in every look. Ridges and faces stick out past the edge of a totem and cannot be clicked there.
  - Only the totems at rest are kept as a picture. The sky, sun, land and shadows behind them are drawn live. A note draws only the ridges, faces and steps it changes over that. Clipping a full repaint to those rows was tried and took twice as long.
  - Release build, 8-second soaks of the large scene. View still (`TOTEMS_STILL=1`): median paint 4.1 ms carved and 4.0 ms with blocks, p99 frame interval 31.5 and 24.1 ms. View panning, zooming and dragging throughout: median paint 24.7 and 11.7 ms, p99 frame interval 75.6 and 35.7 ms, so the 33 ms target is missed while the view moves. No ticks or notes were lost in any of them. With the paint added: 5.2 ms and 36.3 ms still, 27.9 ms and 112.8 ms moving, on a busier machine.
  - Projects may have `origin` and `wear` in `view`. Both are only for looks, are left out when empty, and are passed over if unknown.
- Totems interact, which the owner asked for and the spec does not have. These depart from it:
  - Eight operators beyond §5: `heard`, `since`, `below`, `share`, `wake`, `park`, `trade`, `handover`. They are not reserved words, so older projects that use them as names still load.
  - `handover` lands up to 1024 ticks after it is asked for. The spec applies an edit at the next tick. The engine holds it, and each report lists what is on its way, so the drawing keeps time with the sound. Freezing drops it. It is checked when it lands, like any other edit.
  - `rotate` and `swap` may name a piece in another totem. The spec keeps them inside one `run`.
  - A name may come from another totem. The value is worked out once per tick, when first asked for. A change that affects several totems is published to all of them together, or held for all.
  - `heard` and `since` always speak of the tick before, so evaluation order never shows. `below` speaks of the present tick, because a base is always evaluated before what stands on it.
  - Projects have an optional `on` for each root. The schema number is still 1. Versions of Totems from before this ignore `on`, and refuse a project that uses the new operators.
  - A pole's place on the canvas follows its base. This is not an edit and adds nothing to Undo.
- An edit made while another is on its way to the engine was dropped from the draft if the first had to be redone after an automatic edit. Both are now redone (`Session::handle`).
- `acidDemoWithSound` can fail on a busy machine. In Low Power Mode with a load average of 6 to 10, 3 of 5 runs with the moving blocks had late messages at the server, and 0 of 4 flat ones. At a load of 1.7 to 3.5, all of 5 and 5 passed, with messages sent at least 59 ms ahead of 60 either way. The test now prints that lead. Whether the movement matters on a loaded machine is not settled; **Flat Blocks** turns it off.
- The interface adds to §2 without changing its colours or block sizes, except that an empty body is one full row, labelled `+ add`. One click fills an empty place; §3 asks for a double click, which also works.

## Verification

Everything below was run on 2026-12-29 on one computer: MacBook Air M1, 16 GB, macOS 26.4.1, Qt 6.8.3, SuperCollider 3.14.1, output to BlackHole 2ch at 48 kHz.

### Passed

| Requirement (§10, §11) | How it was checked |
|---|---|
| Acceptance traces | `acceptance/check.py`: all four pass. The files in `acceptance/` are unchanged |
| Parser and renderer | `test_core`; `test_ui` checks hit testing at 0.5×, 1× and 2×, and text fit at 100% and 150% |
| Rhythm transfer | `test_runtime` for exact ticks. `test_ui` in the real window by drag, by keyboard and by single clicks. `test_sound_ui` with scsynth, by drag |
| Incomplete edits, scope, evaluation | `test_core`, `test_runtime`, `test_ui` |
| Time | `test_runtime`: a million ticks, tempo changes, stalls, clock jumps |
| Mutation | `test_runtime`; `test_ui` for freeze and undo |
| OSC | `test_osc`, against byte fixtures and a fake server |
| Real server, Stop | `test_integration`: each voice, no leaks, Stop before onset, killed server, Panic, offline render |
| Persistence, crash recovery | `test_runtime`, `test_ui` |
| Accessibility | `test_ui`: the tree, values, errors and actions, keyboard only, single clicks |
| Example B from the chooser, tear off, reuse, save, reopen | `test_ui` |
| An added instrument | The example in `docs/instruments.md`, compiled and played by `test_sound_ui` with `TOTEMS_TEST_INSTRUMENT` set to its manifest |
| Clean build | dev, from an empty folder. release and headless built and passed their tests earlier the same day |
| Packaged app | Starts with no use of the Qt folder, starts scsynth, and closes it when terminated |
| Acid demo | `test_ui`: the pattern itself. `test_sound_ui`: the first thirteen bars through scsynth, every part heard by the server, none late or dropped. `render` (`build/dev/tests/render PROJECT TICKS OUT.wav [ROOT]`) for levels and tuning |
| Film | `film` (`build/release/tests/film PROJECT TICKS 'COMMAND'`): plays through the app on a clock that waits for every frame, and pipes 1080p frames at 60 a second to a command such as ffmpeg. Cuts between 79% and the whole piece at every section; the settings are at the top of `film.cpp`. Sound comes from `render`; set `TOTEMS_LIVE=1` for both to have live edits |
| Electropop song | `test_ui` (`electropopPlays`): all 1,152 ticks without a diagnostic, with edits frozen and live. Checks the chords, the tune's first notes, the walking bass, which parts are in each section, the metal passage beat by beat, the eight trades and the guest. `render` played it through scsynth offline for levels: no samples at the limiter. Balanced by measurement and a spectrogram, not yet by ear |
| Arpeggios in phase | `test_ui` (`arpeggiosGoOutOfPhase`): all 1,024 ticks without a diagnostic, with edits frozen and live. Checks every note of both mallets against the pattern and the phase, the clappers, the arpeggio and bass on each chord, the growing line, the eight trades and the guest. `render` played it through scsynth offline for levels. Balanced by measurement, not yet by ear |
| Totems together | `test_between`: listening in either order, shared names, circles and clashes, waking, trading, a trade that meets an edit on its way, poles, saving. `test_ui`: building poles by hand, picking in other totems, the lit roots and flying lists, a handover that lands at the tick the sound changes, the demo's guest. Every note of the acid demo was compared with the version before: only the 303's loudness and the added splash differ |
| Moving around | `test_ui`: zoom buttons, fit, the map, dragging the canvas |
| Interface aids | `test_ui`: values, steps, hover hints, `+ add`, buttons beside the selection, places lit during a drag, top bar at 960 × 600 |

### Soak

These figures are from **before** the interface was made more visual on 2026-12-29. The ten-minute run has not been repeated since. See *Drawing speed after the visual changes* below.

Ten minutes with scsynth, 120 BPM, 8 ticks per beat, 16 armed roots, about 2,080 visible nodes, with continuous pan, zoom, subtree moves and undo.

~~~text
scsynth, 600 s, cocoa, screen 60 Hz x2
load average 9.9 on 8 cores
nodes 2144, visible at start 2080, armed roots 16, subtree moves 916 of 916 drags, each then undone
frames 36628   input and paint: median 10.01 ms, p99 16.68 ms, max 30.89 ms
paint alone: median 8.07 ms, p99 14.75 ms   frame interval: median 16.10 ms, p99 27.56 ms, max 70.68 ms
ticks 9600, dispatch: median 0.064 ms, p99 0.136 ms, max 1.800 ms, least lead 53.3 ms of 60
ticks omitted 0, notes dropped 0, server late messages 0, peak voices 10, voices after stop 0
memory MB: 150 169 174 164 164 164 164 164 164 164 164 164 164 164 164 164 164 164 164 164 164 164 164 164 164 162 162 162 161 161 162 162 162 162 162 162 163 162 162 162 163
PASSED
~~~

- The screen was locked while this ran, so frame times cover input and painting but not the display itself.
- The computer was busy: `coreaudiod` was using about 3.5 cores, and Low Power Mode was on.
- An earlier run failed, with a 121 ms p99 frame and 87 skipped ticks. Two things have changed since. Totems now asks macOS not to throttle it while playing, and the harness was corrected. Throttling is the likely cause but was not proven.

### Drawing speed after the visual changes

Runs of 25 seconds of the same soak, old and new sources built alike and run one after the other. Low Power Mode was on, the screen was awake and other programs were running. The new version came first in the pair.

| | Input and paint, median | p99 | Frame interval p99 |
|---|---|---|---|
| New | 15.1 ms | 27.4 ms | 45.4 ms |
| Old | 16.2 ms | 29.5 ms | 49.2 ms |

- **Both miss the 33 ms p99 frame target** in these conditions. Results varied by about a third between runs, so treat the two as level.
- No ticks were omitted in any run. One earlier 25-second run of the new version reported 2 late messages at the server; the later ones reported none.
- The map and zoom buttons came later and add about 1 ms to a median frame (14-second runs with and without them, `TOTEMS_SOAK_BARE=1` hides them). With Chrome also busy, a 25-second run had a 66.5 ms p99 interval and 1 late message at the server.
- To settle it, run `build/dev/tests/soak 600` with other programs closed and Low Power Mode off.

### Not verified

| Check | Why |
|---|---|
| Sound by ear through speakers | Tests used a silent virtual output. The offline render shows correct levels, finite samples and silent tails |
| Output latency | Needs a loopback measurement. Known parts are 60 ms of lookahead and a 5 ms limiter window, plus the device's buffers |
| VoiceOver | The accessible tree is tested, but not with a real screen reader |
| File dialogs, instrument import dialog, trackpad pinch | Not automated. The code behind saving, opening and instrument loading is tested |
| Unplugging the output device while playing | Not tried. A killed server is tested |
| Intel Mac, macOS 13 | Not available |
| Windows 11 with MSVC, Linux | Not available, never compiled there |
| Notarised distribution | The packaged app is signed only for the Mac that built it |

### Known limitations

- If Totems is killed outright or crashes, its scsynth keeps running silently until you end it. Normal quitting and termination close it.
- The first zoomed-out view of a very large project can show small text; 0.1× is the smallest zoom.
