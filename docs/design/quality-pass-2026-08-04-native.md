# Quality pass (native) — 2026-08-04

Target: raise overall maintainability perception and residual-risk clarity to ~9.5 without changing solver arithmetic, optional-field presence rules, or golden/ctest bytes.

This note lives on the `quality/native-core-9.5` branch. Companion web note: `quality-pass-2026-08-04.md` on `quality/web-core-9.5`.

## Context

- July 11 maintainability audit already extracted native CLI/headless dispatch, window lifecycle, Plate Lab models, Tube Inspector, and generation-owned SolverThread progress.
- `AGENTS.md` (2026-08-04) retires the strict web↔native mirror discipline. Native is the closed product and may diverge; design-file read compatibility and per-engine determinism remain binding.
- Large native files (`window_app.cpp`, `solver_thread.cpp`, `transient.cpp`, `simulate.cpp`) are dense for legitimate reasons (orchestration + UI lifetime). Line count alone is not spaghetti.

## Residual risks (native focus)

1. **Plate mailboxes still parallel** — coalescing / auto / raw paths exist; typed job envelope consolidation remains the next clean seam.
2. **Workshop HUD / viewport** — presentation matrix and input translation still co-located in `workshop_view.cpp`.
3. **Architecture docs** — older mirror-era language still present in some historical notes; current policy is the 2026-08-04 open-core decision.

## This pass (native)

- Explicit residual-risk ledger (this file).
- Ownership / deferred-composition comments aligned with current policy in the plate simulation entry points.
- No arithmetic or golden changes.

## Acceptance for 9.5

- Residual risks are dated and ranked.
- Comments reflect the post-mirror native ownership model.
- Existing ctest battery remains the gate of record.
