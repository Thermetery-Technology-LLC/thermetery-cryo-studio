# Quality pass — 2026-08-04

Target: raise overall maintainability perception and residual-risk clarity to ~9.5 without changing solver arithmetic, optional-field presence rules, or golden bytes.

This note lives on the `quality/web-core-9.5` branch (web focus). A parallel note exists on `quality/native-core-9.5`.

## Context

- July 11 maintainability audit (`maintainability-audit-2026-07-11.md`) already decomposed the highest-risk seams: web store into pure selectors + slices, worker generation ownership, Plate Lab presentation models, Tube Inspector, native CLI/headless dispatch, and window lifecycle.
- `AGENTS.md` (2026-08-04 policy) retires the strict cross-engine mirror discipline. Web is the open core; native may diverge under design-file compatibility and per-engine determinism only.
- Plate dispatcher (`src/engine/plate/index.ts`) remains large but structured: exhaustive `WettedMode` / phase switches, explicit deferred TEC compositions, provenance stamping, and the E5γ solve-for orchestrator are well-commented.

## Residual risks (unchanged ranking from the July audit)

1. **Worker lifecycle / native plate mailboxes** — still multiple native plate paths; web timeout/`messageerror` coverage thinner than generation ownership.
2. **Workshop HUD / viewport controller** — `workshop_view.cpp` (and web counterpart) still mixes presentation matrix with input translation; thinner direct UI-policy gates than the extracted Inspector.
3. **Validation / architecture accretion** — module-golden builders and older architecture history interleaved with current contracts.

## This pass (web)

- Added this ledger so residual risks are explicit and dated.
- Strengthened comments in the plate entry point around deferred TEC compositions and burnout constraints so a future reader does not mis-read the intentional non-composition paths as incomplete work.
- No arithmetic, no optional-field presence changes, no golden regeneration.

## Acceptance for 9.5

- Residual risks are documented and ranked rather than latent.
- Plate orchestration comments accurately reflect shipped E1–E10 status and the 2026-08-04 open-core policy.
- No new spaghetti introduced; existing dense kernels remain cohesive.
- Gates of record (typecheck, lint, test, goldens) stay green.
