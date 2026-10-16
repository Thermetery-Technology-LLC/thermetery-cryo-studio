# Cryo Studio E5 — Contact-Precision Spike: Lumped-R″ vs Meshed-IHS Reference

**Author lane:** research/e5-precision-memo (branch off `e7/integration` @ 29e6717)
**Date:** 2026-07-17
**Scope:** the time-boxed `[S]` spike scheduled in `PLAN-E5-kickoff.md` "Out of scope" (lines ~280-286),
upgraded by the user to also carry a productization recommendation. **Engine code was NOT changed
in this lane** (forbidden); every number below comes from the *shipped* engine driven headless
through `scripts/lib/loadEngine.mjs`. Scratch harness: `…/scratchpad/e5-memo/` (not shipped).

**Verdict:** The shipped lumped model (`T_j = T_{baseAvg} + q'' \cdot R''`, full stack applied at die flux on a
flat plate) is **materially biased for any real die under a lid, and grossly biased at
extreme-overclocking power**. It **overstates** junction temperature — worst case measured
**+24 K** on a Threadripper CCD at 150 W/CCD. The error is driven by the IHS through-thickness
resistance being charged 1-D when the heat actually spreads. **Productization is feasible and
recommended: Option (A)** — procedural copper-IHS mesh augmentation through the *existing* voxel/FDM
pipeline (the "copper-on-copper trick" validated in this memo), **zero solver changes**, with the
per-source junction decoration reduced to TIM1 (die-flux) + TIM2 (post-spread). This memo *is* Option
(A) executed as a measurement rig, so its accuracy is already demonstrated.

---

## 0. Headline numbers (`\Delta T_j = T_{j,\text{lumped}} - T_{j,\text{reference}}`; positive ⇒ lumped runs hot)

| Case | Source | flux q″ (W/mm²) | h (W/m²K) | ΔTj lumped−ref |
|---|---|---|---|---|
| **Threadripper 150 W/CCD** (XOC primary) | worst CCD | 1.79 | 2 000 | **+24.2 K** |
| | worst CCD | 1.79 | 10 000 | **+20.3 K** |
| | worst CCD | 1.79 | 30 000 | **+17.3 K** |
| | IO die | 0.53 | 10 000 | +5.0 K |
| Threadripper 280 W (spec-TDP baseline) | worst CCD | 0.35 | 10 000 | +4.0 K |
| A100 lidded 400 W | GPU die | 0.40 | 10 000 | +2.5 K |
| | HBM stack | 0.12 | 10 000 | +0.1 … +0.3 K |
| Uniform 40×40 control 300 W | die | 0.19 | 10 000 | +1.3 K |

The Tc = 80 K (LN2-ish) point at h = 30 000 reproduces the Tc = 300 K ΔTj to the last digit
(pure conduction + fixed-h Robin ⇒ ΔTj is temperature-structure-independent; only q″ and the plate
constriction matter). The error is **linear in flux** — the 150 W/CCD numbers are exactly 5.04× the
280 W numbers (= 1411.8/280).

---

## 1. The question

E5/α ships `Tj = TbaseAvg_source + (P/(w·d))·R″·1e-6`: it collapses the whole die→plate stack
(TIM1 + IHS + TIM2) into one area-specific R″ applied at **die-footprint flux** on a **flat** plate.
That lumping ignores four things, all of which this memo quantifies:

- **(a) lateral spreading inside the IHS** — a small die under a big copper lid does not push its heat
  straight down through the lid; it spreads sideways first, so the through-thickness term `R''_{IHS} = t/k`
  charged at die flux is largely fictitious;
- **(b) reduced plate-side constriction** — the plate really sees the *spread* (much larger) footprint,
  so its own constriction resistance under the die is far smaller than the flat-plate solve reports;
- **(c) cross-source coupling through the IHS** — the lid ties neighbouring dies together thermally;
- **(d) TIM2 acts AFTER the spread**, over the enlarged footprint, so lumping it at die flux overstates
  it.

---

## 2. Method — the copper-on-copper trick

> "The IHS is basically a protruding piece of coldplate that covers the die." — user

