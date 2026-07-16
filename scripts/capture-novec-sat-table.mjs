#!/usr/bin/env node
/**
 * E7ε embedded Novec 649 BathSatTable — REPRODUCIBLE provenance capture (D-E7-23 rev; ε-review
 * contracts NOTE#5). The committed node arrays in `src/engine/plate/bath/bathSatTable.ts` (and
 * their byte-mirror `native/libs/plate/src/bath_sat_table.cpp`) are claimed to be CoolProp 6.6.0
 * HEOS `PropsSI` outputs at the 7 tabulated pressures. This script RE-DERIVES every value from
 * the repo's own CoolProp WASM and compares EXACTLY (===): same build ⇒ identical doubles, so
 * any mismatch means the committed table has drifted from its cited source.
 *
 * Also re-verifies the descope facts: transport (μ, k) and surface tension σ are UNAVAILABLE for
 * Novec649 in this build (which is why those columns are zero and Zuber CHF / chfRatio is absent
 * on the Novec golden, D-E7-21).
 *
 * Read-only: prints the captured values at full precision, writes nothing.
 * Exit 0 iff the committed table is byte-reproduced.
 *
 * Run: node scripts/capture-novec-sat-table.mjs
 */
import { loadModule, closeEngine } from './lib/loadEngine.mjs';

const FLUID = 'Novec649';

async function main() {
  const propsMod = await loadModule('src/engine/props/index.ts');
  const props = await propsMod.getProps();
  const tableMod = await loadModule('src/engine/plate/bath/bathSatTable.ts');
  const committed = tableMod.bathSatTableFor(FLUID);
  if (!committed) throw new Error('bathSatTableFor("Novec649") returned null');

  let ok = true;
  const check = (cond, msg, detail = '') => {
    if (!cond) {
      ok = false;
      console.error(`  MISMATCH: ${msg}${detail ? ` (${detail})` : ''}`);
    }
  };

  // Scalars.
  const pcrit = props.Pcrit(FLUID);
  const tcrit = props.Tcrit(FLUID);
  const molar = props.props('M', 'P', 101325, 'Q', 0, FLUID); // kg/mol
  console.log(`CoolProp 6.6.0 HEOS capture for ${FLUID}:`);
  console.log(`  Pcrit = ${pcrit} Pa   (committed ${committed.Pcrit})`);
  console.log(`  Tcrit = ${tcrit} K    (committed ${committed.Tcrit})`);
  console.log(`  M     = ${molar} kg/mol (committed ${committed.molarMass})`);
  check(pcrit === committed.Pcrit, 'Pcrit', `captured ${pcrit} vs committed ${committed.Pcrit}`);
  check(tcrit === committed.Tcrit, 'Tcrit', `captured ${tcrit} vs committed ${committed.Tcrit}`);
  check(molar === committed.molarMass, 'molarMass', `captured ${molar} vs committed ${committed.molarMass}`);

  // Per-node saturation columns (pure fluid ⇒ Tbubble = Tdew = Tsat).
  const cols = [
    ['Tsat', 'T', 0, (t, i) => t.Tdew[i]],
    ['rhoF', 'D', 0, (t, i) => t.rhoF[i]],
    ['rhoG', 'D', 1, (t, i) => t.rhoG[i]],
    ['hF', 'H', 0, (t, i) => t.hF[i]],
    ['hG', 'H', 1, (t, i) => t.hG[i]],
    ['cpF', 'C', 0, (t, i) => t.cpF[i]],
  ];
  const P = Array.from(committed.P);
  console.log(`  nodes: [${P.join(', ')}] Pa`);
  for (let i = 0; i < P.length; i++) {
    console.log(`  P = ${P[i]} Pa:`);
    for (const [label, output, Q, committedAt] of cols) {
      const captured = props.props(output, 'P', P[i], 'Q', Q, FLUID);
      const expected = committedAt(committed, i);
      console.log(`    ${label} = ${captured}`);
      check(
        captured === expected,
        `${label} @ ${P[i]} Pa`,
        `captured ${captured} vs committed ${expected}`,
      );
    }
    // Tbubble ≡ Tdew (pure fluid): the committed table stores the same array twice.
    check(committed.Tbubble[i] === committed.Tdew[i], `Tbubble==Tdew @ ${P[i]} Pa`);
    // Transport + σ: UNAVAILABLE in this build ⇒ the committed zeros are honest (props() throws
    // on NaN, so an exception IS the "unavailable" signal).
    for (const [label, output] of [['muF', 'V'], ['kF', 'L'], ['sigma', 'I']]) {
      let available = true;
      try {
        available = Number.isFinite(props.props(output, 'P', P[i], 'Q', 0, FLUID));
      } catch {
        available = false;
      }
      check(!available, `${label} @ ${P[i]} Pa expected UNAVAILABLE`, 'the zeroed column would be dishonest');
      check(
        (label === 'muF' ? committed.muF[i] : label === 'kF' ? committed.kF[i] : committed.sigma[i]) === 0,
        `committed ${label} @ ${P[i]} Pa is 0`,
      );
    }
  }

  console.log(
    ok
      ? '\nPROVENANCE REPRODUCED — the committed table IS the CoolProp 6.6.0 capture (exact doubles).'
      : '\nPROVENANCE FAILED — the committed table has drifted from its cited source.',
  );
  return ok ? 0 : 1;
}

let code = 1;
try {
  code = await main();
} catch (err) {
  console.error('capture-novec-sat-table failed:', err && err.stack ? err.stack : err);
  code = 1;
} finally {
  await closeEngine();
}
process.exit(code);
