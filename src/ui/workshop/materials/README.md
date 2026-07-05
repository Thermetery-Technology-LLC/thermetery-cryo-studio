# Workshop materials — the TSL / WebGPU seam

This directory is the single boundary where 3D workshop objects get their
materials. It exists so the WebGL → WebGPU/TSL migration is a change to **three
functions in `index.ts`**, not a sweep across every mesh. See
`docs/PLAN-v2.md` §2.6–2.7 and `docs/research/gpu-strategy.md` **Lane A**.

## Files

| File | What it is | Purity |
|---|---|---|
| `tempScale.ts` | Pure temperature (K) → color (`RGB`, linear [0,1]) colormap + normalization. The scalar-field ramp shared with the cold-plate voxel paint. | Pure — no three, no React, node-testable. |
| `index.ts` | The material **factory**: `makePartMaterial`, `makeTubeMaterial`, `makeTempPaintMaterial` (+ `applySelection`, `cssColor`, `tempPaintColor`). Mints every workshop material. | Imports `three` (material constructors) — the one seam file that does. |
| `README.md` | This document. | — |

## The rule

**No workshop mesh may import a three material constructor
(`MeshStandardMaterial`, `NodeMaterial`, …) directly.** A mesh asks the factory
for a *role* — "a part surface", "a tube in this color", "this surface at
temperature T" — and the factory decides how that becomes shading. Grep guard:
outside this directory, `new MeshStandardMaterial` should not appear under
`src/ui/workshop/`.

## Why a seam at all (gpu-strategy.md Lane A)

On Windows the browser's GPU path *is* DirectX — WebGL2 → ANGLE → D3D11, WebGPU
→ Dawn → D3D12 — so the GPU-side work runs at native speed either way. Lane A
therefore keeps **WebGL as the v2 default** and gates WebGPU behind the
`workshopRenderer` flag (`?renderer=webgpu` / localStorage, see
`../renderer.ts`), flipping the default only after field validation.

Crucially, `three/webgpu`'s `WebGPURenderer` runs the **classic material set**
(`MeshStandardMaterial` et al.) unchanged — it maps them onto its node system
internally. So today's plain-WebGL factory already *works* under the WebGPU flag
with zero edits; the flag spike is about the renderer, not the materials. The
seam is the payoff that comes *after*: authoring real TSL node materials.

## What changes at the seam (the TSL migration)

When we migrate (Lane B territory — WebGPU f32 preview compute, and the live
"drag the heat source, watch the field re-converge" interaction):

1. `makeTempPaintMaterial` becomes a `NodeMaterial` whose `colorNode` is a
   **TSL colormap node** — the `tempScale.ts` ramp reimplemented in TSL so the
   blue→cyan→yellow→red mapping runs **on the GPU** from a temperature
   attribute/uniform. No CPU round-trip to recolor a field; that is the whole
   point of the preview lane.
2. `makePartMaterial` / `makeTubeMaterial` become `MeshStandardNodeMaterial`
   (or a custom PBR node graph) if/when parts need shader-driven effects
   (e.g. frost buildup, condensation) that the classic material can't express.
3. `applySelection` becomes an emissive **node** rather than a material-property
   write.
4. `tempScale.ts` stays the **source of truth** for the ramp: the TSL node and
   the pure JS `colormap` must produce the same curve (the JS version keeps
   feeding CPU-side needs — HUD legends, non-preview truth renders — and pins
   the shader via `tempScale.test.ts`'s equivalence assertion against the
   plate-lab colormap).

Because `tempScale.ts` is pure and free of `three`, the TSL node can be written
against the same four color stops and validated numerically without a GPU.

## Consumers

- **Procedural part meshes** (`../parts/procedural/*Mesh.tsx`) call
  `makePartMaterial` for their surfaces and `applySelection` for the
  selected-state highlight.
- **`../parts/procedural/materials.ts`** re-exports `cssColor`,
  `SELECTED_EMISSIVE_INTENSITY`, and an `emissiveFor` shim from here so existing
  mesh imports keep working through the factory (thin compat layer, no second
  source of truth).
- **`TubeMesh`** (`../tubes/TubeMesh.tsx`, built in M3) requests
  `makeTubeMaterial` for the swept tube geometry, and — once live physics lands
  (M4) — `makeTempPaintMaterial` / `tempPaintColor` to paint each segment by its
  refrigerant temperature with a `cycleStale` desaturation. As of this seam
  spike `TubeMesh.tsx` does not exist yet; when it lands it must import from here,
  not construct a material itself.
- **Live-physics paint bindings** (`../bindings/`, M4) use `tempPaintColor` in a
  transient store subscribe to recolor parts/tubes per interaction without
  re-minting materials.