The **reference** is the plate mesh **with the IHS slab fused onto the loaded (z-min) face**,
voxelised by the *existing* pipeline. Because the IHS and the plate are both copper (k = 390), a single
material is exact — no multi-material FDM needed. The die footprints then land on the IHS underside
(the new z-min), heat spreads through the meshed IHS, enters the plate over the true spread footprint,
and is removed by the *same* coolant boundary.

### 2.1 Why the wetted set is unchanged (the load-bearing trick)

The sample plate cools via **`internalChannels`** (five enclosed 5×4 mm bores; `src/engine/plate/sample.ts`).
Fusing a copper slab *below* the base adds solid only at z < 0, which:

- never touches the internal channel walls ⇒ **the wetted set is byte-identical**, and
- leaves the IHS sides and underside as *exterior* faces, which `internalChannels` never wets ⇒
  **adiabatic, exactly physical** (the lid is not water-cooled on its flanks).

Verified directly (`probe.mjs`): flat plate 60×60×8 mm ⇒ grid 60×60×8, 23 200 solid, 5 600 internal
void; composite (+3 mm IHS, 0.5 mm overlap into the solid floor) ⇒ grid 60×60×11, 34 000 solid
(= 23 200 + 10 800, exactly the IHS layer), **internal void still 5 600**, `wettedArea` **identical to
1e-9** (0.005240 m² both), no `MESH_PARITY` warning (the union voxelises watertight via the signed-winding
multi-body rule). *Geometry note:* these counts belong to the construction probe's **full-footprint
60×60 mm** slab (3600 columns × 3 layers = 10 800); the §2.3 *control* IHS is 56×56 mm, which gives
composite solid = 32 608 (Δ = 3136 × 3 = 9 408) — the wetted-set/void-count equalities hold identically
for both. The composite geometry builder (`geom.mjs::generateChanneledPlate`) reproduces the
repo `generateSamplePlate` **byte-for-byte** (positions identical), so the plate under test is the
shipped one.

### 2.2 Construction sanity — the 1-D limit

With a full-footprint uniform load (no spreading possible), the composite must add exactly the 1-D slab
resistance `q'' \cdot t/k`. Measured: `T_{baseAvg}(\text{composite}) - T_{baseAvg}(\text{flat})` = **1.2768 K** vs analytic
`q'' \cdot t/k` = **1.2821 K**, ratio **0.996**. The voxelised composite reproduces 1-D conduction to 0.4 %.

### 2.3 Exact solver inputs (so every number reproduces)

| Item | Value |
|---|---|
| Engine entry | `runPlateSim(input)` from `src/engine/plate/index.ts` (E0 uniform-h, `internalChannels`) |
| Plate (control, A100) | 60×60×8 mm Cu, 5 channels 5 mm(y)×4 mm(z), floor 2 mm, y-starts 4/16/28/40/52 mm, x-inset 2 mm |
| Plate (Threadripper) | 88×72×8 mm Cu, 6 channels (same section), y-starts …/64 mm — sized to fit the 75.4×58.5 mm package |
| Material | copper, k = 390 W/m·K (both plate and IHS — single material, exact) |
| Coolant | `hCoolant` ∈ {2 000, 10 000, 30 000} W/m²K on channel walls; `Tcoolant` = 300 K (+ one 80 K point) |
| Working voxel | dx = 1 mm (convergence §4) |
| IHS (Threadripper) | 76×59 mm × **3 mm**, centred (sTR5-class lid footprint ≈ 58×75 mm — source: AMD sTR5 socket/lid public dimensions) |
| IHS (A100 lidded) | 55×45 mm × **2 mm** (covers the die+HBM package), centred |
| IHS (control) | 56×56 mm × 3 mm, centred (single 40×40 die) |
| Fusion | IHS box overlaps 0.5 mm into the solid plate floor (watertight union) |

**Loads.** Preset rects come verbatim from `presets.ts` (`buildThreadripper`, `buildA100Variant`),
centred on the plate:

