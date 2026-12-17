"""Preliminary Windows/Linux B11 and B12 measurements. Never freezes a rule.

python calibrate.py bench --exe PATH --out NEW_DIR
python calibrate.py calibrate --exe PATH --out SAME_DIR
python calibrate.py summarize --out SAME_DIR

Runs on a development build carry its binary hash and dirty status. Use the
clean-tree repeat scripts for the separate B16 campaigns, including C17/C18.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from evidence import require, validate_metadata, validate_result
from runner import build_id, digest, execute, output_dir, read, save

CASES = [(1, "SP3", "serp", "0.003"), (9, "TW-R02", "par", "0.020"), (19, "SP2", "serp", "0.002")]
VARIANTS = [("cfl", c) for c in ("10", "40", "160", "640")] + [
    ("visc", c) for c in ("0.003", "0.01", "0.03", "0.1")]


def bench(root, exe, build):
    root.mkdir(parents=True)
    save(root / "build.json", build)
    rates = {}
    for label, solver in (("BP1", "poisson"), ("BB1", "bicgstab")):
        rates[label] = {}
        for width in (1, 8):
            pair = []
            for k in (0, 20):
                args = ["bench-" + solver, "--case", "serp", "--cpm", "2", "--repeat", str(k)]
                name = f"t{width}-01"
                run = execute(root, label if k else label + "-setup", name, exe, args, width, build, timed=True)
                result = read(run / "result.json")
                if (result["mode"] != args[0] or result["repeat"] != k or result["cpm"] != 2 or
                        len(result["iterations"]) != k or sum(result["iterations"]) != result["totalIterations"]):
                    raise ValueError(f"Unexpected benchmark result in {run}")
                if width == 8 and digest(run / "result.json") != digest(run.parent / "t1-01" / "result.json"):
                    raise ValueError(f"DIFF: {run / 'result.json'}")
                pair.append(read(run / "execution.json"))
            work = result["totalIterations"] * result["unknowns"]
            delta = pair[1]["elapsedNs"] - pair[0]["elapsedNs"]
            if work <= 0 or delta <= 0:
                raise ValueError(f"Nonpositive work or elapsed time at {label} t{width}")
            rates[label][f"t{width}"] = dict(nsPerUnknownIter=delta / work,
                                            loaded=any(item["loaded"] for item in pair),
                                            resultSha256=digest(run / "result.json"))
            print(label, f"t{width}", rates[label][f"t{width}"], flush=True)
    save(root / "bench.json", rates)


def flow_args(case, mdot, rule, c, cpm=2):
    return ["flow", "--case", case, "--cpm", str(cpm), "--mdot-total-kg-s", mdot,
            "--scheme", "vanleer", "--dtau-rule", rule, "--dtau-c", c]


def weights(root):
    rates = read(root / "bench.json")
    if any(rates[label]["t1"]["loaded"] for label in ("BP1", "BB1")):
        raise ValueError("Loaded serial benchmark. Keep these files and measure again in a new directory")
    return [rates[label]["t1"]["nsPerUnknownIter"] for label in ("BP1", "BB1")]


def calibrate(root, exe, build):
    weights(root)
    if build["binarySha256"] != read(root / "build.json")["binarySha256"]:
        raise ValueError("Calibration requires the benchmark binary")
    with ThreadPoolExecutor(max_workers=8) as pool:
        for start, case_id, case, mdot in CASES:
            print(f"Running {case_id} C{start}-C{start + 7}", flush=True)
            tasks = [pool.submit(execute, root, f"C{i}", "t1-01", exe, flow_args(case, mdot, rule, c), 1, build)
                     for i, (rule, c) in enumerate(VARIANTS, start)]
            for task in tasks:
                task.result()


def work(result, bp, bb):
    p = result["poisson"]["total"] * result["fluidCells"]
    b = sum(result["bicgstab"][a]["total"] * result["interiorFaces"][d] for a, d in zip("uvw", "xyz"))
    return p * bp + b * bb


def select(rows):
    """Ruling 25 excludes a case only when none of the eight variants converge."""
    eligible = {r["point"] for r in rows if r["status"] == "converged"}
    report = dict(usedCases=sorted(eligible), totals=[], preliminary=None, bestByRule={})
    for rule, c in VARIANTS:
        ok = [r for r in rows if (r["rule"], r["c"]) == (rule, c) and r["status"] == "converged"]
        if eligible and {r["point"] for r in ok} == eligible:
            report["totals"].append(dict(rule=rule, c=c, workNs=sum(r["workNs"] for r in ok)))
    if "TW-R02" not in eligible or not eligible.intersection({"SP2", "SP3"}):
        report["reason"] = "Need convergence on par and at least one serp case"
    elif not report["totals"]:
        report["reason"] = "No variant converged on every eligible case"
    else:
        ranked = sorted(report["totals"], key=lambda t: t["workNs"])
        for candidate in ranked:
            report["bestByRule"].setdefault(candidate["rule"], candidate)
        cfl = report["bestByRule"].get("cfl")
        report["preliminary"] = cfl if cfl and cfl["workNs"] <= 1.05 * ranked[0]["workNs"] else ranked[0]
    return report


def summarize(root, *, display=True):
    bp, bb = weights(root)
    build = read(root / "build.json")
    rows = []
    for start, point, case, mdot in CASES:
        for i, (rule, c) in enumerate(VARIANTS, start):
            run = root / f"C{i}" / "t1-01"
            validate_metadata(run, build, 1, False)
            validate_result(run, flow_args(case, mdot, rule, c))
            result = read(run / "result.json")
            rows.append(dict(label=f"C{i}", point=point, rule=rule, c=c, steps=result["steps"],
                             status=result["status"], workNs=work(result, bp, bb)))
    report = select(rows)
    if not display:
        return dict(report, rows=rows, bpNs=bp, bbNs=bb)
    print("| Run | Point | Rule | C | Steps | Status | Weighted work (ns) |")
    print("| --- | --- | --- | --- | --- | --- | --- |")
    for r in rows:
        print("| {label} | {point} | {rule} | {c} | {steps} | {status} | {workNs:.0f} |".format(**r))
    print("Preliminary only", report)
    return dict(report, rows=rows, bpNs=bp, bbNs=bb)


def audit(path):
    """Recompute both B11 rates and B12 choices from retained inputs, read-only."""
    root = path.parent
    build, rates = read(root / "build.json"), read(root / "bench.json")
    for label, solver in (("BP1", "poisson"), ("BB1", "bicgstab")):
        for width in (1, 8):
            pair = []
            for k in (0, 20):
                run = root / (label if k else label + "-setup") / f"t{width}-01"
                pair.append(validate_metadata(run, build, width, True))
                validate_result(run, ["bench-" + solver, "--case", "serp", "--cpm", "2", "--repeat", str(k)])
                sha = digest(run / "result.json")
                require(sha == digest(run.parent / "t1-01" / "result.json"), f"DIFF: {run}")
            result = read(run / "result.json")
            ns = pair[1]["elapsedNs"] - pair[0]["elapsedNs"]
            rate = ns / (result["totalIterations"] * result["unknowns"])
            saved = rates[label][f"t{width}"]
            require(rate > 0 and saved["nsPerUnknownIter"] == rate and saved["resultSha256"] == sha and
                    saved["loaded"] == any(r["loaded"] for r in pair), f"Invalid {label} t{width} rate")
    recalculated = summarize(root, display=False)
    require(read(path) == recalculated, "Stored calibration does not match the 24 retained runs")
    return recalculated


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("mode", choices=["bench", "calibrate", "summarize", "audit"])
    ap.add_argument("--exe", type=Path)
    ap.add_argument("--out", required=True, type=output_dir)
    args = ap.parse_args()
    if args.mode == "audit":
        report = audit(args.out / "calibration.json")
        print("Verified BP1, BB1 and 24 calibration cases. Preliminary choice", report["preliminary"])
        for label, rule in (("C17", "cfl"), ("C18", "visc")):
            print(label, report["bestByRule"].get(rule, f"unavailable (no qualifying {rule} coefficient)"))
        return
    if args.mode == "summarize":
        summarize(args.out)
        return
    if not args.exe:
        ap.error("--exe is required")
    exe = args.exe.resolve(strict=True)
    build = build_id(exe, preliminary=True)
    if args.mode == "bench":
        bench(args.out, exe, build)
    else:
        calibrate(args.out, exe, build)
        save(args.out / "calibration.json", summarize(args.out))


if __name__ == "__main__":
    main()
