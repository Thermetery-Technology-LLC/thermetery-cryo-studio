"""Print Markdown tables for one or more run series. Ignore timings of packed or loaded runs."""
import argparse
from pathlib import Path

from runner import read


def cell(value):
    if value is None:
        return "—"
    if isinstance(value, float):
        return f"{value:.6g}"
    return str(value).replace("|", "\\|")


def table(title, headings, rows):
    if not rows:
        return
    print(f"\n## {title}\n")
    print("| " + " | ".join(headings) + " |")
    print("| " + " | ".join(["---"] * len(headings)) + " |")
    for row in rows:
        print("| " + " | ".join(map(cell, row)) + " |")


def elapsed(run):
    meta = read(run / "execution.json")
    if meta.get("timed") and not meta["loaded"] and not meta["exitCode"]:
        return meta["elapsedNs"]
    return None


def summarize(root, commands):
    manifest = read(root / "series.json")
    print("# E19 alpha ·", root.name)
    print("\nBuild", "`" + manifest["build"]["gitSha"] + "`")
    if manifest["checkRule"] or manifest["truncated"]:
        print("\nPreliminary check only.")
    benches, cost, seam, map_rows, probes, stops = [], [], [], [], [], []
    for label in manifest["jobs"]:
        path = root / label
        if label.endswith("-setup"):
            continue
        verdict = path / "repeat-sha256.txt"
        if not verdict.exists() or verdict.read_text(encoding="utf-8").splitlines()[-1] != "IDENTICAL":
            stops.append((label, "Missing or failed verification"))
            continue
        for width in ("t1-01", "td-01"):
            run = path / width
            if not (run / "result.json").is_file():
                continue
            data = read(run / "result.json")
            case = label + "/" + width[:2]
            wall = elapsed(run)
            if wall is None:
                stops.append((case, "Loaded, excluded from timing"))
            seconds = wall / 1e9 if wall else None
            rss = int((run / "rss.txt").read_text(encoding="ascii").split()[-1]) / 2**20
            if data["schema"].startswith("e19-alpha-bench"):
                setup = elapsed(root / (label + "-setup") / width)
                work = data["totalIterations"] * data["unknowns"]
                ns = (wall - setup) / work if wall and setup and wall > setup and work else None
                benches.append((case, data["unknowns"], data["totalIterations"], data["tolerance"], ns))
                continue
            f = data.get("flow", data if "poisson" in data else None)
            s = data.get("seam", data if "kProduction" in data else None)
            if f:
                p, b = f["poisson"], f["bicgstab"]
                it = sum(b[axis]["total"] for axis in "uvw")
                cost.append((case, data["status"], f["steps"], f["fluidCells"], f["poissonTol"],
                             p["coldStep0"], p["warmMean"], p["warmOverCold"], p["total"], it, seconds, rss))
                if "ta" in f:
                    ta = f["ta"]
                    probes.append((case, f["mdotTotal"]*1000, ta["steps"], ta["dtau"], ta["perturb"],
                                   ta["growthRate"], ta["period"], ta["detectionThreshold"]))
                elif width == ("td-01" if "td-01" in manifest["names"] else "t1-01") and f["case"] == "serp":
                    adm = read(run / "admission.json")
                    state = "pseudo-time convergent" if f["status"] == "converged" else f["status"]
                    map_rows.append((label, f["cpm"], f["mdotTotal"]*1000, f["scheme"], f["dtau"],
                                     state, f["firstStallStep"], f["rMomNormFinal"], f["rContFinal"],
                                     adm["w100"]["reGate"], adm["w200"]["reGate"]))
            if s:
                seam.append((case, s["status"], s["ks"], s["alphaF"], s["kProduction"], s["evalsProduction"],
                             s["kTight"], s["lambdaAsym"], s["lambdaMax"], s["floor"], s["ledgerFinalW"],
                             s["safeguards"], seconds, rss))
    table("Benchmarks", ["Run", "Unknowns", "Iterations", "Tolerance", "ns/unknown-iteration"], benches)
    table("a2 · Cost", ["Run", "Status", "Steps", "Fluid cells", "PCG tolerance", "Cold PCG",
                        "Mean warm PCG", "Warm/cold", "PCG total", "BiCGStab total", "Wall (s)", "Peak MiB"], cost)
    table("a3 · Conjugate seam", ["Run", "Status", r"`k_s`", r"`\alpha_f`", "Production k",
                                "Evaluations", "Tight k", r"`\lambda_\infty`", r"`\lambda_{max}`",
                                "Floor (K)", "Heat residual (W)", "Safeguards", "Wall (s)", "Peak MiB"], seam)
    table("a4 · Pseudo-time convergence", ["Run", "Cells/mm", "g/s", "Scheme", r"`\Delta\tau` (s)",
                                        "Outcome", "First stall", "Momentum", "Continuity", "Re 100 W",
                                        "Re 200 W"], map_rows)
    table("a4 · Time-accurate probes", ["Run", "g/s", "Steps", "Step (s)", "Perturbation",
                                       "Growth (1/s)", "Period (s)", "Detection limit (1/s)"], probes)
    table("Exceptions", ["Label", "Issue"], stops)
    if commands:
        print("\n## Commands\n\n```text")
        print((root / "commands.log").read_text(encoding="utf-8"), end="")
        print("```")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("series", type=Path, nargs="+")
    parser.add_argument("--commands", action="store_true")
    opts = parser.parse_args()
    for directory in opts.series:
        summarize(directory, opts.commands)