- **Threadripper primary (XOC operating rule, 150 W per 8-core CCD):** the preset CCD fraction is
  0.10625 of total, so `build(1411.76 W)` scales every CCD to **150 W**; the IO die rides its existing
  15 % preset fraction = **211.8 W** (total 1411.8 W). *IO assumption stated explicitly:* holding the
  preset fraction makes the IO die deliberately high (211.8 W); this only inflates cross-source
  coupling slightly and does **not** affect any CCD's per-source contact ΔT (linear in that CCD's own
  flux). The 96-core / ~2000 W regime is addressed by the scaling argument in §9, not a faked 12-CCD
  layout.
- **Threadripper baseline (spec-TDP contrast):** `build(280 W)` (IO 42 W, CCD 29.75 W each).
- **A100 lidded:** `build(400 W)` → GPU die 340 W, six HBM 10 W each; the shipped `a100-lidded` stacks.
- **Control:** single 40×40 mm die, 300 W.

**Stack decomposition** (recomputed from the provenanced `contactMaterials` table; the layer sum matches
the shipped preset R″ **exactly** — `stackCheck` all `true`):

| Stack | TIM1 | IHS | TIM2 | full R″ (K·mm²/W) |
|---|---|---|---|---|
| Threadripper (indium/3 mm Cu/Kryonaut) | 1.163 | 7.692 | 4.000 | **12.855** |
| A100 lidded die (PTM7950/2 mm Cu/Kryonaut) | 5.882 | 5.128 | 4.000 | **15.011** |
| A100 lidded HBM (PTM7950 thick/2 mm/Kryonaut) | 17.647 | 5.128 | 4.000 | **26.775** |
| Control (Kryonaut/3 mm Cu/Kryonaut) | 4.000 | 7.692 | 4.000 | 15.692 |

---

## 3. Comparison framework

For each source, at each h:

- **LUMPED (shipped, run not re-derived):** flat plate + per-source `contactResistance = R″_full`.
  Read `contactSources[i].junctionTemp` = `TbaseAvg_flat + q″·R″_full·1e-6` = **Tj_lumped**.
- **REFERENCE:** composite + per-source `contactResistance = R″_TIM1` only. Then
  `contactSources[i].TbaseAvg` = the **IHS-underside temperature under the die**, and
  `junctionTemp` = that + `q'' \cdot R''_{TIM1}` (TIM1 physically sits at the die footprint, before spreading).
  TIM2 is added back on top (the fused-copper composite omits its resistance) — **two ways**:
  - **pre-spread** (upper bound, = what lumped does): `q'' \cdot R''_{TIM2}` at die flux;
  - **post-spread** (lower bound): `(q'' / spreadRatio) \cdot R''_{TIM2}` over the enlarged footprint.

Two error measures are reported:

- **ΔTj_pre** = Tj_lumped − Tj_ref(TIM2 pre-spread). TIM2 cancels ⇒ this isolates **(a)+(b)+(c)**:
  IHS spreading + plate-constriction relief + IHS coupling. *Measured directly, no spread estimate.*
- **ΔTj_post** = Tj_lumped − Tj_ref(TIM2 post-spread) = ΔTj_pre + the TIM2-position component **(d)**.

By identity, `\Delta T_{j,\text{pre}} = q'' \cdot R''_{IHS} - (T_{\text{ihs,underside}} - T_{baseAvg,flat})`: the lumped model charges the full
1-D IHS slab (`q'' \cdot R''_{IHS}`); reality charges only the measured underside-minus-base difference.

---

## 4. Discretisation convergence (control, h = 10 000, Tc = 300)

| dx | ref grid | ΔTj_pre | ΔTj_post |
|---|---|---|---|
| 2 mm | 30×30×6 | 1.091 | 1.274 |
| **1 mm** | 60×60×11 | 1.159 | 1.342 |
| 0.5 mm | 120×120×22 | 1.149 | 1.332 |

dx = 1 mm and 0.5 mm agree to **~0.01 K** (0.7 %); dx = 2 mm is off ~0.06 K (the 2 mm floor/channel is
under-resolved). **Working dx = 1 mm**; the discretisation error we ride is ≤ 0.01 K on a 1-K signal,
i.e. **≪ 1 %** and utterly negligible against the multi-K findings. Thin-lid check (A100 2 mm lid, which
is only 2 cells thick at dx = 1 mm): GPU-die ΔTj_post 2.508 (1 mm) vs 2.545 (0.5 mm) — 0.04 K, still
negligible; HBM 0.156 vs 0.152.

