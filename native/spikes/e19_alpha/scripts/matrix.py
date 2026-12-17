"""Expand the E19 alpha labels (plan 6.5) into executable arguments."""
import math
import re

from calibrate import CASES, VARIANTS, flow_args
from runner import read

THERMAL = ["--power-w", "100", "--die-mm", "30,20,20,20"]
PAR = {1: (2, "0.020"), 2: (3, "0.020"), 3: (4, "0.020"), 7: (2, "0.010"), 8: (2, "0.040")}


def source(inputs, name, required="converged"):
    """Read a prior result without copying or rewriting its field."""
    if inputs is None:
        raise ValueError(f"--inputs DIR required for {name}")
    for trial in ("td-01", "t1-01"):
        run = inputs / name / trial
        if (run / "result.json").is_file():
            result = read(run / "result.json")
            if required and result["status"] != required:
                raise ValueError(f"{run} status {result['status']}, expected {required}")
            return run, result
    raise ValueError(f"No input for {name} in {inputs}")


def flow_label(label):
    if re.fullmatch("F[1-8]", label):
        i = int(label[1])
        if i in PAR:
            grid, mdot = PAR[i]
            return "par", grid, mdot
        return "serp", i - 2, "0.003"
    if re.fullmatch("M[2-5][abc]", label):
        return "serp", 2 + "abc".index(label[2]), "0.00" + label[1]
    raise ValueError(f"Unknown label {label!r}")


def variants(labels, opts):
    """Return ordered, unique run labels. Variants use separate evidence directories."""
    jobs = {}

    def add(name, args):
        if opts.truncated:
            if args[0] != "flow" or "--restart-field" in args:
                raise ValueError("Truncated repeats apply only to ordinary flows")
            args += ["--max-steps", "100"]
            if "--save-field" not in args:
                args += ["--save-field"]
        if name in jobs:
            raise ValueError(f"Duplicate label {name}")
        jobs[name] = args

    def projection(case, grid, mdot):
        if not opts.rule or not opts.c or not (0 < float(opts.c) < math.inf):
            raise ValueError("Supply the confirmed --rule and --c, or --check-rule for B16 checks")
        return flow_args(case, mdot, opts.rule, opts.c, grid)

    for name in labels:
        if name == "V47c4":
            add(name, ["check", "--which", "v4,v7"])
        elif re.fullmatch("B[PB][123]", name):
            mode = "bench-poisson" if name[1] == "P" else "bench-bicgstab"
            args = [mode, "--case", "serp", "--cpm", str(int(name[2]) + 1), "--repeat"]
            add(name + "-setup", args + ["0"])
            add(name, args + ["20"])
        elif re.fullmatch("C([1-9]|1[0-9]|2[0-6])", name):
            i = int(name[1:])
            if i in (17, 18):
                rule = "cfl" if i == 17 else "visc"
                if not opts.calibration:
                    raise ValueError("C17/C18 require --calibration calibration.json")
                best = read(opts.calibration)["bestByRule"].get(rule)
                if not best or (rule, str(best["c"])) not in VARIANTS:
                    raise ValueError(f"No qualifying {rule} variant for {name}")
                add(name, flow_args("serp", "0.003", rule, best["c"], 3))
            else:
                for start, _, case, mdot in CASES:
                    if start <= i < start + 8:
                        add(name, flow_args(case, mdot, *VARIANTS[i - start]))
        elif re.fullmatch("P[123]", name):
            grid = 4 if name == "P3" else 2
            mdot = "0.00006832" if name == "P1" else "0.0025"
            add(name + "-projection", projection("bore", grid, mdot))
            for alpha in (["0.7", "0.8", "0.9"] if name == "P2" else ["0.8"]):
                add(name + "-simplec-" + alpha, ["simplec", "--case", "bore", "--cpm", str(grid),
                                                  "--mdot-total-kg-s", mdot, "--alpha-u", alpha])
        elif re.fullmatch("E[234]", name):
            args = projection("serp", 2, "0.00" + name[1])
            args[0] = "coupled"
            add(name, args + THERMAL)
        elif re.fullmatch("S([1-9]|10|5L)", name):
            i = int(name[1:].rstrip("L"))
            case, grid, field = ("serp", 4, "M2c") if i <= 4 else (
                ("serp", 2, "M2a") if i <= 8 else ("par", 2, "F7"))
            run, solved = source(opts.inputs, field, required=None)
            if solved["status"] != "converged" and field == "M2c":
                run, solved = source(opts.inputs, "UM2c")
            if (solved["status"] != "converged" or solved["case"] != case or solved["cpm"] != grid or
                    solved["mdotTotal"] != (0.010 if case == "par" else 0.002)):
                raise ValueError(f"Invalid seam input {run}")
            ks = "390" if i in (1, 2, 5, 6, 9) else "15"
            alpha = "0.5" if i in (2, 4, 6, 8) else "1"
            add(name, ["seam", "--case", case, "--cpm", str(grid), "--load-field",
                       str((run / "field.bin").resolve(strict=True)), "--ks", ks, "--alpha-f", alpha] +
                THERMAL + (["--dc-lagged"] if name == "S5L" else []))
        elif name in ("TA1", "TA2"):
            if not opts.candidate:
                raise ValueError("Supply --candidate as the published step in g/s")
            sp = opts.candidate + (1 if name == "TA2" else 0)
            field = "F4" if sp == 3 else f"M{sp}a"
            run, result = source(opts.inputs, field, required="converged" if name == "TA1" else None)
            if result["case"] != "serp" or result["cpm"] != 2 or result["mdotTotal"] != sp / 1000:
                raise ValueError(f"Invalid TA input {run}")
            omega = 2 * math.pi * 0.2 * result["Ub"] / 0.004
            add(name, ["flow", "--case", "serp", "--cpm", "2", "--mdot-total-kg-s", str(sp / 1000),
                       "--scheme", "vanleer", "--restart-field", str((run / "field.bin").resolve(strict=True)),
                       "--perturb", "1e-3", "--dtau-s", str(0.05 / omega), "--no-stop", "--max-steps", "4000"])
        else:
            repeat = name.startswith(("U", "T"))
            label = name[1:] if repeat else name
            case, grid, mdot = flow_label(label)
            args = projection(case, grid, mdot)
            if repeat:
                _, prior = source(opts.inputs, label if name.startswith("U") else "U" + label, required=None)
                if prior["status"] not in ("stalled", "oscillating", "cap"):
                    raise ValueError(f"No stall for {name}")
                if name.startswith("U"):
                    args[args.index("--scheme") + 1] = "upwind"
                else:
                    args[args.index("--dtau-c") + 1] = str(float(opts.c) / 4)
            if label in ("M2a", "M2c", "F7") or (grid == 2 and case == "serp"):
                args += ["--save-field"]
            add(name, args)
    return jobs
