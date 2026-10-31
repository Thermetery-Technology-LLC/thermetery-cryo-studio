# E16 representative Uniform baseline workloads

Recorded 2026-10-31 (Asia/Shanghai). These three small legacy Uniform workloads establish inputs
and observed outputs for future method comparisons and eta preparation. They are not accepted
performance budgets, mesh-convergence evidence, measured physical validation or an Adaptive speedup
claim. None of the designs or lowered inputs contains `discretization`. No window or GPU backend
was created.

## Workloads and observations

| ID | Physical workload | Grid; solid unknowns | Power; maximum temperature | Process wall time | Sampled peak working-set lower bound |
| --- | --- | --- | --- | --- | --- |
| U1 `uniform-simple` | Existing `plate-e0-sample-200w` golden workload mechanically expressed as v5 design: copper sample plate, one underside rectangle, prescribed internal-wall cooling at 250 K and 5000 W/(m²·K); no coolant march. | 60 × 60 × 8; 23,200 | 200 W; 261.863507 K | 44.2751 ms | 15,339,520 bytes; 1 sample |
| U2 `uniform-channels` | Existing `plate-e13-loop-2x1.design.json` station template via plain `--run-plate`: one 120 W rectangle, five internal channels, manual R134a at 300 kPa, inlet quality 0.2 and total flow 0.01 kg/s. Its loop card is not executed by this command. | 60 × 60 × 8; 23,200 | 120 W; 280.481265 K | 298.7223 ms | 25,513,984 bytes; 18 samples |
| U3 `uniform-component-contact` | Existing E14 component-authoring design and assembly STL: copper plate, imported silicon source component, interface/TIM, local heat region and top-face load. | 60 × 60 × 10; 29,600 | 130 W; 273.545207 K | 54.1253 ms | 18,493,440 bytes; 3 samples |

All use 1 mm voxels and one requested CPU thread. U1/U2 use the procedural 60 × 60 × 8 mm plate
in `native/libs/plate/src/sample.cpp`: five **straight rectangular** 56 × 5 × 4 mm cavities,
not curved channels. Both export 80 triangles. U3 exports a 12-triangle plate mesh plus separately
resolved source-component geometry; its combined grid starts at z = −2 mm and has 36,000 cells,
versus 28,800 for U1/U2. Exact float32 bounds and arrays are retained locally, rather than rounded
to nominal dimensions.

All commands exited 0 with `ok=true`. U1 had no warnings. U2 retained informational
`CORRELATION_RANGE` (the shipped correlation is disclosed as extrapolated); U3 retained
informational `LOAD_FACE_UNWETTED` (100 loaded faces excluded from cooling). These are part of
the baseline, not new applicability evidence. Energy relative errors were 0.00000000212736,
0.00000454151 and 0.0000000856174 respectively. U2 reported five channels, four outer iterations
and convergence, with duty 119.999455 W. U3 placed all 100 W in 800 component cells; the 60 W local
region is part of that body's total and the separate top load adds 30 W. Its contact readout was
`p1-in-matrix`, interface drop 4.374999 K. No independent energy/contact certification is inferred.

## Reproduction from the repository root

Artifacts live under git-ignored `native/build/dev-w64devkit/e16-baseline/`. Create that directory.
Generate U1's design by executing this JavaScript with Node from the repository root; this is a
representation adapter for an existing workload, with no golden-fixture regeneration:

```javascript
const fs = require('fs');
const source = JSON.parse(fs.readFileSync('validation/golden/cases/plate-e0-sample-200w.json', 'utf8')).input;
const design = {version:5,app:'cryo-studio',nodes:[],edges:[],plate:{
  material:source.material,hCoolant:source.hCoolant,TcoolantMode:'manual',
  TcoolantManual:source.Tcoolant,wettedMode:source.wettedMode,voxelSize:source.voxelSize,
  load:source.load,meshName:'Sample cold plate (procedural)',
  meshImport:{loadFace:'-z',center:false,hiddenBodies:[]},
  channels:{enabled:false,source:'manual'}}};
fs.mkdirSync('native/build/dev-w64devkit/e16-baseline', {recursive:true});
fs.writeFileSync('native/build/dev-w64devkit/e16-baseline/uniform-simple.design.json',
  JSON.stringify(design,null,2)+'\n');
```

