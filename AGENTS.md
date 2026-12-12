# AGENTS.md

Cryo Studio models refrigeration cycles and CAD-based thermal systems. The web app (Vite, React, TypeScript) and native app (C++20, Vulkan, ImGui) ship independently. Keep this file and its counterpart identical below the first heading.

## How to work

- Start from the requested outcome and the current checkout. Read the relevant code, tests, and current plan or handoff. Check the actual branch and evidence; a handoff's open status or instruction can be stale.
- Within an assigned task, proceed without asking again for ordinary reversible steps: read and fetch, make focused local edits (including docs and tests), create local branches or commits, build, test, and fix review findings. Use the current plan as technical context, not a second approval system. Don't wait for an answer on one blocked decision if independent work can continue.
- Ask once, with a recommendation, when a real decision changes scope, the public contract, solver result semantics or validation thresholds, or risks another person's work. External or irreversible actions still need authorization: pushing unapproved refs, rewriting shared history, deleting branches, merging to protected destinations, publishing releases, or dispatching CI. If the owner has already authorized the named action and destination, don't ask again unless material facts changed. Repo guidance does not override tool permissions or higher-level rules.
- Preserve uncommitted work. Don't kill processes by name, force-close someone else's app/solve, or reset a dirty tree to unblock a build. Use a separate output directory or close only a process you started and can identify. Escalate only the actual blocker.
- For solver or public-contract changes, do independent/adversarial review where the risk warrants it and before claiming a numerical gate is closed. Review and fix in the assigned scope without an approval loop. Read-only planning and docs-only changes don't inherit a solver test battery; check links, file consistency, and any documentation tests that read changed content. A milestone-specific acceptance test still applies when claiming that milestone.
- Report the commit or working state, tests actually run, what changed and the next blocker, if any. Distinguish local measurements from other sessions' reports. Don't mark a gate passed without evidence. Use a short handoff with the exact SHA, what's done, what's in flight, and the first next step. See `docs/PLAN-v2.md`, the current `docs/PLAN-En-kickoff.md`, and relevant status/evidence files.

## Build and test

- Web: use existing dependencies or `npm ci`, not `npm install`. Use `npm run dev` for Vite, `npx vitest run <filter>` for targeted tests, and `npm run gates:web` for the full typecheck, lint, test and golden battery. A targeted Vitest run doesn't typecheck. CI-only checks are documented in `.github/workflows/ci.yml`.
- Native: from `native/`, inspect `CMakePresets.json` and use the preset and toolchain for this host. On the Vegas Windows host, start with `dev-w64devkit-full` if you need CoolProp; put w64devkit's bin on the PATH inherited by CMake and Ninja. On the Spark, use its documented Linux preset. A fresh clone with CoolProp enabled needs the `native/third_party/CoolProp` submodule.
- Native gate pattern: `cmake --preset <preset>`, `cmake --build build/<preset>`, then `ctest --test-dir build/<preset> --output-on-failure`. Narrow by `-R` or label while iterating. Use the built app's `--run-plate`, `--plate-async`, `--dump-plate-json`, and `--check-*` for headless checks; use the real window for claims about interactive behavior.
- Run relevant build and tests locally before pushing solver changes. Run the native GPU gates locally for changes to shaders or the Vulkan conduction backend; on Windows use `scripts/native/run-gpu-gates.ps1`. Keep CI manual; don't add automatic triggers or dispatch a workflow without authorization. Do not claim an unavailable hardware gate passed.
- A release is separate from a successful build: verify the packaged executable and required platform/GPU gates. Do not publish just because a package exists.

## Contracts worth protecting

- Native continues to read v5 web-authored design files and preserve unknown keys when saving. No web-first, twin-feature, or byte-for-byte cross-engine mandate. Existing automated parity checks still run; do not weaken or extend them incidentally.
- Determinism is per engine. An absent opt-in field must leave existing output byte-identical; emit new optional results only for opted-in paths, and omit absent keys. Keep canonical JSON and warning registries intact. Warning text can be part of a web golden. Intentional output changes need the applicable engine-version bump and golden regeneration; do not change pins, tolerances, or expected output simply to make a failure pass. Keep validation additions additive within an epic unless an explicitly approved change calls for replacement.
- Preserve deterministic reductions, disabled FP contraction, and existing per-device GPU determinism and CPU/GPU tolerance checks. Conduction owns per-context Vulkan dispatch; do not load process-global volk tables from that lane.
- SI only in engines and stores; convert at the presentation boundary. Put correlations and solver logic in solver code, not UI. Preserve append-only unit contracts where documented. In Markdown, use LaTeX in code spans for nontrivial mathematics.
- Keep evidence proportional to the change: a numerical self-test does not validate a physical model, and a headless test does not verify the window.

## Where to look

- Architecture: `ARCHITECTURE.md`, `docs/ARCHITECTURE-v2.md`.
- Web engine and store: `src/engine/`, `src/store/appStore.ts`. Web goldens: `validation/golden/`; measured-data validation: `docs/validation.md`.
- Native: `native/apps/cryostudio/`, `native/libs/{core,app,conduction,plate,cycle}/`. The native app's `plate_cli_json` owns whole-result canonical output; keep it out of `cryo_core`.
- Licensing and distribution: `docs/legal/license-posture.md` and the current release instructions. Do not infer that this repository or any build is public from its source-license posture.
