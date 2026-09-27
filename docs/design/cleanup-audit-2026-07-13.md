# Cleanup audit & execution plan — 2026-07-13

Post-#9/#10 audit of "the rest of the repo" (web engine, native engine libs, native
Vulkan renderer + workshop libs, un-split web UI, validation-gate logic). Produced by a
staged multi-agent review (~30 Opus agents, two waves), every significant finding
adversarially verified. This doc turns the findings into PR-sized work packages, each with a
designated subagent brief.

> **Historical snapshot.** This audit records the 2026-07-13 backlog and its original `todo`
> labels; it is not the current execution roadmap. Use the later epic status records and release
> notes for current delivery state.

**Overall health:** disciplined codebase — mirror parity holds, determinism respected, almost
no code-smell markers. Findings are a handful of real bugs plus a well-bounded cleanup backlog.

## How to use this doc

- Each work package (WP) is one PR. The **Subagent brief** block is a ready-to-run prompt
  (Opus). Launch pattern that worked for WP0: subagent works in `~/cryobench` on a dedicated
  `fix/…` branch, makes the change (+ native mirror where required), adds tests, runs the full
  gate battery, commits to the branch, and reports the diff — **no push, no PR, `main`
  untouched**. A human reviews the branch and opens the PR.
- **Parity legend:** `none` = native-only or pure refactor · `needs-mirror` = web+native (or
  .tsx/.cpp) twin edited identically, output byte-identical · `needs-version-bump` = changes
  gated numeric output → engine-version bump + golden regen.
- Gate battery (from CLAUDE.md): web `npm test` / `npx tsc -b` / `npm run lint` /
  `npm run goldens:check` / `npm run goldens:modules:check`; native (from `native/`, toolchain
  PATH exported) `cmake --preset dev-w64devkit-full` / `ninja -C build/dev-w64devkit-full` /
  `ctest --test-dir build/dev-w64devkit-full --output-on-failure -E gpu`.

## Work packages

| WP | Title | Priority | Risk | Parity | Subagent | Status |
|----|-------|----------|------|--------|----------|--------|
| 0 | E1 isolated-solid reconciliation | P0 | — | version-bump | `e1-fixer` | ✅ done — `fix/e1-isolated-solid-reconciliation` |
| 1 | Harden the parity/validation harness | P0 | med | needs-mirror | `parity-harness-fixer` | todo |
| 2 | Geodesic Dijkstra heap overflow | P1 | med | needs-mirror | `geodesic-heap-fixer` | todo |
| 3 | `graph_io` patchGraph use-after-free | P1 | low | none | `graphio-uaf-fixer` | todo |
| 4 | Misc correctness hardening (5 small bugs) | P1 | low | mixed | `small-bugs-fixer` | todo |
| 5 | E1 solve hot-loop hoists | P2 | med | needs-mirror | `e1-hotloop-hoist` | todo |
| 6 | Native renderer perf + extraction | P2 | low | none | `renderer-perf-refactor` | todo |
| 7 | Web UI render-hot-path perf | P3 | low | none | `web-ui-perf` | todo |
| 8 | Dead-code & nits sweep | P3 | low | mixed | `deadcode-nits-sweep` | todo |

**Recommended order:** WP1 first (a trustworthy safety net before any numeric-touching cleanup)
→ WP2/WP3/WP4 (independent bug fixes, can run in parallel worktrees) → WP5 (careful,
byte-identical) → WP6/WP7/WP8 (low-risk, parallelizable). WP3, WP6, WP7 touch disjoint files and
are safe to parallelize; WP1, WP2, WP5 touch engine/parity and should be sequenced + reviewed.

---

## WP0 — E1 isolated-solid reconciliation ✅ DONE

The E1 (coupled-channels) success path skipped the `excludedSolidCells` reconciliation +
`NO_CONVERGENCE` warning that E0/flooded perform, so a detached solid island silently overstated
`totalPower`/`Qin`, understated `Rjc`, skewed the energy balance, and dropped the `ISOLATED_SOLID`
warning. Shared with the native twin (parity passed, no golden caught it).

Fixed on `fix/e1-isolated-solid-reconciliation` (commit `3dcf469`): mirrored edits to
`src/engine/plate/index.ts` + `native/libs/plate/src/simulate.cpp`, `E1_ENGINE_VERSION`
`e1-0.1.0→e1-0.2.0` (4 sites), new golden `plate-e1-detached-solid` (verified it emits
`ISOLATED_SOLID`+`POWER_DROPPED`, `totalPower=200` not 250), web+native unit tests. All gates
green; existing goldens version-stamp-only (zero numeric drift). Ready to PR.

