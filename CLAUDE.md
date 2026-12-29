# Totems · Claude Code project instructions

Implement the desktop instrument described in Totems-Claude-Spec.md. Read the complete spec first. Its numbered sections define the product contract. The files in acceptance/ are fixed regression inputs and expectations. Preserve them.

## Working sequence

1. Inspect the repository, working tree and available C++, CMake, Qt and SuperCollider tools. Preserve unrelated work. Start implementation in this session.
2. Follow §12 in order. Write and run tests with each slice. Track progress in BUILDING.md with the actual commands, results, next incomplete slice and known limitations. Continue after each milestone.
3. Keep the headless core independent of GUI and server availability. Simulation must use production semantics. The playable build uses real scsynth and compiled SynthDefs.
4. Use the three .scm files as parser fixtures only. The performer edits nested coloured totems directly. Verify the first gesture in §1 from the GUI as well as the headless harness.
5. Build totems_trace and run the supplied acceptance/check.py as specified in §10.1. Read expected.json only in the test harness. Never hardcode event traces. Verify failure paths, not just happy paths.
6. When a platform or device is unavailable, continue all independent work. Record what was actually verified and the remaining platform checks. Do not claim simulation verifies sound.
7. Finish with a runnable build where supported, example projects, performer guide and a verification matrix. Report exact launch commands and any remaining failures.

For resumption, read BUILDING.md and inspect the current code and tests. Re-run the most relevant check and continue from the first incomplete requirement. Keep the product scope and language stable.
