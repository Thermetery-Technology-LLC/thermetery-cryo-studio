# E19 alpha local runs

These commands run from the spike's `scripts` directory. They create no commits or remote jobs. Use Python 3.10 or later and place the local CMake, Ninja and compiler toolchain on the process PATH. On Windows, run the Python commands with `py -3.13 -B` or `python -B`. Output directories must be outside the worktree.

## B11 and B12

For a preliminary measurement, point `EXE` at the built spike and `OUT` at a **new** directory. Use the same executable and directory for the subsequent calibration. The driver records the build SHA, binary hash and worktree status. Development builds are allowed here and the data are labelled preliminary.

```text
python -B calibrate.py bench --exe EXE --out OUT
python -B calibrate.py calibrate --exe EXE --out OUT
python -B calibrate.py summarize --out OUT
```

Run the benchmark without competing heavy processes. The Poisson workload is the SP3 cold initial projection. The BiCGStab workload is the first van Leer x-momentum equation after projection at the ruling 24 check step. Each repeat starts from the same projected velocities. The driver subtracts K=0 setup from K=20 elapsed time measured outside the program. It compares `result.json` bytes at widths 1 and 8 and records nanoseconds per unknown-iteration in `bench.json`. A loaded serial measurement cannot supply a calibration weight. Keep the directory and measure again in a fresh directory.

Calibration runs three batches of eight one-thread processes. C1–C8 cover SP3, C9–C16 cover TW-R02 and C19–C26 cover SP2, all at two cells/mm. Only iteration counts enter the comparison. The weight of a Poisson iteration scales with fluid cells and each component of BiCGStab scales with its interior faces. The report in `calibration.json` excludes a case only if no variant converges. It requires a common successful variant on the remaining cases, including TW-R02 and at least one serpentine case. CFL wins within 5% of the least weighted work. This choice stays preliminary pending C17/C18 and lead confirmation.

## B16 and subsequent campaigns

The campaign commands require a clean tree, reconfigure and build only the spike target, and verify `--version` against HEAD. Use a fresh directory per invocation. `--check-rule` uses the provisional viscous coefficient 0.03 for script checks. Use the confirmed `--rule` and `--c` for measurements.

```bash
bash repeat.sh 3 2 F1 F7 -j 2 --check-rule --out "$CHECK"
bash repeat.sh --verify-only --out "$CHECK"
bash run_matrix.sh C17 C18 --calibration "$OUT/calibration.json" --out "$SCALING"
bash run_matrix.sh F1 F4 F7 M2a --rule "$RULE" --c "$C" --out "$FLOW"
bash run_matrix.sh S5 S6 S7 S8 S5L S9 S10 --inputs "$FLOW" --out "$SEAM"
python3 -B summarize.py --commands "$FLOW" "$SEAM"
```

On Windows, use `./repeat.ps1 3 2 F1 F7 --check-rule --out $CHECK`. Pass `--matrix` instead of the two counts for single passes. Windows repeats run serially. On Linux the first one-thread and default-width trials run separately, then remaining one-thread repeats share the `-j` queue. Remaining default-width repeats run serially. The two counts are independent. Only the first pair can supply timings. Inspect `load.txt` before reporting them. Keep a loaded run as byte evidence.

The C17/C18 initial measurements use the best qualifying coefficient for each rule at SP3 and three cells/mm. Each runs alone at default width with a six-hour timeout on the solver process. The later R1 repeats use separate evidence directories. Every case above 600,000 **total** cells requires 10 + 10 full runs. The optional `--truncated` mode saves the field at up to 100 steps for flow investigations and cannot establish R1 coverage.

Use `--inputs` to point at the prior series containing a field or stalled result. U and T prefix the original label, for example `UM2c` and `TM2c`. U requires a nonconverged original. T requires a nonconverged U and quarters the step. S1–S4 require converged M2c or its converged upwind rerun. TA1 and TA2 take `--candidate` in g/s and use the saved 1/2 mm fields. The P labels expand to separate projection and SIMPLEC runs. BP and BB labels include a K=0 setup run.

Each label has `repeat-sha256.txt`. A mismatch stops the queue and preserves the available outputs. Use `--verify-only` on a copy for a read-only comparison. `summarize.py` prints Markdown to standard output. Only runs with a successful comparison contribute to its tables.

Run `python -B test_drivers.py -v` for fast checks of the selection, matrix, process environment, queue, build guards and altered-output detection.
