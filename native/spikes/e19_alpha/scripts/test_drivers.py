"""Fast local driver tests, independent of CFD runtime and host load."""
from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from types import SimpleNamespace
import unittest
from unittest.mock import patch

import calibrate
import matrix
import repeat
import runner
import summarize


def opts(**changes):
    data = dict(rule="visc", c="0.03", check_rule=True, truncated=False, n1=3, nd=2, jobs=2)
    return SimpleNamespace(**dict(data, **changes))


class Selection(unittest.TestCase):
    def test_scoring(self):
        result = {"poisson": {"total": 10}, "fluidCells": 2, "bicgstab": dict.fromkeys("uvw", {"total": 3}),
                  "interiorFaces": dict(x=2, y=3, z=4)}
        self.assertEqual(calibrate.work(result, 2, 4), 148)
        rows = [dict(point=p, status="converged", workNs=cost, rule=r, c=c)
                for p in ("TW-R02", "SP2") for r, c, cost in (("visc", "0.03", 100), ("cfl", "10", 105))]
        self.assertEqual(calibrate.select(rows)["preliminary"]["rule"], "cfl")
        rows[1]["workNs"] += 0.1
        self.assertEqual(calibrate.select(rows)["preliminary"]["rule"], "visc")
        self.assertIsNone(calibrate.select(rows[:2])["preliminary"])
        self.assertIsNone(calibrate.select(rows[2:])["preliminary"])
        self.assertIsNone(calibrate.select([rows[0], rows[-1]])["preliminary"])

    def test_labels(self):
        jobs = matrix.variants(["F1", "F4", "F7", "M2c", "E4", "BB1", "P2", "C26", "V47c4"], opts())
        self.assertIn("0.020", jobs["F1"])
        self.assertIn("--save-field", jobs["F7"])
        self.assertIn("--save-field", jobs["M2c"])
        self.assertEqual(jobs["E4"][0], "coupled")
        self.assertEqual(jobs["BB1-setup"][-1], "0")
        self.assertIn("P2-simplec-0.9", jobs)
        self.assertIn("0.002", jobs["C26"])
        self.assertIn("0.1", jobs["C26"])
        self.assertIn("100", matrix.variants(["F1"], opts(truncated=True))["F1"])

    def test_build_refusals(self):
        with patch.object(repeat, "git", return_value="M dirty"), self.assertRaisesRegex(ValueError, "dirty"):
            repeat.compile_spike()
        with patch.object(runner, "git", side_effect=["abcd", ""]), \
                patch.object(runner.subprocess, "check_output", return_value="1234"), \
                self.assertRaisesRegex(ValueError, "Stale"):
            runner.build_id(Path("test"))


class Repeat(unittest.TestCase):
    def test_child_environment_and_layout(self):
        # Exercise the actual process launcher and output-directory handoff without
        # requiring a clean spike build or consuming time on a CFD case.
        child = """
import os, sys, json
from pathlib import Path
opts = dict(zip(sys.argv[1::2], sys.argv[2::2]))
out = Path(opts["--out"])
out.mkdir()
Path(opts["--rss-file"]).write_text("peakRssBytes 1024\\n")
info = dict(gitSha="abc", threadsRequested=int(opts["--threads"]),
            CRYO_SOLVER_THREADS=os.getenv("CRYO_SOLVER_THREADS"),
            CRYO_HOST_THREADS=os.getenv("CRYO_HOST_THREADS"))
(out / "run-info.json").write_text(json.dumps(info))
(out / "result.json").write_text("{}")
"""
        with TemporaryDirectory() as tmp, patch.dict(runner.os.environ,
                                                      CRYO_HOST_THREADS="4", CRYO_SOLVER_THREADS="3"):
            root = Path(tmp)
            for width in (1, 0, 8):
                run = runner.execute(root, "fixture", f"t{width}", sys.executable, ["-c", child],
                                     width, {"gitSha": "abc"})
                info = runner.read(run / "run-info.json")
                self.assertIsNone(info["CRYO_SOLVER_THREADS"])
                self.assertEqual(info["CRYO_HOST_THREADS"], "1" if width == 1 else None)
                self.assertEqual(info["threadsRequested"], width)
                self.assertFalse((run / "out").exists())
                self.assertTrue((run / "result.json").is_file())
                self.assertNotIn("elapsedNs", runner.read(run / "execution.json"))
                with self.assertRaises(FileExistsError):
                    runner.execute(root, "fixture", f"t{width}", sys.executable, ["-c", child],
                                   width, {"gitSha": "abc"})
            self.assertEqual(runner.os.environ["CRYO_HOST_THREADS"], "4")
            self.assertEqual(runner.os.environ["CRYO_SOLVER_THREADS"], "3")

    def test_driver(self):
        def fake(root, label, name, exe, args, width, build, *, timed, timeout):
            run = root / label / name
            run.mkdir(parents=True)
            runner.save(run / "execution.json", dict(timed=timed, elapsedNs=5, loaded=False, exitCode=0))
            runner.save(run / "result.json", dict(schema="example", status="converged"))
            (run / "history.tsv").write_bytes(b"step\n1\n")
            (run / "rss.txt").write_bytes(b"peakRssBytes 1048576\n")
            if "--save-field" in args:
                (run / "field.bin").write_bytes(b"\x00\x01")
            return run

        with TemporaryDirectory() as tmp, patch.object(repeat, "execute", side_effect=fake):
            root = Path(tmp) / "series"
            cfg = opts(out=root)
            jobs = matrix.variants(["F1", "F7"], cfg)
            with redirect_stdout(StringIO()):
                self.assertTrue(repeat.run_series(cfg, jobs, None, {"gitSha": "abc"}))
                summarize.summarize(root, False)
            manifest = runner.read(root / "series.json")
            for label in jobs:
                self.assertTrue((root / label / "repeat-sha256.txt").read_text().endswith("IDENTICAL\n"))
                self.assertFalse(runner.read(root / label / "t1-02" / "execution.json")["timed"])
            (root / "F7" / "td-02" / "field.bin").write_bytes(b"\xff")
            with redirect_stdout(StringIO()) as captured:
                self.assertFalse(repeat.verify(root, manifest))
            self.assertIn("DIFF: field.bin td-02", captured.getvalue())


if __name__ == "__main__":
    unittest.main()