```powershell
$exe = './native/build/dev-w64devkit/apps/cryostudio/cryostudio.exe'
$out = './native/build/dev-w64devkit/e16-baseline'
& $exe --open "$out/uniform-simple.design.json" --plate-use-sample --run-plate --plate-backend cpu --cpu-threads 1 --dump-plate-json "$out/uniform-simple.json"
& $exe --open native/tests/fixtures/plate-e13-loop-2x1.design.json --plate-use-sample --run-plate --plate-backend cpu --cpu-threads 1 --dump-plate-json "$out/uniform-channels.json"
& $exe --open native/tests/fixtures/plate-e14-component-authoring.design.json --import-stl native/tests/fixtures/plate-e14-component-assembly.stl --accept-legacy-bindings --save-plate-project "$out/uniform-component-contact.project.design.json" --check-input-vs-lower --run-plate --plate-backend cpu --cpu-threads 1 --dump-plate-json "$out/uniform-component-contact.json"
```

The E14 fixture predates geometry-binding review. `--accept-legacy-bindings` deliberately accepts
that known fixture's component association after import; this does not authorize accepting revised
CAD. U3 reported `check-input-vs-lower = MATCH` and saved an embedded geometry-version-1 project
with `imported=true`, source STL name, raw positions, component names and no unresolved bindings.
To reopen that saved project, use `--open <saved-project> --check-input-vs-lower --run-plate --plate-backend cpu --cpu-threads 1 --dump-plate-json <output>`
without reimport or `--plate-use-sample`. That reopen is a next comparison, not an additional
measured run here. The import/binding procedure follows
`native/apps/cryostudio/component_authoring_e2e.cmake`.

## Exact identities

SHA-256 values below cover indicated file bytes. The executable was
`5c8cc298aa1dc3910ef4f72af7db35c6dde79b909d4dcbadc364c5a161bd8a35`; its hash was checked before/after each final run and stayed
identical. HEAD was `2bf8938ca36cf228c5275113aed060c5b3597997`, with in-progress app backend-contract DTO
work present and linked into this binary. Other in-progress adaptive operator sources are not
claims about the executed legacy solver. The executable hash pins the actual measured build;
HEAD alone does not. Later rebuilds are outside these observations.

| Source / generated design | SHA-256 |
| --- | --- |
| U1 source golden case | `bfb1af661c7d3e97acbe928de2b4bccce199db356ddb28072551b8116dc8897c` |
| U1 generated design | `0f032254143daf389abeee989db2c9732a9ce0494f91c6c850971e10da9e9579` |
| U2 committed design | `3375a7233f8a61eb9be23748ffa56b6d7910c64ebb34595a1100029dc403b388` |
| U3 committed design | `93eddcda520606c63918add22e5aaf92b4800b519292fc648684c1b6fcdcdfdd` |
| U3 assembly STL | `a2c797a6f5a58fe545ea805f53144545af2fc9c600b2a0713e7de21863c15143` |
| U3 saved embedded project | `76802378eeb91fbd8fcf847b21f098db93ebfec14f1cf3064065f6ccfce55e81` |
| Procedural source `sample.cpp` | `e0c65c001df44bf07758c91b07928e9dd221d36c8caa67c8873cf236bc449115` |