---

## 5. Analytic cross-check (Yovanovich / Muzychka-Culham-Yovanovich)

The MCY spreading resistance for an isoflux rectangular source (2a×2b) on a rectangular flux channel
(2c×2d, thickness t, k) with a uniform sink coefficient h was derived by separation of variables
(`mcy.mjs`) and **self-validated**:

- **1-D limit** (source = substrate ⇒ spreading vanishes): R_total = 34.340659 mK/W = R_1D exactly.
- **Half-space anchor** (small source, thick wide isothermal slab): Rs = 28.33 mK/W vs the classic
  isoflux-square 0.4787/(kL) = 30.69 mK/W (8 %).

**Matched-BC mesh cross-check** (`analytic-mesh.mjs`): a standalone copper slab with an isoflux 40×40 die
on the bottom and a uniform-h plenum sink on top, adiabatic sides (an enclosed plenum carved via an
inverted-winding box; `internalChannels` gives adiabatic sides for free) — i.e. the *exact* MCY boundary
condition, meshed by the shipped engine:

| h (W/m²K) | R meshed (die→coolant) | R MCY analytic | ratio |
|---|---|---|---|
| 2 000 | 126.1 mK/W | 173.9 mK/W | 0.725 |
| 10 000 | 39.73 mK/W | 43.26 mK/W | **0.918** |
| 30 000 | 18.23 mK/W | 19.08 mK/W | **0.955** |
| 100 000 | 8.61 mK/W | 9.29 mK/W | 0.926 |

In the spreading-dominated regime (h ≥ 10 000) the meshed reference matches Yovanovich within
**5–9 %**. The low-h outlier (0.725) is fully understood: the plenum's wetted surface (6264 mm²) is
~2× the analytic single-face sink area (3136 mm²), so when convection dominates the mesh removes heat
over more area — a boundary-area artefact of the cross-check rig, **not** a spreading error (spreading is
conduction, h-independent). Conclusion: **the reference solver's spreading physics is Yovanovich-credible.**

Separately, the composite interface flux (control, h = 10 000) sums to **300.00 W** (energy conservation)
and gives a measured effective spread footprint A_eff = 2484 mm² vs A_die = 1600 mm² ⇒ **spread ratio
1.55** for a 40 mm die through 3 mm Cu — physically sensible and slightly *larger* than the geometric
45°-cone estimate (1.32) used for the TIM2 bracket, so the TIM2-position component reported below is a
**conservative lower bound**.

---

## 6. Error tables (ΔTj = lumped − reference, K)

### 6.1 Threadripper — 150 W/CCD primary (XOC)

| h | source | ΔTj_pre | ΔTj_post | Tj_lumped | Tj_ref(post) |
|---|---|---|---|---|---|
| 2 000 | worst CCD | 15.7 … 19.6 | **20.3 … 24.2** | 432.5 | 408.4 |
| 2 000 | IO die | 8.76 | 9.64 | 408.8 | 400.1 |
| 10 000 | worst CCD | 14.5 … 15.7 | **19.0 … 20.3** | 364.6 | 344.3 |
| 10 000 | IO die | 4.14 | 5.02 | 338.9 | 334.8 |
| 30 000 | worst CCD | 12.4 … 12.8 | **16.9 … 17.3** | 343.9 | 326.5 |
| 30 000 | IO die | 1.56 | 2.44 | 321.9 | 320.4 |
| 30 000 (Tc=80) | worst CCD | 12.4 … 12.8 | **16.9 … 17.3** | 123.9 | 106.5 |

*(range across the 8 CCDs = position-dependent coupling; "worst" is the most-crowded central column.)*

### 6.2 Threadripper — 280 W spec-TDP baseline (footnote)

| h | worst CCD ΔTj_post | IO die ΔTj_post |
|---|---|---|
| 2 000 | 4.02 … 4.79 | 1.91 |
| 10 000 | 3.77 … 4.02 | 1.00 |
| 30 000 | 3.36 … 3.44 | 0.48 |

### 6.3 A100 lidded 400 W · Control 300 W

