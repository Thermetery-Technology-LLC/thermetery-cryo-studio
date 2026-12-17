"""Plan 6.6/6.7. Use repeat.sh or repeat.ps1, or run python -B repeat.py.

repeat.sh 3 2 F1 F7 -j 2 --check-rule --out NEW_DIR
repeat.sh --verify-only --out EXISTING_DIR
run_matrix.sh C17 C18 --calibration B12/calibration.json --out NEW_DIR
run_matrix.sh F1 F4 M2a --rule RULE --c C --out NEW_DIR
repeat.sh 10 10 S1 S3 F3 --inputs PRIOR_DIR --rule RULE --c C --out NEW_DIR

Use separate evidence directories per invocation. U and T prefix the failed label
(e.g. UM2c, TM2c). --inputs points at a prior series containing the field or
failed step. C1-C16 and C19-C26 use calibrate.py for the packed B12 selection.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor, as_completed
from datetime import datetime, timezone
from pathlib import Path
import subprocess
import sys

from matrix import variants
from runner import FLAGS, REPO, WINDOWS, build_id, digest, execute, git, output_dir, read, save


def compile_spike():
    if git("status", "--porcelain", "--untracked-files=all"):
        raise ValueError("Refusing a dirty worktree before configuration")
    native = REPO / "native"
    out = native / "build" / "e19-alpha"
    preset = "dev-w64devkit" if WINDOWS else "dev-linux-gcc"
    config = ["cmake", "--preset", preset, "-B", str(out), "-DCRYO_BUILD_E19_SPIKE=ON"]
    if not WINDOWS:
        config.append("-DCRYO_BUILD_COOLPROP=OFF")
    subprocess.run(config, cwd=native, check=True, creationflags=FLAGS)
    subprocess.run(["cmake", "--build", str(out), "--target", "e19_alpha", "-j", "8"],
                   cwd=native, check=True, creationflags=FLAGS)
    exe = out / "spikes" / "e19_alpha" / ("e19_alpha.exe" if WINDOWS else "e19_alpha")
    return exe, build_id(exe)


def hashes(run, args):
    compared = {"result.json", "history.tsv", "outer.tsv", "field.bin", "check.txt"}
    required = {"check.txt"} if args[0] == "check" else {"result.json"}
    if args[0] in ("flow", "simplec", "coupled"):
        required.add("history.tsv")
    if args[0] == "seam" or (args[0] == "coupled" and (run / "result.json").exists()
                             and read(run / "result.json")["seam"] is not None):
        required.add("outer.tsv")
    if "--save-field" in args:
        required.add("field.bin")
    if args[0] == "check":
        compared.update(p.name for p in run.glob("*.json") if p.name not in
                        ("admission.json", "execution.json", "run-info.json"))
    return {name: digest(run / name) if (run / name).is_file() else None
            for name in sorted(compared) if name in required or (run / name).is_file()}


def verify(root, manifest, *, write=False):
    """Recheck a copied series without modifying any of its evidence."""
    ok = True
    for label, args in manifest["jobs"].items():
        lines, verdict, reference = [], "IDENTICAL", None
        for name in manifest["names"]:
            run = root / label / name
            if (run / "execution.json").is_file() and read(run / "execution.json").get("status") == "stopped":
                verdict = f"STOPPED: {name}"
                ok = False
                continue
            actual = hashes(run, args)
            if reference is None:
                reference = actual
            for filename in sorted(reference.keys() | actual.keys()):
                value = actual.get(filename)
                lines.append(f"{value or 'MISSING'}  {name}/{filename}")
                if verdict == "IDENTICAL" and (value is None or value != reference.get(filename)):
                    verdict = f"DIFF: {filename} {name}"
                    ok = False
        print(label, verdict, flush=True)
        if write:
            with (root / label / "repeat-sha256.txt").open("x", encoding="utf-8", newline="\n") as f:
                f.write("\n".join(lines + [verdict, ""]))
    return ok


def run_series(opts, jobs, exe, build):
    root = opts.out
    root.mkdir(parents=True)
    packed = [f"t1-{i:02}" for i in range(2, opts.n1 + 1)]
    serial = [f"td-{i:02}" for i in range(2, opts.nd + 1)]
    timing = (["t1-01"] if opts.n1 else []) + (["td-01"] if opts.nd else [])
    manifest = dict(jobs=jobs, names=timing + packed + serial, truncated=opts.truncated,
                    checkRule=opts.check_rule, build=build, concurrency=opts.jobs)
    save(root / "series.json", manifest)
    reference = {}

    def trial(label, name):
        width = 1 if name.startswith("t1-") else 0
        limit = 6 * 3600 if label in ("C17", "C18") and opts.matrix else None
        print(label, name, flush=True)
        try:
            run = execute(root, label, name, exe, jobs[label], width, build, timed=name in timing, timeout=limit)
        except subprocess.TimeoutExpired:
            print(f"STOPPED: {label}/{name} at 6 h", flush=True)
            return
        actual = hashes(run, jobs[label])
        # All timing passes are serial and precede the parallel queue. On the first
        # mismatch keep every completed run and let running workers finish.
        first = reference.setdefault(label, actual)
        if actual != first or None in actual.values():
            raise ValueError(f"DIFF: {label}/{name}")

    try:
        for label in jobs:
            for name in timing:
                trial(label, name)
        with ThreadPoolExecutor(max_workers=opts.jobs) as pool:
            queue = [pool.submit(trial, label, name) for name in packed for label in jobs]
            try:
                for done in as_completed(queue):
                    done.result()
            except Exception:
                for task in queue:
                    task.cancel()
                raise
        for name in serial:
            for label in jobs:
                trial(label, name)
    except ValueError as error:
        if str(error).startswith("DIFF:"):
            # Do not count unscheduled runs as completed repeats.
            for label, args in jobs.items():
                completed = [n for n in manifest["names"] if (root / label / n / "execution.json").exists()]
                if completed:
                    verify(root, dict(jobs={label: args}, names=completed), write=True)
        raise
    return verify(root, manifest, write=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("runs", nargs="*", metavar="N1 ND LABEL...")
    ap.add_argument("--out", type=output_dir)
    ap.add_argument("--inputs", type=Path)
    ap.add_argument("--calibration", type=Path)
    ap.add_argument("--rule", choices=("cfl", "visc"))
    ap.add_argument("--c")
    ap.add_argument("--candidate", type=int, choices=(2, 3, 4))
    ap.add_argument("--check-rule", action="store_true", help="use ruling 24 for B16 checks only")
    ap.add_argument("--matrix", action="store_true", help="single passes, C17/C18 default width only")
    ap.add_argument("--verify-only", action="store_true", help="read and compare an existing series")
    ap.add_argument("--truncated", action="store_true", help="100-step flow with saved field, outside R1")
    ap.add_argument("-j", "--jobs", type=int, default=1 if WINDOWS else 8)
    opts = ap.parse_intermixed_args()
    if opts.verify_only:
        if not opts.out:
            ap.error("verification requires --out")
        return verify(opts.out, read(opts.out / "series.json"))
    if opts.matrix:
        opts.n1, opts.nd = 1, 1
        if set(opts.runs).intersection({"C17", "C18"}):
            if set(opts.runs) - {"C17", "C18"}:
                ap.error("Run C17 and C18 separately from other campaigns")
            opts.n1 = 0
    elif len(opts.runs) >= 3:
        opts.n1, opts.nd = int(opts.runs.pop(0)), int(opts.runs.pop(0))
    else:
        ap.error("Expected N1 ND LABEL...")
    if not opts.runs or min(opts.n1, opts.nd) < 0 or not opts.n1 + opts.nd or opts.jobs < 1:
        ap.error("Provide run labels, nonnegative repeat counts and positive concurrency")
    if WINDOWS and opts.jobs != 1:
        ap.error("Windows repeats run serially")
    if opts.check_rule:
        if opts.rule or opts.c:
            ap.error("--check-rule cannot override a selected rule")
        opts.rule, opts.c = "visc", "0.03"
    if not opts.out:
        stamp = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ")
        opts.out = output_dir(Path.home() / "e19-scratch" / "alpha" / "runs" / stamp)
    if opts.out.exists():
        ap.error(f"Evidence directory already exists {opts.out}")
    jobs = variants(opts.runs, opts)
    print("Evidence", opts.out, flush=True)
    exe, build = compile_spike()
    return run_series(opts, jobs, exe, build)


if __name__ == "__main__":
    try:
        sys.exit(0 if main() else 1)
    except (ValueError, OSError, RuntimeError, subprocess.CalledProcessError) as exc:
        print(exc, file=sys.stderr)
        sys.exit(1)
