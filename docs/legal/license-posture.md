# License posture — Cryo Studio

The owner decided on 2026-10-31 that both the web and native implementations are
open source, superseding the earlier web-only / closed-native policy, and confirmed
Apache License 2.0 for both. The project license is in [LICENSE](../../LICENSE),
with the project copyright and scope in [NOTICE](../../NOTICE). Separately licensed
third-party components retain their own terms.

The existing root [LICENSE.txt](../../LICENSE.txt), present on the remote default
branch, contains Apache License 2.0 text followed by Apache HTTP Server licensing
notices. It is retained as received; those additional notices are not a list of
Cryo Studio dependencies.

The copyright holder of record is Thermetery Technology LLC. This document records
repository and distribution practices, not a substitute for the license texts.

## Third-party notices

- Native dependencies and their license files are tracked in
  `native/third_party/MANIFEST.json`. `npm run check:licenses` checks the native
  manifest and the web production dependency tree. The native release script
  packages the project `LICENSE` and `NOTICE` and invokes
  `scripts/generate-third-party-notices.mjs` to include the component license
  texts. The generator fails if a required text or MPL source pointer is missing.
- `scripts/generate-web-notices.mjs` aggregates notices for the web production
  dependency closure. Its output identifies packages with no bundled license text
  for follow-up. License identifiers alone are not a substitute for required
  distribution notices.
- Preserve upstream notices and license files, including those under
  `native/third_party/`; the project license does not replace their terms.

## Restricted source data

The open-source decision does not grant rights in third-party data. ASHRAE RP-948
calibration PDFs and extracted row-level inputs remain operator-local and are
excluded by `.gitignore`. The calibration harness records aggregate evidence;
public-literature citations and independently authored code can remain in the
repository. See [parts-data-legality.md](parts-data-legality.md) for the separate
parts-data research.

## Historical web-only export

The older `scripts/export-web-core.mjs` and `scripts/export-web-core-assets/`
were built for a separate web-only release with native disclosure scrubbing.
That boundary and the prior standalone-publication plan have been superseded.
The exporter is pinned to an earlier 43-case snapshot, while the current web
ledger has 48 cases; its exact-match transforms, assets and checks have not been
updated for this repository-wide OSS decision. Treat it as historical tooling,
not as the release path for the full repository. Historical decisions and
milestones remain in `docs/PLAN-v2.md`.