---

## WP1 — Harden the parity/validation harness  (P0, `parity-harness-fixer`)

The cross-backend tolerance gates have gaps that let real divergence pass — the worst outcome for
a validation harness. Fix these together; they change **gate behavior, not engine output**, so no
version bump, but the full battery must confirm no currently-passing case regresses.

Findings (`src/engine/validation/parity.ts`, `src/data/partsdb/schema.ts`):
- **NaN/Inf hole (major):** accumulator-loop gates `dTmaxK` (`:169`), plate `mdot`/`xOut`
  (`:208/:218`), cycle `pRel`/`TAbs`/`mdot`/`qRel` (`:351/:364/:371/:383`) use `if (e > worst)`;
  `NaN > worst` is false, so an asymmetric NaN (finite on one backend, NaN on the other) never
  updates `worst` and `pass: worst <= tol` holds. `contactSources` (`:281`) already guards this
  correctly. `rjc` (`:182`) is fine (scalar, fails closed).
- **Dryout escape (major):** `:228` uses `||` where the doc says "both" (`AND`); `dryoutMarginK`
  is never gated as a quantity, only used in the escape.
- **One-directional channel match (major):** `:199` iterates `chA.channels` only; a channel only
  on backend B is invisible, and there's no length/set-equality check (unless `flagsMustMatch`).
- **exitQuality conflation (minor):** `:216` `?? 0` treats superheated-`null` as saturated-`0`.
- **schema efficiencies unbounded (minor):** `schema.ts:335` — `etaIsentropic=2.0` validates;
  contract says `(0..1]`.

Direction: centralize a fail-closed `relErr` + shared `absErr` that return `Infinity` when
`Number.isFinite(a) !== Number.isFinite(b)` and skip only when both non-finite; require both
dryout margins near-boundary (or add a `\lvert \Delta marginK \rvert` gate); compare channel-id sets both
directions + length; treat `null`-vs-number exitQuality as a fail; add `atMost` bounds in schema.

