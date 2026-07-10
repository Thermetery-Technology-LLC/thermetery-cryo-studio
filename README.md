# Cryo Studio (formerly CryoBench)

A web-based refrigeration system builder + faithful simulator ("PC Building Simulator for
HVAC/phase-change"). Assemble vapor-compression systems from parts, run a steady-state thermodynamic
solve backed by CoolProp (WASM), and analyze cold plates / evaporators imported from CAD (STL) against
spatially resolved heat loads.

See [`ARCHITECTURE.md`](ARCHITECTURE.md) for the stack, module ownership, and simulation model, and
[`docs/ARCHITECTURE-v2.md`](docs/ARCHITECTURE-v2.md) for the v2 (3D workshop / line-loss / fidelity
ladder) architecture. Planning docs live under [`docs/`](docs/); a companion native (C++20 + Vulkan)
application lives in [`native/`](native/).

## Development

Vite + React 19 + TypeScript. `npm install` is pre-run — do not re-run it per-agent (see
`ARCHITECTURE.md`). Standard scripts: `npm run dev`, `npm run build`, `npm test` (vitest), lint via
Oxlint (`.oxlintrc.json`).
