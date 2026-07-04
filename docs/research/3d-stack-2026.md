# CryoBench 3D Workshop Frontend — Technology Research (July 2026)

Research memo produced 2026-07-04 for the v2 3D builder. Facts verified via web research at that date;
caveats at the end. Decision outcomes live in `docs/PLAN-v2.md`.

## 1. Scene framework for a React 19 app in mid-2026

- **@react-three/fiber v9.6.1** (peer `react >=19 <19.3`, `three >=0.156`) — the React 19 compatibility
  release; bundles its own reconciler. v10 alpha exists ("WebGPU and TSL first-class") — track, don't
  adopt. v9 can already run WebGPURenderer via the async `gl` factory prop.
- **drei 10.7.7** (peers react ^19, fiber ^9, three >=0.159) is React-19 clean. Caveat: drei's
  `EffectComposer` (pmndrs/postprocessing) is WebGL-only with no migration path — use three's node-based
  PostProcessing instead if effects are wanted.
- **Raw three.js** `three@0.185.1` (r185, current at July 2026): zero framework risk, but hand-rolled
  React↔scene lifecycle. Right for a viewer (as in the v1 Plate Lab), weaker for a full interactive builder.
- **Babylon.js 9.0** (March 2026; `@babylonjs/core` 9.15.0): excellent first-party TS, clustered lighting,
  strong WebGPU. React integration community-tier (react-babylonjs v4, Reactylon) — much smaller ecosystem;
  ~1+ MB gzipped realistic bundle. Rejected: buys nothing for a team already on three + React.
- **PlayCanvas** engine 2.x + @playcanvas/react: batteries-included ECS but young one-maintainer React
  wrapper, its own asset philosophy. Rejected.
- **Godot 4.7 / Unity 6 web exports**: canvas islands that fight React/zustand state and DOM HUD overlays;
  5–10.7 MB empty builds. Rejected.

**Decision: R3F v9 + drei 10 on three r185, zustand stays the single source of truth**; imperative escape
hatches (`useThree`, refs, `extend`) for router math.

## 2. WebGPU in mid-2026

- Support: Chrome/Edge 113+ (Win/macOS), Safari 26 (Sept 2025, default-on), Firefox 141+ Windows / 145+
  macOS ARM64; Firefox Linux/Android and Chrome Linux still in progress. Global availability ~82–85%.
  Linux desktop and some Firefox/Mac combos fall through — **do not go WebGPU-only**.
- three.js WebGPURenderer auto-falls-back to WebGL2, compiling TSL to GLSL — one codebase, two backends.
  Around r183 three introduced node-based RenderPipeline/PostProcessing replacing EffectComposer on both
  backends. New material work in three is TSL-first.
- Instancing: 100k–500k identical cubes is one draw call with InstancedMesh even on WebGL2; keep per-voxel
  scalars in a DataTexture/storage buffer sampled by instance ID. TSL compute (WebGPU) demonstrably pushes
  1M+ elements — a future GPU path for visualization-grade FDM steps.

**Decision (as amended by the implementation architect): WebGLRenderer for v2.0 with a
`workshopRenderer: 'webgl'|'webgpu'` flag**; materials created via a factory module and color math kept
pure so a TSL swap is one-module. Nothing in v2 rendering needs node materials; validate WebGPU in the
field before flipping the default.

## 3. 3D tube/pipe routing

No off-the-shelf open-source web piping-design library exists (verified) — compose primitives:

- Path = **straight segments + circular fillet arcs at waypoints** (arc radius = min bend radius per tube
  OD) swept with `THREE.TubeGeometry`. Constructive bend radius ⇒ exact developed length + bend count for
  the pressure-drop physics. Avoid free splines (not manufacturable).
- drei `TransformControls`/`PivotControls` for waypoint gizmos; port snapping via anchor raycasts;
  [three-mesh-bvh](https://github.com/gkjohnson/three-mesh-bvh) for fast picking.
- CSG unnecessary initially — authored fittings at junctions beat booleans
  ([three-bvh-csg](https://github.com/gkjohnson/three-bvh-csg) exists if ever needed).
- Prior art is desktop CAD (AVEVA E3D, Bentley OpenPlant, Smap3D for refrigeration piping); web-side only
  viewers (iTwin.js, AVEVA OMI) plus Crafty Amigo for ducts. **Nobody ships a web refrigerant-line router —
  open ground/moat.** Estimated 2–4 weeks of focused geometry work.

## 4. Asset pipeline

- Blender 5.0 (Nov 2025) → glTF → [glTF-Transform](https://github.com/donmccurdy/glTF-Transform) v4.4
  (quantize + **meshopt** — near-instant decode with ~50 kB decoder; Draco smaller but ~300 kB WASM +
  slower). drei `useGLTF` wires decoders automatically.
- Hybrid assets: authored low-poly parts (compressors, condensers), procedural tubes/fins.
- In-browser STEP: [occt-import-js](https://github.com/kovacsv/occt-import-js) 0.0.23 (maintenance mode,
  wasm a few MB brotli, worker-friendly) or newer [occt-wasm](https://github.com/andymai/occt-wasm)
  (younger, evaluate). Defer to a "Pro" feature: lazy-load only on actual CAD import, convert to glTF once,
  cache. web-ifc is IFC/BIM — wrong format, ignore.

## 5. Thermal visualization

Three tiers, cheapest first (all sharing one colormap):

1. LUT-colored part surfaces (uniform/vertex temperature) — always on.
2. Animated flow shader along tube V-coordinate (speed ∝ mass flow, color ∝ T/quality; two-phase as
   bubble-sprite density) — nearly free since the router owns the curve.
3. Instanced-voxel field probe (pickable, filterable, WebGL2-safe) for the cold-plate FDM field;
   raymarched Data3DTexture volumes later as WebGPU-era polish.

## 6. Prior art / UX

- **PC Building Simulator**: the engagement engine is the repair-shop *job loop* (inbox → diagnose → order
  with delivery delays → assemble → bill → reputation), not the sandbox — sandbox-only demonstrably caps
  engagement/monetization (Game Developer deconstruction, Jan 2021; 1M+ copies). Its custom water-cooling
  distinguishes flexible vs rigid tubes and enforces loop completion — an almost exact UX template for
  refrigerant circuits. Real brands were **licensed**; fictional brands fill unlicensed slots.
- **Interplay Learning**: commercial 3D/VR HVAC training sims (guided scenarios, virtual gauges) — closest
  existing "3D refrigeration bench"; proof of a second market (trade schools, OEM training).
- Design-side tools (Trane TRACE 3D Plus, Carrier suite, Smap3D) are desktop, engineering-first, no game
  feel. No web-native tool pairs tactile 3D assembly with real thermodynamics.
- Adopt: loop-completion as the "does it POST" moment (= solver converges); flexible/rigid tube dichotomy;
  guided assembly + tooltips (doubles as training-market onboarding); scenario/job mode as v3 wrapper.

## Caveats / unverified

Exact three.js r183–r185 release dates; PCBS2-specific routing mechanics; caniuse vs web.dev conflict on
Firefox WebGPU default (web.dev treated as authoritative); Babylon/PlayCanvas bundle figures are
order-of-magnitude estimates.
