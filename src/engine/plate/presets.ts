/**
 * Load-map presets. Geometry is APPROXIMATE (public die-shot / package
 * dimensions, not vendor drawings) and clearly labeled as such. Power is
 * expressed as fractions of the total (fractions sum to 1); build(totalPower)
 * returns rects with power = fraction · totalPower.
 *
 * Rect coordinates are relative to the preset footprint's min corner (m).
 * The UI/tests are responsible for offsetting/scaling the footprint onto the
 * plate's bottom face.
 */
import type { HeatSourceRect, IhsBlockSpec, LoadPreset } from '../types';
import { composeContactResistance, contactMaterialById } from './contactMaterials';

// --- E5β/E8β default contact stacks (K·mm²/W) -------------------------------
// APPROXIMATE and public-datasheet-derived, exactly like the geometry above: k values come
// FROM the provenanced contactMaterials table (D-E5-3, cross-engine-gated); bond-line
// thicknesses are engineering estimates typical of the class, NOT measured. Starting points,
// not validation claims. The uniform preset deliberately carries NO stack (no real package).
// Native twin: presets.cpp composes the SAME layer lists through the same helper.
//
// E8β (D-E8-6): the lidded packages (Threadripper, A100-lidded) migrate to the MESHED
// representation — the Cu IHS/lid is now a mesh slab (`LoadPreset.ihsBlock`, augmented into the
// grid by the solver), so each on-slab source carries the SPLIT TIMs `tim1R` (die→IHS) and
// `tim2R` (IHS→plate) instead of the single lumped `contactResistance`; the slab conduction the
// old lumped `t/k·1e3` IHS term stood in for is now solved (D-E8-1/4). The A100 BARE-DIE preset
// keeps the lumped `contactResistance` (no lid — nothing to mesh).
const kOf = (id: string): number => {
  const m = contactMaterialById(id);
  return m ? m.kWmK : NaN; // a bad id surfaces loudly in the preset tests' exact pins
};

/** One TIM bond line's split areal resistance (K·mm²/W) = t/k·1e3, composed from the gated table
 * (identical arithmetic + native twin as the lumped compose — cross-engine value identity). */
const timSplitR = (thicknessMm: number, id: string): number =>
  composeContactResistance([{ thicknessMm, kWmK: kOf(id) }]);

/** Threadripper MESHED package (D-E8-6): a 3 mm Cu IHS lid (the mesh slab, `TR_IHS`) between an
 * indium solder-TIM1 (0.1 mm) below the die and a Kryonaut paste TIM2 (0.05 mm) above the plate.
 * One lid — the same split TIMs for the IO die and every CCD; the slab is solved, not lumped. */
const TR_TIM1_R = timSplitR(0.1, 'indium-solder'); // ≈ 1.16 K·mm²/W (die→IHS)
const TR_TIM2_R = timSplitR(0.05, 'tg-kryonaut'); //  4.00 K·mm²/W (IHS→plate)

/** A100 BARE-DIE stack (Gate-β review data MINOR-1, corrected 2026-07-16): the real GA100
 * package (SXM4 and PCIe) has NO lid — the cold plate contacts the exposed die and HBM stacks
 * directly through TIM. Phase-change pad only: die 0.05 mm bond line; HBM 0.15 mm (the die is
 * taller than the HBM stacks, so the pad fills a larger gap there — hence HBM's higher R″,
 * the D-E5-4 per-source contract in action). Stays LUMPED (no lid to mesh). */
const A100_DIE_CONTACT_R = composeContactResistance([
  { thicknessMm: 0.05, kWmK: kOf('honeywell-ptm7950') },
]); // ≈ 5.88 K·mm²/W
const A100_HBM_CONTACT_R = composeContactResistance([
  { thicknessMm: 0.15, kWmK: kOf('honeywell-ptm7950') },
]); // ≈ 17.65 K·mm²/W

/** A100 LIDDED MESHED variant (D-E8-6): the bare-die phase-change pad (TIM1: die 0.05 / HBM
 * 0.15 mm) below a 2 mm Cu lid (the mesh slab, `A100_IHS` — a literal 2 mm, NOT the 3 mm
 * defaultIhs) and a Kryonaut paste TIM2 (0.05 mm) second interface. Split TIMs; the slab is
 * solved. Public-datasheet-derived and APPROXIMATE exactly like the bare-die default, NOT a
 * validated stack; models lidded/retrofit modules. The real GA100 SXM4/PCIe package is bare-die
 * (the default preset) — this is the opt-in alternative. */