> **Subagent brief — `parity-harness-fixer` (Opus).** Work in `~/cryobench` on branch
> `fix/parity-harness-hardening`; no push/PR; `main` untouched. Read CLAUDE.md +
> `src/engine/validation/parity.ts` fully. Fix the five gaps above. **Locate and mirror the
> native parity comparison** (the native ctest re-implements these gates — search
> `native/apps/cryoparity` + `native/libs` for the tolerance/relErr logic) so both harnesses fail
> closed identically. Add unit tests that perturb a golden value to NaN/Inf and assert the gate
> now *trips* (the module's own self-test method), plus a channel-only-on-B case and a
> dryout-margin-divergence case. Run the full gate battery (web + native) and confirm **no
> currently-passing golden/fixture regresses** — if one does, that means it had a masked
> divergence; STOP and report it (don't silence it). No engine-version bump (gate logic only).
> Report the diff, the native mirror site, and gate results.

---

## WP2 — Geodesic Dijkstra heap overflow  (P1, `geodesic-heap-fixer`)

`src/engine/plate/channels/geodesic.ts:217` + `native/libs/plate/src/channels/geodesic.cpp`:
the `DistHeap` is sized `nCells + inletCells.length`, but this is a push-on-improve (no
decrease-key) Dijkstra, so live entries can exceed capacity. Native writes OOB via
`std::vector::operator[]` (heap-buffer-overflow UB); web silently no-ops (wastes work, no result
corruption). Reachable from CAD manifold/plenum geometry fed by a wide inlet face.

Direction: make the heap growable (double the backing typed-arrays / `std::vector` on
`size===capacity`) or size to a safe upper bound. **Non-overflow cases must stay byte-identical
(same pop order)** — so no version bump / golden regen; only currently-UB outputs change.

> **Subagent brief — `geodesic-heap-fixer` (Opus).** Branch `fix/geodesic-heap-overflow`;
> no push/PR. Fix `DistHeap` growth in both `geodesic.ts` and `geodesic.cpp` identically
> (needs-mirror). Add a regression test with an overflow-triggering geometry (wide-thin cavity
> fed by a large full inlet face — see the audit's 50×50×3-slab repro) asserting no crash and
> correct geodesic distances. **Critical:** verify non-overflow inputs produce byte-identical
> output (same pop order) — run `goldens:check`/`goldens:modules:check` + native ctest and confirm
> zero numeric drift (no version bump). Report diff + gates.

---

## WP3 — `graph_io` patchGraph use-after-free  (P1, `graphio-uaf-fixer`)

`native/libs/app/src/graph_io.cpp:483`: `patchGraph` stores raw `ojson*` pointers into
`doc["nodes"]`/`doc["edges"]` then `push_back`s new elements into the same array in the same
loop; a reallocation dangles every stored pointer (UB). Native-only, parity `none`.

Direction: don't hold element pointers across `push_back` — index by position, `reserve` up
front, or build the new array separately and assign. Add a test that grows the array enough to
force reallocation.

> **Subagent brief — `graphio-uaf-fixer` (Opus).** Branch `fix/graphio-patchgraph-uaf`;
> no push/PR. Fix the dangling-pointer hazard at `graph_io.cpp:483` (native-only). Add a native
> test exercising patchGraph with enough added nodes/edges to force reallocation. Run native
> build + ctest (`-E gpu`). Report diff + gates.

---

## WP4 — Misc correctness hardening  (P1, `small-bugs-fixer`)

Five small, independent, confirmed bugs (one PR or split as you prefer):
- **Worker client no `onmessageerror`** (`src/engine/worker/client.ts:29`): a `messageerror`
  strands its pending request forever → UI stuck "running". Add the handler; reject the pending
  entry (web-only).
- **Flooded `hardFailed` drops edge warning** (`src/engine/plate/flooded/index.ts:469`): add the
  `pushEdge(cur.edge)` the error branch has; mirror in `flooded.cpp` (needs-mirror; check no
  golden hits this path — if one does, it's version-bump).
- **`runE2e` null-deref** (`native/apps/cryostudio/workshop_cli.cpp:411`): add the null check the
  surrounding `e2eCheck` pattern uses (native-only).
- **Viewport overlay stale colors** (`src/ui/platelab/viewportRuntime.ts:234`): clearing an
  overlay to `null` with unchanged voxels strands the previous colors; revert to temperature
  colors (web-only).
- **`normInf` NaN-blind** (`src/engine/cycle/solverUtils.ts:56` + native twin): return `Infinity`
  on NaN so a NaN residual forces `ok=false` (matches `norm2`). Defense-in-depth, currently
  unreachable; no golden change; needs-mirror.

> **Subagent brief — `small-bugs-fixer` (Opus).** Branch `fix/misc-correctness-hardening`;
> no push/PR. Fix the five items above, mirroring the two `needs-mirror` ones into their native
> twins. Add a focused test per fix where practical. For the flooded edge-warning, confirm no
> golden currently exercises the `hardFailed` path (if one does, bump `E1_ENGINE_VERSION` +
> regen). Run the full gate battery. Report diff + gates + whether any golden changed.

---

## WP5 — E1 solve hot-loop hoists  (P2, `e1-hotloop-hoist`)

Result-preserving efficiency in the [F]-tier E1 solve (`needs-mirror`, must stay byte-identical):
- `src/engine/plate/channels/hField.ts:217`: `interp.at(P)` (sat-table binary-search + 13-col
  Hermite + allocation) recomputed per wetted face though `P` is per-bin — precompute once per bin.
- `src/engine/plate/channels/wallFlux.ts:116`: the Gungor-Winterton `E/S/hL` factor bundle
  recomputed per face though it's per-bin (only `dT` varies per face) — freeze per bin.

Both mirrored in `hField.cpp`/`wallFlux.cpp`. `interp.at` is a pure fn of `P`, so results are
byte-identical.

> **Subagent brief — `e1-hotloop-hoist` (Opus).** Branch `perf/e1-hotloop-hoist`; no push/PR.
> Hoist the per-bin sat-table lookup and GW factor bundle out of the per-face loops in
> `hField.ts`/`wallFlux.ts`, mirrored identically into the native twins. **This must be
> byte-identical output** — run `goldens:check`/`goldens:modules:check` + native ctest and confirm
> ZERO numeric drift (no version bump). If any golden byte-changes, the hoist altered evaluation
> order — STOP and report. Report diff + gates + a note on the redundant-work reduction.

---

## WP6 — Native renderer perf + extraction  (P2, `renderer-perf-refactor`)

Native-only (no parity), the biggest spaghetti win. Perf: O(n²) `vertices.reserve`
(`workshop_renderer.cpp:887`), static chrome re-tessellated+re-uploaded every frame (`:872`),
per-frame `VkFence`/cmd-buffer churn (`:776`), `buildSceneList` re-tessellating static geometry
(`scene.cpp:312`), full `WorkshopState` deep-copy per drag frame (`workshop_view.cpp:384`).
Extraction: `initCommon` (~280L, `:387`), `render` (~190L, `:852`), `buildSceneList` (~170L,
`scene.cpp:291`), `drawViewport` (~215L, `workshop_view.cpp:348`); dedup geometry helpers
duplicated across `scene.cpp`/`pick.cpp`. Split into 6a (perf) and 6b (extraction) if large.

> **Subagent brief — `renderer-perf-refactor` (Opus).** Branch `refactor/native-renderer`;
> no push/PR. Native-only, no parity constraint. Start with the perf items (single up-front
> `reserve(total)`, cache static chrome + per-kind geometry, reuse a long-lived `VkFence`), then
> extract the god-functions into named units. Preserve rendered output exactly (the ws-image/ws-e2e
> ctests are the check). Run native build + ctest (`-E gpu`, incl. `cryostudio::workshop_*`).
> Report diff + gates + before/after structure.

---

## WP7 — Web UI render-hot-path perf  (P3, `web-ui-perf`)

Web R3F only, no native twin, parity-free:
- `getComputedStyle` in the render body per frame — `TubeMesh.tsx:248` (emissive),
  `materials/index.ts:67` (`applySelection` accent). Resolve/cache outside the render path.
- `TubeMesh.tsx:289`: every drag frame allocates+disposes a fresh empty `TubeGeometry` for the
  (usually empty) violation overlay — guard the no-violations case.

> **Subagent brief — `web-ui-perf` (Opus).** Branch `perf/web-ui-render`; no push/PR. Move the
> `getComputedStyle`/`Color` resolution out of the per-render paths (memoize on theme/token
> change) and skip the empty-violation-geometry allocation. Verify no visual/behavior change via
> the existing vitest UI tests + `tsc`/`lint`. Report diff + gates.

---

## WP8 — Dead-code & nits sweep  (P3, `deadcode-nits-sweep`)

Low-risk cleanup (mixed parity; keep each byte-neutral):
- `src/engine/cycle/charge.ts:79` `dpTwoPhase` populated-but-unused (needs-mirror).
- `src/engine/cycle/solverUtils.ts:220` `SolveOutcome.converged` unused + stricter than the real
  gate — remove or comment (none).
- `src/engine/plate/channels/label.ts:418` re-sorts already-ascending arrays (needs-mirror).
- `native/libs/core/src/design_file.cpp:255` O(n²) node lookup vs the TS `Set` (none).
- `native/libs/core/src/warnings_registry.cpp:35` missing `INVALID_SPEC`/`PROPS_ERROR`/
  `INTERNAL_ERROR` registry entries (none).
- `src/engine/plate/channels/couple.ts:486` stale omega=0.4 comment contradicting shipped
  omega=1.0 (none); `couple.cpp:453` progress % integer-division slip (none).
- `src/engine/plate/channels/satTable.ts:499` clamp flag not set on invalid input (needs-mirror,
  warning-code only).
- `src/ui/platelab/geometry.ts:283` domain port-proposal heuristic in a UI helper — move to
  `src/domain` (none).

> **Subagent brief — `deadcode-nits-sweep` (Opus).** Branch `chore/deadcode-nits`; no push/PR.
> Apply the nits above, each byte-neutral (mirror the `needs-mirror` ones). Skip anything that
> would change gated output. Run the full gate battery; report diff + gates + anything deferred.

---

## Notes

- **Sequencing rationale:** WP1 makes the safety net trustworthy before WP2/WP5 touch
  engine/parity-adjacent code. WP3/WP6/WP7 are disjoint and parallelizable now.
- **Usage discipline:** launch 1–3 subagents at a time (isolated `fix/*` branches), review each
  branch before the next batch — avoids conflicting branches and keeps within limits.
- All briefs end the same way as WP0: commit to the branch, **no push, no PR**; a human reviews
  and opens the PR.