| Workload | Lowered input SHA-256 | Full CLI output SHA-256 |
| --- | --- | --- |
| U1 | `89e7f3d48188b0969c3bbeec45a683bfc0b57bd6ce874f207287ed33b6a9d56b` | `6a0ce1b29e5f4864f03c401542c343e4bcec9a38a471bca49276c724673a1075` |
| U2 | `d4cff61a4a73fcd8ab0e00abc004b625ae6bebd149c162ec01026fce514e65a8` | `3c22a6ecfa6921e3f133ba7d3a41282366afd39eaa513ef1b71738ff5ec4d9b5` |
| U3 | `29e7da620ac7d4988786eb8a5e476ce39997977d590e5fd260c3578266ca6c42` | `41236353bbd95412e35365177f289e3e5cc0374f5188bae0983d12b5dcdaa0e4` |

Input hashes use `<id>.input.json`: parse the CLI dump, serialize its `input` with Node 24
`JSON.stringify`, then append LF. Full-output hashes cover the executable's `<id>.json` exactly,
including its trailing LF. Geometry-container hashes below use
`JSON.stringify({mesh: input.mesh, sourceBodyComponents: input.sourceBodyComponents ?? []})`
plus LF, including resolved source-component triangles. Physical assignments are additionally
covered by the full input hash. Triangle-stream hashes encode `input.mesh.positions` as
consecutive little-endian float32 values in emission order.

| Workload | Geometry-container SHA-256 | Plate triangle stream SHA-256 |
| --- | --- | --- |
| U1 | `94534e0de60b422b152217605cab88b7997c97473b728e14dcbf6615b7a4a48f` | `64cd8b8aa731d51c8986990c2b82d03060fd83951e8d3fe1832105b9e238779b` |
| U2 | `94534e0de60b422b152217605cab88b7997c97473b728e14dcbf6615b7a4a48f` | `64cd8b8aa731d51c8986990c2b82d03060fd83951e8d3fe1832105b9e238779b` |
| U3 | `175d8747fcdf8144d221b0102ee05aacac6e34e50a33797dafbf1c759b558c8a` | `57cce59ad659c5c3d9d6a1d3d964897dd6d928e6b5b4a1c48b582bb6ec2b4bef` |

Local artifacts retain `<id>.geometry.json`, `<id>.mesh.f32le`, `<id>.input.json`,
`<id>.result.json`, full CLI dumps, stdout/stderr, U1 design, U3 embedded project,
`measurements.json`, `summary.json`, `environment.json` and `run-baselines.ps1`. They are local
evidence, not a new committed fixture family; regenerate them when the build directory is absent.

## Measurement limits and remaining representatives

Environment: Intel Core i9-13900K, 24 physical cores / 32 logical processors; Windows 11 IoT
Enterprise LTSC build 26100 (10.0.26100); 50,148,096 KiB visible memory. Local CMake Release build,
GCC 16.1.0 at `C:/cryo-toolchain/w64devkit/bin/g++.exe`, CoolProp ON; CPU thread count explicitly
1; backend CPU. Node 24.22.1 performed extraction. Environment details/build-cache hash are local.

Wall time is one PowerShell Stopwatch process launch-to-exit observation including load, any
CoolProp preparation, voxelization, solve, JSON export and (for U3) project save/lowering check.
It is not isolated solve time. These are warm, uncontrolled desktop observations. An exploratory
three-command pass preceded hash guards; only the guarded final pass is recorded. There were no
timing sweeps or statistical comparisons.

Memory is the largest OS `Process.PeakWorkingSet64` sampled while alive after nominal 10 ms
waits. Short processes yielded only 1–3 samples. It is a **lower bound on process peak resident
working set**, including shared/mapped pages; it is not exact peak memory, private bytes,
allocator usage, solver-only storage or a guarantee. Startup/final spikes may be missed.
Scheduling, cache state and background work were uncontrolled.

Before eta acceptance, add authored curved-channel CAD (none is claimed here), thin walls/gaps,
deliberately unresolved geometry, a larger assembly with multiple contacts, resource-stressing
sizes, repeatable stage timings and stronger memory measurement. Adaptive comparisons must retain
the same physical assignments, probes and cooling specification. These Uniform runs do not
qualify Adaptive geometry or physics.