const A100_LIDDED_DIE_TIM1_R = timSplitR(0.05, 'honeywell-ptm7950'); // ≈ 5.88 (die→lid)
const A100_LIDDED_HBM_TIM1_R = timSplitR(0.15, 'honeywell-ptm7950'); // ≈ 17.65 (HBM→lid)
const A100_LIDDED_TIM2_R = timSplitR(0.05, 'tg-kryonaut'); //           4.00 (lid→plate)

// --- Threadripper-style layout constants (m) --------------------------------
const TR_W = 0.0754;
const TR_D = 0.0585;
const TR_IO_W = 0.0248;
const TR_IO_D = 0.016;
const TR_CCD_W = 0.008;
const TR_CCD_D = 0.0105;
const TR_CCD_GAP = 0.0015;
const TR_COL_OFFSET = 0.0184; // column x-centers at footprint center ± this
const TR_IO_FRACTION = 0.15;
const TR_CCD_FRACTION = (1 - TR_IO_FRACTION) / 8; // 0.10625 each

/** Split-TIM contact fields for a meshed on-slab source (the two never mix with a lumped R″). */
const TR_CONTACT: Pick<HeatSourceRect, 'tim1R' | 'tim2R'> = { tim1R: TR_TIM1_R, tim2R: TR_TIM2_R };

function buildThreadripper(totalPower: number): HeatSourceRect[] {
  const rects: HeatSourceRect[] = [
    {
      x: (TR_W - TR_IO_W) / 2,
      y: (TR_D - TR_IO_D) / 2,
      w: TR_IO_W,
      d: TR_IO_D,
      power: TR_IO_FRACTION * totalPower,
      label: 'IO die',
      ...TR_CONTACT,
    },
  ];
  const colCenters = [TR_W / 2 - TR_COL_OFFSET, TR_W / 2 + TR_COL_OFFSET];
  const pitch = TR_CCD_D + TR_CCD_GAP;
  const yStart = (TR_D - (4 * TR_CCD_D + 3 * TR_CCD_GAP)) / 2;
  let n = 0;
  for (const cx of colCenters) {
    for (let row = 0; row < 4; row++) {
      n++;
      rects.push({
        x: cx - TR_CCD_W / 2,
        y: yStart + row * pitch,
        w: TR_CCD_W,
        d: TR_CCD_D,
        power: TR_CCD_FRACTION * totalPower,
        label: `CCD${n}`,
        ...TR_CONTACT,
      });
    }
  }
  return rects;
}

/** sTR5-class Cu IHS lid: 3 mm thick over the FULL Threadripper package footprint (preset-local
 * origin), so every on-slab die/CCD lands strictly inside it with margin (D-E8-2 coverage). */
const TR_IHS: IhsBlockSpec = { x: 0, y: 0, w: TR_W, d: TR_D, thicknessMm: 3 };

// --- A100-style layout constants (m) -----------------------------------------
const A100_W = 0.055;
const A100_D = 0.045;
const A100_DIE_W = 0.026;
const A100_DIE_D = 0.033;
const A100_HBM_W = 0.00775;
const A100_HBM_D = 0.011;
const A100_GAP = 0.001;
const A100_DIE_FRACTION = 0.85;
const A100_HBM_FRACTION = (1 - A100_DIE_FRACTION) / 6; // 0.025 each

// Shared A100 geometry (die + 6 HBM); the two variants differ ONLY in the seeded contact fields,
// so the layout literals live here once and both builders pass their own die/HBM contact — a
// lumped `{ contactResistance }` (bare-die) or split `{ tim1R, tim2R }` (lidded meshed).
type ContactFields = Pick<HeatSourceRect, 'contactResistance' | 'tim1R' | 'tim2R'>;

