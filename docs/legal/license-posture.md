# License Posture — Cryo Studio (decisions of record)

**Status: DRAFTED TO STANDARD FORM — NOT LEGAL ADVICE. Counsel review is
recommended before any publication step.** This doc records the licensing and
IP-posture decisions for the Cryo Studio monorepo so that the citations that
previously dangled ("docs/legal/license-posture.md §5, action 5" in
`scripts/generate-third-party-notices.mjs`, `scripts/native/release.ps1`, and
`src/engine/validation/thirdPartyNotices.test.ts`) resolve to a real ledger.
Companion memo: `parts-data-legality.md` (part-data research). Planning
ledger: `docs/PLAN-v2.md` (Amendments 2026-08-04 and 2026-08-16).

## 1. Entity and repository posture

- Copyright holder of record: **Thermetery Technology LLC**, Las Vegas,
  Nevada, USA. The earlier "Thermetery Technology Co., Limited" spelling
  (still present on the `web-classic` branch until its deprecation commit) is
  superseded.
- The monorepo is private. The root `LICENSE` is a proprietary notice plus a
  trade-secret assertion **scoped to the non-published material** (re-scoped
  2026-08-16: once the web core is published, a trade-secret claim over the
  published bytes would be incoherent; the claim now covers everything NOT
  published under the web-core designation).

## 2. Web core — designated open source (Apache-2.0)

- Policy of record (2026-08-04, user decision): ALL of `src/` is the
  open-source core, MINUS the enumerated exclusions in
  `scripts/export-web-core.mjs` (three cross-engine native-fixture tests —
  `src/engine/plate/transient/version.test.ts`,
  `src/store/nativeWorkshopFixture.test.ts`,
  `src/engine/validation/thirdPartyNotices.test.ts` — plus
  `src/engine/plate/transient/version.ts`, whose only consumer is the first of
  those tests; remediation A6, 2026-08-16). The native app stays closed.
- License selected (2026-08-16, user decision): **Apache License 2.0** —
  permissive, patent-granting, compatible with the all-permissive production
  npm tree (audit-verified: MIT / ISC / Apache-2.0 / BSD-3-Clause only).
- Mechanism: `scripts/export-web-core.mjs` materializes the "Cryo Studio Web
  Core" cut (src/ minus the exclusions above + build config + gate scripts +
  the 43-case golden ledger) from a source ref, applies the documented scrub
  transforms (closed-source paths/symbols/doc-names out of comments; the
  native-only `transient` blocks stripped from the five plate-e9-* case files;
  the bathStringParity manifest reduced to its web half), stamps
  LICENSE/NOTICE/README/THIRD-PARTY-NOTICES, sweeps for disclosures, and
  verifies the result in a fresh clone.
- **Standalone-repo publication (2026-08-16, user hygiene decision —
  supersedes the orphan-branch staging plan)**: the exporter's output
  workspace IS the deliverable — a standalone git repository with a single
  provenance-only initial commit. To publish, the user creates a NEW, EMPTY
  public GitHub repository and pushes FROM THE OUTPUT WORKSPACE. Never from
  the monorepo; the public repo is never added as a monorepo remote; no cut
  is ever staged on a monorepo branch again (the earlier `web-core` orphan
  branch is superseded and will be disposed of). The monorepo keeps only the
  exporter and the legal docs.
- Content decisions of record (2026-08-16, remediation round):
  - The Thermetery compressor bench data in `src/store/demos.ts` (NEU2178 +
    NEU2183 cascade, NJX2219GK single-stage, the "(Jiacheng, Thermetery)"
    attributions) SHIPS in the cut — no scrub.
  - Doctrine codes (`D-XX-N` tokens, ~519 sites) are KEPT as-is: opaque, no
    semantic leak. Likewise the bare review-register shorthand tokens
    ("physics#2", "parity F2", "PLAN-v2 §x.y"); only spelled-out register
    citations ("review physics#4") and full internal doc names/paths are
    generalized by the exporter's transforms.
- The `web-classic` branch (the 2026-07-05 snapshot lane) is **deprecated**;
  no OSS grant will be issued from it. Its README carries the banner (with
  the pre-existing content marked "Superseded 2026-08-16 — historical") and
  its LICENSE entity line is corrected on branch
  `legal/web-classic-deprecation`. Merge order: `legal/web-oss-prep` lands on
  `main` BEFORE the deprecation branch is pushed anywhere.

## 3. Closed native product

- `native/` is and remains the closed-source product (CLAUDE.md "Open core /
  closed native"). Its third-party obligations are tracked in
  `native/third_party/MANIFEST.json`, gated by `scripts/check-licenses.mjs`
  (native half) and satisfied at packaging time by
  `scripts/generate-third-party-notices.mjs` (see §5).

## 4. Licensed / restricted data lanes

- ASHRAE RP-948 calibration inputs are licensed, operator-local data: the PDF
  and extracted rows stay outside Git (`.gitignore` pins), and the
  `scripts/calibrate-rp948-*` / `scripts/lib/rp948-*` harness ships only
  aggregate evidence. NONE of this lane is part of the web-core cut.
- Public-literature citations (e.g. the Wolf & Pate / ASHRAE Handbook
  correlation-family note in `src/engine/cycle/captube.ts`) are fine to ship:
  they cite sources; they contain no licensed data values.

## 5. Third-party notices obligations

Shipping SPDX identifiers alone does not satisfy MIT/BSD/Apache notice
obligations — the license TEXT must accompany a distribution.

- **Native package lane** (action 5, closed 2026-07-11):
  `scripts/generate-third-party-notices.mjs` aggregates
  `native/third_party/MANIFEST.json` into THIRD-PARTY-NOTICES.txt at release
  time (`scripts/native/release.ps1` step 4), fail-closed — a notices file
  with holes must never ship.
- **Web npm lane** (audit gap B4, closed 2026-08-16):
  `scripts/generate-web-notices.mjs` aggregates the production dependency
  closure of `package-lock.json` — every package npm would install without
  `--omit=dev` (v3 `packages`-map enumeration, same as check-licenses) — into
  THIRD-PARTY-NOTICES.md with verbatim bundled license texts; packages that
  ship no license text file are indexed in an appendix for counsel review.
  The web-core cut ships this generator and its output. Because the generator
  ships, its header is SELF-CONTAINED (remediation C12/C14): it states its
  scope and rules inline and cites no internal documents; this ledger, not
  the script, records the lane's history. Its attribution extraction is
  case-sensitive and plausibility-filtered so a full Apache-2.0 license body
  can never be mis-read as a dependency's copyright notice.

## 6. Open items for counsel

- Review the Apache-2.0 LICENSE/NOTICE/README wording in the web-core cut and
  the re-scoped root LICENSE (this repo) before ANY publication.
- Confirm the handling of npm packages that declare a license but bundle no
  license text (listed in the cut's THIRD-PARTY-NOTICES.md appendix).
- Contribution policy for the published cut (CLA vs DCO) is undecided; the
  monorepo's assignment-required contribution clause does not carry over to
  an Apache-2.0 repo by itself.