| Case | source | h=2 000 | h=10 000 | h=30 000 |
|---|---|---|---|---|
| A100 | GPU die ΔTj_post | 3.35 | 2.51 | 1.74 |
| A100 | HBM ΔTj_post | 0.09 … 0.69 | 0.14 … 0.33 | 0.15 … 0.21 |
| Control | die ΔTj_post | 1.75 | 1.34 | 0.97 |

---

## 7. TIM2-position finding (mechanism d)

The lumped model charges TIM2 at **die flux**; physically TIM2 sits below the IHS and sees the
**spread** flux. The overstatement per source (geometric-cone spread estimate; conservative per §5):

| Source | q″·R″_TIM2 (lumped) | post-spread | TIM2 component |
|---|---|---|---|
| Threadripper CCD @150 W | 7.14 K | 2.60 K | **4.55 K** |
| Threadripper IO @211 W | 2.13 K | 1.25 K | 0.88 K |
| A100 GPU die | 1.59 K | 1.23 K | 0.36 K |
| A100 HBM | 0.47 K | 0.23 K | 0.24 K |
| Control die | 0.75 K | 0.57 K | 0.18 K |

For a CCD the TIM2 component alone is **4.6 K** (geometric estimate) and up to **~7.0 K** if the flux
spreads to the full lid footprint (spread ratio → 53×). So the CCD total error at h = 10 000 brackets
**[15.7 K (pre-TIM2, exact) … 22.7 K (TIM2 at full-lid spread)]**, best estimate ≈ 20 K. **TIM2 position
is a first-order (>0.5 K), multi-kelvin effect at XOC flux** — a decorated TIM2 must be corrected
post-spread, not left at die flux.

---

## 8. Cross-source coupling through the IHS (mechanism c)

Designated source at full power, then neighbours off; the neighbour-driven temperature rise on the
designated die (composite = IHS+plate path, flat = plate-only path):

| Case (h=10 000) | designated | coupling (composite) | coupling (flat) | **extra from IHS** |
|---|---|---|---|---|
| Threadripper 150 W/CCD | central CCD | 13.22 K | 11.01 K | **+2.21 K** |
| A100 400 W | HBM (beside die) | 7.81 K | 7.01 K | +0.80 K |
| A100 400 W | GPU die | 1.28 K | 1.16 K | +0.12 K |

The lid adds **~2.2 K** of cross-talk to a central CCD that the lumped decoration cannot represent. This
is a *component within* ΔTj (it raises the reference underside temperature, partially offsetting the
spreading benefit — which is why ΔTj_pre for a CCD, 15.7 K, is even *larger* than the fictitious 1-D IHS
charge `q'' \cdot R''_{IHS}` = 13.7 K: the spreading relief of the plate constriction more than pays for the extra
2 mm of copper). For the **low-flux A100 HBMs**, the IHS coupling from the hot GPU die actually
**outweighs** their tiny own spreading, driving ΔTj_pre slightly **negative** (−0.1 K) — the one place the
lumped model is anti-conservative, but only by tenths of a kelvin.

