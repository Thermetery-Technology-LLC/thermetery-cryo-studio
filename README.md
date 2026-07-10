> **`web-classic` — OSS-prep snapshot (cut 2026-07-05).**
> This branch is the web-only snapshot of Cryo Studio at tag `web-classic-base`
> (commit `962995d`, = tag `v2.2`), cut immediately before the first `native/`
> commit landed on `main`. It contains no native code and seeds the future
> open-source drop of the 2D builder surface. Do **not** merge `main` into this
> branch — web fixes reach it by explicit cherry-pick when an OSS release is
> prepared. License remains proprietary until a separate OSS grant is published.

> **Cherry-pick pass (2026-07-08).**
> mesh-import + flooded-evaporator web surface picked from `e3/n5-core`
> (`cf1325e..0419ac5`), 11 picks: `cf1325e`, `a489452`, `7aa0966`, `c40bbf1`,
> `d0b768c`, `382d53a`, `9294846`, `8bb2940`, `dc779de`, `d93c068`, `5e29f3e`.
> Drop policy: `native/`, `validation/designs/`, `scripts/`, `docs/` content
> excluded from every pick; the flooded golden gates
> (`validation/golden/{cases,expected/wasm-cpu,modules/flooded}/…`) included.
> Adaptations: `platelab.css` hunk offset auto-resolved by 3-way merge
> (pure addition, no classic blocks touched); the golden case-count guard in
> `src/engine/validation/goldens.test.ts` set to 8 (classic's 7 cases + the
> flooded case) instead of upstream's 10.
>
> Note: the `docs/` drop policy means this branch has the E4 mesh-import/flooded-evaporator
> **code** without its design/status docs. For the rationale and design record, see `main`'s
> `docs/PLAN-E4-kickoff.md` and `docs/design/e4-coldplate-status.md`.

# React + TypeScript + Vite

This template provides a minimal setup to get React working in Vite with HMR and some Oxlint rules.

Currently, two official plugins are available:

- [@vitejs/plugin-react](https://github.com/vitejs/vite-plugin-react/blob/main/packages/plugin-react) uses [Oxc](https://oxc.rs)
- [@vitejs/plugin-react-swc](https://github.com/vitejs/vite-plugin-react/blob/main/packages/plugin-react-swc) uses [SWC](https://swc.rs/)

## React Compiler

The React Compiler is not enabled on this template because of its impact on dev & build performances. To add it, see [this documentation](https://react.dev/learn/react-compiler/installation).

## Expanding the Oxlint configuration

If you are developing a production application, we recommend enabling type-aware lint rules by installing `oxlint-tsgolint` and editing `.oxlintrc.json`:

```json
{
  "$schema": "./node_modules/oxlint/configuration_schema.json",
  "plugins": ["react", "typescript", "oxc"],
  "options": {
    "typeAware": true
  },
  "rules": {
    "react/rules-of-hooks": "error",
    "react/only-export-components": ["warn", { "allowConstantExport": true }]
  }
}
```

See the [Oxlint rules documentation](https://oxc.rs/docs/guide/usage/linter/rules) for the full list of rules and categories.