function buildA100Variant(
  totalPower: number,
  dieContact: ContactFields,
  hbmContact: ContactFields,
): HeatSourceRect[] {
  const dieX = (A100_W - A100_DIE_W) / 2;
  const dieY = (A100_D - A100_DIE_D) / 2;
  const rects: HeatSourceRect[] = [
    {
      x: dieX,
      y: dieY,
      w: A100_DIE_W,
      d: A100_DIE_D,
      power: A100_DIE_FRACTION * totalPower,
      label: 'GPU die',
      ...dieContact,
    },
  ];
  const leftX = dieX - A100_GAP - A100_HBM_W;
  const rightX = dieX + A100_DIE_W + A100_GAP;
  const pitch = A100_HBM_D + A100_GAP;
  const yStart = (A100_D - (3 * A100_HBM_D + 2 * A100_GAP)) / 2;
  let n = 0;
  for (const hx of [leftX, rightX]) {
    for (let row = 0; row < 3; row++) {
      n++;
      rects.push({
        x: hx,
        y: yStart + row * pitch,
        w: A100_HBM_W,
        d: A100_HBM_D,
        power: A100_HBM_FRACTION * totalPower,
        label: `HBM${n}`,
        ...hbmContact,
      });
    }
  }
  return rects;
}

const buildA100 = (totalPower: number): HeatSourceRect[] =>
  buildA100Variant(
    totalPower,
    { contactResistance: A100_DIE_CONTACT_R },
    { contactResistance: A100_HBM_CONTACT_R },
  );
const buildA100Lidded = (totalPower: number): HeatSourceRect[] =>
  buildA100Variant(
    totalPower,
    { tim1R: A100_LIDDED_DIE_TIM1_R, tim2R: A100_LIDDED_TIM2_R },
    { tim1R: A100_LIDDED_HBM_TIM1_R, tim2R: A100_LIDDED_TIM2_R },
  );

/** A100-lidded Cu lid: 2 mm thick over the FULL A100 package footprint (preset-local origin). */
const A100_IHS: IhsBlockSpec = { x: 0, y: 0, w: A100_W, d: A100_D, thicknessMm: 2 };

export const loadPresets: LoadPreset[] = [
  {
    id: 'uniform',
    name: 'Uniform die 40×40',
    description: 'One uniform 40 × 40 mm heat source covering the whole footprint.',
    footprintW: 0.04,
    footprintD: 0.04,
    build: (totalPower) => [{ x: 0, y: 0, w: 0.04, d: 0.04, power: totalPower, label: 'die' }],
  },
  {
    id: 'threadripper',
    name: 'AMD Threadripper-style (8 CCD + IO die)',
    description:
      'Approximate sTR5-class layout: central 24.8 × 16 mm IO die (15% of power) flanked by two ' +
      'columns of four 8 × 10.5 mm CCDs (10.625% each). Geometry is approximate; seeds a MESHED ' +
      '3 mm Cu IHS lid (solved, not lumped) with split solder-TIM1 / Kryonaut-TIM2 interfaces. ' +
      'Default power 1400 W (≈ 148.75 W/CCD, the user operating point) vs the 280 W spec-TDP ' +
      'baseline, approximate.',
    footprintW: TR_W,
    footprintD: TR_D,
    build: buildThreadripper,
    defaultPower: 1400,
    ihsBlock: TR_IHS,
  },
  {
    id: 'a100',
    name: 'NVIDIA A100-style (die + 6 HBM, bare die)',
    description:
      'Approximate SXM4-class layout: central 26 × 33 mm die (85% of power) with three 7.75 × 11 mm ' +
      'HBM stacks per side (2.5% each). Geometry is approximate; seeds R″ for bare-die TIM contact ' +
      '(phase-change pad, no lid) — the real SXM4 package, approximate.',
    footprintW: A100_W,
    footprintD: A100_D,
    build: buildA100,
  },
  {
    id: 'a100-lidded',
    name: 'NVIDIA A100-style (die + 6 HBM, lidded)',
    description:
      'Approximate SXM4-class layout: central 26 × 33 mm die (85% of power) with three 7.75 × 11 mm ' +
      'HBM stacks per side (2.5% each). Geometry is approximate; seeds a MESHED 2 mm Cu lid (solved, ' +
      'not lumped) with a phase-change pad TIM1 / Kryonaut TIM2 split, approximating lidded/retrofit ' +
      'modules, public-datasheet-derived, approximate.',
    footprintW: A100_W,
    footprintD: A100_D,
    build: buildA100Lidded,
    ihsBlock: A100_IHS,
  },
];
