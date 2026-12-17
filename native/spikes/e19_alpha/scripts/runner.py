"""Local E19 spike run layout (plan 6.6). Timing stays outside the executable."""
import hashlib
import json
import os
from pathlib import Path
import platform
import shlex
import subprocess
from threading import Lock
import time

REPO = Path(__file__).resolve().parents[4]
WINDOWS = os.name == "nt"
FLAGS = subprocess.CREATE_NO_WINDOW if WINDOWS else 0
LOG_LOCK = Lock()


def digest(path):
    with path.open("rb") as stream:
        h = hashlib.sha256()
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            h.update(block)
        return h.hexdigest()


def save(path, data):
    with path.open("x", encoding="utf-8", newline="\n") as out:
        json.dump(data, out, indent=2, allow_nan=False)
        out.write("\n")


def read(path):
    return json.loads(path.read_text(encoding="utf-8"))


def git(*args):
    return subprocess.check_output(["git", "-C", str(REPO), *args], text=True, creationflags=FLAGS).strip()


def output_dir(value):
    path = Path(value).resolve()
    if path == REPO or REPO in path.parents:
        raise ValueError("Use an evidence directory outside the source worktree")
    return path


def build_id(exe, *, preliminary=False):
    sha = git("rev-parse", "HEAD")
    status = git("status", "--porcelain", "--untracked-files=all")
    if status and not preliminary:
        raise ValueError("Refusing a dirty worktree")
    stamp = subprocess.check_output([str(exe), "--version"], text=True, creationflags=FLAGS).strip()
    if stamp != sha:
        raise ValueError(f"Stale E19A_GIT_SHA {stamp}, expected HEAD {sha}")
    return dict(gitSha=sha, binarySha256=digest(exe), status=status,
                preliminary=preliminary, host=platform.node(), platform=platform.platform())


def sample_load(run, *, after=False):
    if WINDOWS:
        cmd = ["powershell.exe", "-NoProfile", "-Command",
               "Get-Process -Name 'cryostudio*','e19_alpha','ctest','ninja','cmake','cc1plus',"
               "'mingw*','collect2' -ErrorAction SilentlyContinue | "
               "Select-Object Id,ProcessName,CPU,WorkingSet64 | Format-Table; exit 0"]
        load = None
    else:
        cmd = ["ps", "-eo", "pid,etimes,pcpu,rss,comm", "--sort=-pcpu"]
        load = os.getloadavg()
    procs = subprocess.check_output(cmd, creationflags=FLAGS, text=True, errors="replace")
    (run / ("load-after.txt" if after else "load.txt")).write_text(
        f"load average: {load}\n{procs}", encoding="utf-8")
    # There is no POSIX load average on Windows. Keep the process sample for review.
    # The solver's own minutes of CPU use can raise the post-run load average.
    # Only the initial average tests for an already loaded host.
    return bool(not after and load and load[0] > 2) or any(
        name in procs.lower() for name in ("cryostudio", "e19_alpha", "ctest", "ninja", "cmake", "cc1plus",
                                           "mingw", "collect2"))


def execute(root, label, name, exe, args, width, build, *, timed=False, timeout=None):
    run = root / label / name
    run.mkdir(parents=True)
    try:
        return _execute(root, label, name, run, exe, args, width, build, timed, timeout)
    except subprocess.TimeoutExpired:
        raise
    except (OSError, ValueError, RuntimeError, KeyError, subprocess.SubprocessError, KeyboardInterrupt) as exc:
        save(run / "failure.json", dict(type=type(exc).__name__, message=str(exc)))
        raise


def _execute(root, label, name, run, exe, args, width, build, timed, timeout):
    save(run / "build-id.txt", build)
    env = os.environ.copy()
    env.pop("CRYO_SOLVER_THREADS", None)
    env.pop("CRYO_HOST_THREADS", None)
    if width == 1:
        env["CRYO_HOST_THREADS"] = "1"
    cmd = [str(exe), *args, "--threads", str(width), "--out", str(run / "out"),
           "--rss-file", str(run / "rss.txt")]
    # For timed, unlimited Linux runs retain GNU time -v in addition to monotonic wall time.
    # A limited run must target the solver process itself when the deadline expires.
    if timed and not WINDOWS and not timeout:
        cmd = ["/usr/bin/time", "-v", "-o", str(run / "time.txt"), *cmd]
    with LOG_LOCK, (root / "commands.log").open("a", encoding="utf-8") as log:
        line = subprocess.list2cmdline(cmd) if WINDOWS else shlex.join(cmd)
        log.write(f"{label}/{name} CRYO_SOLVER_THREADS=unset CRYO_HOST_THREADS="
                  f"{env.get('CRYO_HOST_THREADS', 'unset')} {line}\n")
    loaded = sample_load(run) if timed else None
    with (run / "stdout.txt").open("xb") as stdout, (run / "stderr.txt").open("xb") as stderr:
        start = time.perf_counter_ns()
        try:
            with subprocess.Popen(cmd, stdout=stdout, stderr=stderr, env=env, creationflags=FLAGS) as child:
                try:
                    child.wait(timeout=timeout)
                except (subprocess.TimeoutExpired, KeyboardInterrupt):
                    # Limited runs launch the solver directly. Only this child's
                    # process handle is terminated, never other runs by name.
                    child.kill()
                    child.wait()
                    raise
        except (subprocess.TimeoutExpired, KeyboardInterrupt) as exc:
            save(run / "execution.json", dict(status="stopped", pid=child.pid,
                 reason="timeout" if isinstance(exc, subprocess.TimeoutExpired) else "interrupted",
                 limitSeconds=timeout, timed=False, loaded=loaded))
            raise
        elapsed = time.perf_counter_ns() - start
    record = dict(pid=child.pid, exitCode=child.returncode, timed=timed, loaded=loaded)
    if timed:
        after = sample_load(run, after=True)
        record.update(loadedBefore=loaded, loadedAfter=after, loaded=loaded or after)
        record["elapsedNs"] = elapsed
        (run / "wall.txt").write_text(f"{elapsed / 1e9:.9f}\n", encoding="ascii")
    save(run / "execution.json", record)
    if child.returncode:
        raise RuntimeError(f"{label}/{name} failed ({child.returncode}), see {run / 'stderr.txt'}")
    for item in (run / "out").iterdir():
        if not item.is_file() or (run / item.name).exists():
            raise ValueError(f"Unexpected output {item}")
        item.rename(run / item.name)
    (run / "out").rmdir()
    # The analytic check dispatcher emits only check.txt.
    if args[0] != "check" or (run / "run-info.json").is_file():
        info = read(run / "run-info.json")
        if (info["gitSha"] != build["gitSha"] or info["threadsRequested"] != width or
                info["CRYO_HOST_THREADS"] != env.get("CRYO_HOST_THREADS") or
                info["CRYO_SOLVER_THREADS"] is not None):
            raise ValueError(f"Unexpected run-info in {run}")
    if int((run / "rss.txt").read_text(encoding="ascii").split()[-1]) <= 0:
        raise ValueError(f"Missing peak RSS in {run}")
    return run