**96-core / ~2000 W scaling.** The preset is 8-CCD, so no 12-CCD geometry was faked. Two facts carry the
result: (i) conduction is linear in source power ⇒ the **per-source** contact error at 150–166 W/CCD is
unchanged by adding CCDs (each CCD's ΔTj is set by its own flux); (ii) cross-source coupling **grows with
neighbour count and total neighbour power**. The 8-CCD measurement bounds it: a central CCD picks up
+2.2 K of *extra IHS coupling* from 7 neighbours + IO at 1412 W. A 12-CCD / 2000 W lid packs more,
closer neighbours, so the extra-IHS-coupling term scales up roughly with (neighbour power)×(proximity) —
call it ≳ 3–4 K for a central die in a 96-core lid — which *reduces* the net overstatement slightly (it
offsets spreading) but does not change the sign or the order of magnitude: the lumped model still runs
15–20 K hot per CCD.

---

## 9. Findings — where lumped is fine, where it is biased, direction & mechanism

**Direction:** the lumped model **overstates** Tj almost everywhere (positive ΔTj) — it predicts a hotter
junction than reality. For a *pass/fail* validation that is the "safe" direction, but the magnitude
(15–24 K at XOC) makes a feasible design look infeasible and grossly mis-sizes the cooling requirement.

**Mechanism (the crux):** for a small high-power die under a big copper lid, the term `q'' \cdot R''_{IHS}`
(die-flux × 1-D slab resistance) is **almost entirely fictitious** — the heat spreads sideways through the
lid and barely traverses it at die flux. Charging a 150 W CCD 13.7 K for 3 mm of copper it mostly flows
*around* is the single biggest error; the plate-constriction relief (~2 K) and TIM2-at-die-flux (~4.6 K)
compound it. These three terms are the exact identity
`ΔTj_post = q″·R″_IHS + (T_flat − T_underside) + TIM2_component = 13.74 + 1.97 + 4.54 = 20.25 K`
(worst CCD, h = 10 000). *Do not subtract the §8 coupling from this sum:* the middle relief term
(+1.97 K) is measured on the all-sources-on field, so it is already **net of** the +2.2 K IHS coupling
(pure single-source relief is ~2.9–4.2 K depending on CCD position, of which coupling eats ~2.2 K) —
re-subtracting coupling would double-count it and give 18.1 K, not the measured 20.3 K.

**Regime map** (tolerance = 0.5 K):

| Regime | ΔTj | Lumped verdict |
|---|---|---|
| **Bare-die packages** (no lid — e.g. real A100 SXM4 default) | 0 (exact by construction) | **Fine — keep the shipped path** |
| Low-flux sub-dies under a lid (A100 HBM, q″ ≈ 0.12 W/mm²) | ≤ 0.3–0.7 K | Fine (and slightly anti-conservative) |
| Any moderate die under a lid, q″ ≳ 0.1 W/mm² (control, A100 die, TR@280 W) | 1–5 K | **Biased — exceeds tolerance** |
| High-flux die under a lid at XOC power (TR CCD @150 W, q″ = 1.8 W/mm²) | **17–24 K** | **Grossly biased** |

The break-even flux is low: a die under a lid crosses 0.5 K once q″ ≳ 0.06–0.09 W/mm², i.e. for
essentially **any real compute die** (which run 0.2–2 W/mm²). Only genuinely bare-die packages and
passive/low-power sub-dies stay inside tolerance.

**Fixed-h caveat (honest).** At CCD flux (~1.8 MW/m²) a *real* two-phase coolant h is itself
flux-dependent (CHF, film-boiling), so a single fixed h across all cases is not physically
self-consistent at the high-flux end. But the lumped-vs-meshed comparison is run at the **same** h on
both sides, so it stays apples-to-apples for the *spreading* question; ΔTj is a property of the die→plate
conduction stack, which the coolant BC only weakly modulates (ΔTj falls from 24→17 K as h rises
2 000→30 000, and is Tc-independent).

---

## 10. Feasibility & design recommendation

**This memo already proves feasibility:** the reference here *is* a copper-IHS mesh augmentation run
through the shipped voxeliser + FDM with **zero solver changes**, and it is validated (§2.2 1-D, §5
Yovanovich, §4 convergence). The three options from the brief:

### Recommended — Option (A): procedural IHS-slab mesh augmentation

A **Plate Lab "IHS / lid" control** (thickness + footprint, or "seed from package") that augments the
loaded mesh with a fused copper slab, plus lidded load presets (Threadripper, A100-lidded) that carry it.
The IHS term **moves out of the R″ decoration and into the mesh**; TIM1 stays a full die-flux decoration;
TIM2 becomes a **post-spread** decoration.

- **Per-source junction decoration in the composite case should read:**
  `Tj = T_die_underside(composite) + q″·R″_TIM1·1e-6 + (q″ / spreadRatio)·R″_TIM2·1e-6`,
  where `T_die_underside` is the mean base T under the die on the composite (**already** computed by the
  α `contactSources` machinery when the die rect carries R″_TIM1), and `spreadRatio = A_eff/A_die` from
  the solved interface flux (`A_{eff} = (\Sigma q)^2 / \Sigma q^2`, deterministic — demonstrated in `run.mjs::interfaceSpread`,
  energy-balanced to 300.00 W). If a deterministic A_eff is judged too subtle for v1, ship the geometric
  cone `(w+2t)(d+2t)` clamped to the lid area (conservative per §5) and bracket in the UI.
- **UI surface:** the existing β "stack calculator" already knows the IHS thickness/k — that term feeds
  the mesh-augmentation control instead of `composeContactResistance`. TIM1/TIM2 stay in the calculator as
  decorations.
- **Bare-die stays on the shipped path** (exact): the lid control is opt-in, so the A100 SXM4 default and
  every current golden are untouched.
- **Determinism / golden impact:** the composite is a *larger mesh through the same deterministic
  voxeliser + FDM* — no new solver arithmetic. Cost: new goldens for the lidded presets and an
  engine-version bump for the composite-case decoration formula (TIM1 + post-spread TIM2 replaces
  full-stack R″). The α "absent ⇒ byte-identical" discipline holds — a plate with no lid seed is
  byte-unchanged.
- **Native mirror:** the slab augmentation is pure geometry (mirrors trivially, like the sample-plate
  generators already do); the decoration-formula change is a 1:1 expression port. No GPU/Vulkan surface.
- **Risks:** (1) voxeliser seam at the slab/plate join — mitigated by the 0.5 mm solid-floor overlap,
  validated watertight (no `MESH_PARITY`, internal-void count preserved); (2) load-face semantics — the
  load correctly lands on the IHS underside (new z-min), validated; (3) the A_eff/spreadRatio definition
  needs pinning as a deterministic contract if used; (4) mesh cost — a 2–3 mm lid on an 8 mm plate adds
  ~30–45 % cells (fine at dx = 1 mm; the native mirror pays the same).

### Not needed for v1 — Option (B): interfacial-resistance plane in the FDM face conductances

A real solver change (resistive sheet in the face conductances) would spatially resolve TIM2's own
lateral variation. Option (A) with a post-spread TIM2 already captures ~18–19 K of the ~20 K CCD error
and *brackets* the TIM2 residual to ~1–2 K. **Recommend deferring (B)** unless the bracketed TIM2
residual proves to matter in practice — it carries golden/determinism churn (new face-conductance math,
cross-engine FP-parity gate) that (A) avoids entirely.

### Rejected — Option (C): do nothing

Ruled out: the lumped model is 3–5 K off at conventional TDP and **17–24 K off at the XOC power this
tool's users actually run** — far outside any useful validation tolerance.

---

## 11. Reproducibility

All numbers were produced this session by the scratch harness (cwd = worktree root, `PATH` prefixed with
`C:\Users\Administrator\tools\node`):

- `geom.mjs` — plate/composite/plenum mesh builders (plain JS; `sampleLikePlate` byte-matches the repo).
- `probe.mjs` — construction sanity (wetted-set equality, 1-D limit, voxel counts).
- `run.mjs` — the lumped-vs-reference sweep, interface flux, coupling, dx sweep → `results.json`.
- `mcy.mjs` / `analytic.mjs` / `analytic-mesh.mjs` — the MCY series, self-validation, matched-BC cross-check.
- `format.mjs` — the per-source tables above.

Engine access is read-only via `scripts/lib/loadEngine.mjs` (Vite module runner, `ws:false`). No engine
source, golden, or config was modified in this lane.

---

## 12. Verification

Independently reproduced by an adversarial verification pass (rig at `scratchpad/e5-memo-verify/` —
built fresh from this memo's *stated* §2.3 inputs with its own mesh builders and ΔTj driver, driving the
shipped engine; NOT this lane's scratch harness). Every headline number and the full mechanism
decomposition reproduced, most to the last digit: worst-CCD ΔTj_post 24.16 / 20.25 / 17.34 K
(h = 2 000/10 000/30 000), A100 die 3.35 / 2.51 / 1.74 K exact, IHS coupling +2.206 K, A_eff 2 484.0 mm²
(ratio 1.552), MCY cross-check ratios identical, dx table identical, bare-die formula limit bit-exact.
**0 BLOCKER / 0 MAJOR**; two MINOR doc findings — the §2.1 probe-slab footprint attribution and the §9
net-of-coupling framing — corrected in this revision. Verifier refinement: the §5 "5–9 %" MCY band
reproduces as 4.5–8.2 % (h = 30 000 is tighter than stated; worst 8.2 %).
