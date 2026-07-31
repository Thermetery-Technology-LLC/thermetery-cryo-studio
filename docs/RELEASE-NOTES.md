# Release notes

This file is the release-lane PROSE ledger: user-facing behavior changes per release, newest
first. `scripts/native/release.ps1`'s `RELEASE.json` `notes` field and the `gh release` notes
remain infra-static (packaging/versioning metadata, not a changelog); this file is where a change
that alters what a user sees or gets — a new result, a different number for an existing design, a
badge swap — gets recorded in prose, so anyone updating release tooling or writing release
copy has a single place to read from.

## Unreleased

- **SLHX approximation wording follows the RP-948 evidence state.** The native
  `CAPTUBE_HX_APPROX` message now says that RP-948 recalibration is pending held-out
  qualification, rather than saying measured data is unavailable. The shipped UA′ remains
  1.5 W/(K m); this change does not alter cycle results.

## 0.8.0 — 2026-07-28 (`fbbb33f`)

- **Cap-tube suction-line HX effectiveness model is live (native-only, E10, D-E10-6).** Designs
  saved with a cap-tube heat-exchange length (`lengthHX > 0`) under builds that carried the inert
  `CAPTUBE_HX_UNMODELED` badge WILL produce different numbers now that the ε-NTU model is live —
  this is exactly what that badge said would happen ("recorded but not yet modeled"). Designs
  without `lengthHX` (absent) stay byte-identical; no engine-version bump is owed for this change.
  Results with the model active carry the `CAPTUBE_HX_APPROX` (Info) badge in place of the retired
  `CAPTUBE_HX_UNMODELED`, and surface `qSuctionHX` plus both superheat readings (compressor-inlet
  and evaporator-outlet) so the two move in the directions the model predicts. A new
  `SUCTION_WET_VAPOR` (Warning) badge can appear when reverse transfer cools the compressor inlet
  below the dew line (pathological subcool-exceeds-lift configurations, E10γ). See
  [`docs/PLAN-E10-kickoff.md`](PLAN-E10-kickoff.md) (D-E10-6) and
  [`docs/design/e10-slhx-status.md`](design/e10-slhx-status.md) for the full record.
