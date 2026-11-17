> Exported on 2026-11-16 from the Claude doc "Cryo Studio gap review, tab Workflow coverage" (https://claude.ai/artifact/F34UtWYeYDFWsHoUtyY32S). The live doc is the current copy. Drawings are not in this export, and links to other tabs appear as plain words.

# Workflow coverage

Of 34 steps in the two target jobs, Cryo Studio supports 4, partly supports 20 and lacks 10. The incumbent column describes typical CAD, CFD and refrigeration tools in general terms. It was not checked against the team's own licences.

## Cold-plate job

| Step | Incumbent tools | Cryo Studio today | Status |
| --- | --- | --- | --- |
| CAD import | Open native parts and STEP, IGES or Parasolid assemblies with bodies and units intact | STL meshes only, in both apps | Partial |
| CAD cleanup and defeaturing | Repair, fill holes and remove small features before meshing | None; bad geometry is sent back to CAD | Missing |
| Fluid-volume extraction | Create the coolant domain from caps or inlet faces | Automatic flood fill from port regions, limited by grid resolution | Supported |
| Solid materials | Per-body materials with temperature-dependent and orthotropic conductivity | One constant-k plate material; native adds per-body materials for source bodies | Partial |
| Contacts and TIM layers | Contact resistance on any face pair | Per-source contact resistance; native interfaces join a body to the plate only | Partial |
| Heat sources | Surface or volume heat on faces and bodies | Rectangular surface sources in both apps; native adds 3-D source bodies | Supported |
| Boundary conditions | Per-face inlets, outlets, wall conditions and radiation | One channel inlet, one coolant h and one ambient h; no radiation | Partial |
| Meshing control | Local sizing, inflation layers and adaptive refinement | Uniform voxel size with cell caps; native adds adaptive Cartesian meshing | Partial |
| Conjugate heat transfer | 3-D flow and energy solved together | 3-D solid conduction with a 1-D correlation march per channel | Partial |
| Turbulence | k-epsilon, k-omega SST and transition models | None; only Nusselt and friction correlations | Missing |
| Pressure drop against flow | Parameter sets give a system curve to cross with a pump curve | One pressure drop per run; no sweep or plotted curve | Partial |
| Flow split between channels | Manifold distribution resolved in 3-D | Pressure-balanced split between separate channels; equal split inside one connected cavity | Partial |
| Boiling, dryout and CHF | Wall-boiling models or hand correlations | Boiling correlations with a fixed-quality dryout flag; CHF only for flooded pools | Partial |
| Transient power profiles | Tabular or functional power against time | Native only, and not for plates with coolant channels | Partial |
| Post-processing | Cut planes, probes, contours, streamlines and surface integrals | Sections, hover readouts and heat-flux streamlines; no fluid velocity or pressure field | Partial |
| Mesh-independence check | Re-runs at several mesh densities | Native adaptive mode compares three meshes; none in uniform mode or the web app | Partial |
| Parametric studies | Design studies, DOE and optimisation | None; only solve-for-power and a two-run comparison in native | Partial |
| Qualification report | Generated report with setup, mesh statistics and results | None | Missing |

## HVAC and refrigeration job

| Step | Incumbent tools | Cryo Studio today | Status |
| --- | --- | --- | --- |
| Refrigerant selection | Compare fluids, with GWP and safety class | 15 fluids in web and 21 in native; no GWP or safety class shown | Supported |
| Component selection from catalogs | Real compressors, exchangers and valves by model number | A parts schema with no data, unused by either interface | Missing |
| Compressor maps | AHRI 540 ten-coefficient maps for capacity, power and flow | Displacement, speed and efficiency model only | Missing |
| Cycle analysis | Single-stage and cascade cycles with P-h diagrams | Both, in both apps; this is the tool's core | Supported |
| Heat-exchanger sizing with air side | Coil geometry, fin efficiency and air-side data | Single-zone blocks with a typed UA | Missing |
| Psychrometrics | Moist-air states, sensible heat ratio and wet coils | Dew-point warning only | Missing |
| Line sizing | Diameters chosen from pressure drop and oil-return limits | Pressure drop for a chosen size; no automatic sizing or oil-return check | Partial |
| Refrigerant charge | Charge from component volumes and void-fraction models | Estimate for routed lines; not a charging target | Partial |
| Expansion device selection | Valve capacity and orifice sizing; capillary charts | Ideal TXV and an approximate capillary model; no EEV | Partial |
| Controls and envelope | Map-based envelopes; thermostat, PID and staging models | Fixed warning thresholds only; no control logic | Partial |
| Off-design and part load | Sweeps over ambient and load; seasonal ratings | Any single point by editing inputs; no sweep or rating | Partial |
| Transient pull-down | System models with thermal masses | Native has an experimental compressor lag inside one plate transient | Partial |
| Secondary coolant loops and pumps | Glycol loops with pump curves and line losses | Solved by the native engine; no screen to set it up | Partial |
| Fan selection | Fan and system curves for airflow and power | None; a flow number is converted to a capacity rate | Missing |
| System sensitivity studies | Parametric tables of capacity and COP | None | Missing |
| System design report | Formatted selection sheets and reports | None | Missing |
