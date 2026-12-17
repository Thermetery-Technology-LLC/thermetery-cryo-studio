"""Reject incomplete, inconsistent or wrongly labelled E19 measurement artifacts."""
import math
import struct

from runner import read

NONSTEADY = ("stalled", "oscillating", "cap")
STATES = ("converged", *NONSTEADY)


def require(condition, message):
    if not condition:
        raise ValueError(message)


def validate_metadata(run, build, width, timed, *, check=False):
    record = read(run / "execution.json")
    require(not (run / "failure.json").exists() and record.get("exitCode") == 0 and
            record["timed"] is timed, f"Failed, stopped or incorrectly timed run {run}")
    if timed:
        require(isinstance(record["loaded"], bool) and record["elapsedNs"] > 0 and
                (run / "load.txt").is_file(), f"Missing load or timing data in {run}")
    else:
        require("elapsedNs" not in record, f"Unexpected timing in {run}")
    identity = read(run / "build-id.txt")
    require(all(identity[key] == build[key] for key in ("binarySha256", "gitSha", "preliminary")),
            f"Build mismatch in {run}")
    if not check:
        info = read(run / "run-info.json")
        require(info["gitSha"] == build["gitSha"] and info["threadsRequested"] == width and
                info["CRYO_HOST_THREADS"] == ("1" if width == 1 else None) and
                info["CRYO_SOLVER_THREADS"] is None and
                (info["flowPoolWidth"] == width if width else info["flowPoolWidth"] >= 1),
                f"Width/environment mismatch in {run}")
    rss = (run / "rss.txt").read_text(encoding="ascii").split()
    require(len(rss) == 2 and rss[0] == "peakRssBytes" and int(rss[1]) > 0, f"Invalid RSS in {run}")
    return record


def check_trace(path, first, last, heading):
    with path.open(encoding="utf-8") as f:
        header = f.readline().rstrip().split("\t")
        require(len(header) > 1 and header[0] == heading, f"Unexpected trace header in {path}")
        for step in range(first, last + 1):
            cols = f.readline().rstrip().split("\t")
            require(len(cols) == len(header) and cols[0] == str(step), f"Missing or malformed {heading} {step} in {path}")
        require(not f.read(), f"Unexpected rows in {path}")


def check_field(path, result):
    header = struct.Struct("<8s5i4qd")
    with path.open("rb") as f:
        data = f.read(header.size)
    require(len(data) == header.size, f"Short field {path}")
    magic, version, case, grid, status, steps, cells, x, y, z, mdot = header.unpack(data)
    require((magic, version, case, grid, status, steps, cells, mdot) ==
            (b"E19AFLD1", 2, ("par", "serp", "bore").index(result["case"]), result["cpm"],
             STATES.index(result["status"]), result["steps"], result["fluidCells"], result["mdotTotal"]) and
            min(x, y, z) >= 0 and path.stat().st_size == header.size + 8 * (x + y + z + cells),
            f"Field/header mismatch in {path}")


def validate_result(run, args):
    """A legitimate stalled flow is evidence. It cannot stand in for a converged input."""
    mode = args[0]

    def arg(key, default=None):
        return args[args.index(key) + 1] if key in args else default

    if mode == "check":
        require((run / "check.txt").read_text(encoding="utf-8").rstrip().endswith("ALL PASS"),
                f"Analytic checks failed at {run}")
        return "passed"
    result = read(run / "result.json")
    case, grid = arg("--case"), int(arg("--cpm"))
    if mode.startswith("bench-"):
        k = int(arg("--repeat"))
        require((result["schema"], result["case"], result["cpm"], result["mode"], result["repeat"]) ==
                ("e19-alpha-bench-1", case, grid, mode, k) and result["unknowns"] > 0 and
                len(result["iterations"]) == len(result["relativeResiduals"]) == k and
                all(it > 0 for it in result["iterations"]) and
                all(math.isfinite(r) and r >= 0 for r in result["relativeResiduals"]) and
                sum(result["iterations"]) == result["totalIterations"], f"Invalid benchmark {run}")
        return "measured" if k else "setup"
    coupled = mode == "coupled"
    if coupled:
        require(result["schema"] == "e19-alpha-coupled-1", f"Wrong coupled schema in {run}")
        flow, seam = result["flow"], result["seam"]
        require((flow["status"] == "converged") == (seam is not None) and
                result["status"] == (seam["status"] if seam is not None else "flow-not-converged"),
                f"Inconsistent coupled result in {run}")
    else:
        flow, seam = (None, result) if mode == "seam" else (result, None)
    if flow is not None:
        mdot = float(arg("--mdot-total-kg-s"))
        cap = int(arg("--max-steps", 3000))
        require((flow["schema"], flow["case"], flow["cpm"], flow["mdotTotal"], flow["scheme"]) ==
                ("e19-alpha-flow-2", case, grid, mdot, arg("--scheme", "vanleer")) and
                flow["status"] in STATES and 0 < flow["steps"] <= cap and
                (flow["status"] != "cap" or flow["steps"] == cap) and
                flow["extra"]["maxSteps"] == cap and
                all(math.isfinite(flow[key]) for key in ("rContFinal", "rMomNormFinal", "rMomFinal")),
                f"Invalid flow result in {run}")
        if mode == "simplec":
            require(flow["dtauRule"] == "none" and flow["alphaU"] == float(arg("--alpha-u")),
                    f"Wrong SIMPLEC parameters in {run}")
        elif "--restart-field" in args:
            ta = flow["ta"]
            require(ta["steps"] == flow["steps"] == cap and ta["dtau"] == float(arg("--dtau-s")) and
                    ta["perturb"] == float(arg("--perturb")), f"Incomplete time-accurate probe in {run}")
        else:
            require(flow["dtauRule"] == arg("--dtau-rule") and flow["dtauC"] == float(arg("--dtau-c")),
                    f"Wrong step rule in {run}")
        admission = read(run / "admission.json")
        require(admission["case"] == case and admission["mdotTotal"] == mdot, f"Wrong admission in {run}")
        check_trace(run / "history.tsv", 0, flow["steps"], "step")
        if "--save-field" in args:
            check_field(run / "field.bin", flow)
    if seam is not None:
        require((seam["schema"], seam["case"], seam["cpm"], seam["production"], seam["powerW"],
                 seam["alphaF"], seam["ks"], seam["dcLagged"]) ==
                ("e19-alpha-seam-1", case, grid, coupled, float(arg("--power-w")),
                 float(arg("--alpha-f", 1)), float(arg("--ks", 390)), "--dc-lagged" in args) and
                seam["steps"] > 0 and seam["mdotTotal"] ==
                (flow["mdotTotal"] if coupled else 0.010 if case == "par" else 0.002),
                f"Unexpected seam parameters in {run}")
        if coupled:
            require(seam["status"] in ("accepted", "refused") and
                    (seam["status"] != "accepted" or (seam["polishBalance"] and seam["partialBalances"] and
                                                     not seam["sweepCaps"] and not seam["bicgFailures"])),
                    f"Invalid envelope acceptance in {run}")
        else:
            require(seam["status"] in ("converged", "floor", "not converged") and
                    seam["v10"] and not seam["bicgFailures"], f"Invalid seam ledger in {run}")
        check_trace(run / "outer.tsv", 1, seam["steps"], "k")
    return result["status"]
