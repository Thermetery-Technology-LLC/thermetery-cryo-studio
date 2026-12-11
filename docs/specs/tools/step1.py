"""Print what a brief for one build step needs: the step text, the acceptance tests, the change table.
usage: python -I step1.py <specs_dir> <spec-prefix> <step-number> [maxcell]
"""
import glob, os, re, sys

sys.stdout.reconfigure(encoding="utf-8")
root, tag, step = sys.argv[1], sys.argv[2], sys.argv[3]
maxcell = int(sys.argv[4]) if len(sys.argv) > 4 else 230
p = glob.glob(os.path.join(root, tag + "-*.md"))[0]
t = open(p, encoding="utf-8").read()
print("FILE", os.path.basename(p))
print("HEAD", " | ".join(l for l in t.split("\n")[:8] if l.strip())[:700])


def section(name):
    m = re.search(r"^## " + name + r".*?$(.*?)(?=^## )", t, flags=re.S | re.M)
    return m.group(1) if m else ""


bs = section("Build steps")
for s in re.split(r"(?m)^(?=\d+\. \*\*)", bs):
    if s.startswith(step + ". "):
        print("\nSTEP", s.strip())
print("\nTESTS")
at = section("Acceptance tests")
for s in re.split(r"(?m)^(?=\d+\. \*\*)", at):
    h = re.match(r"(\d+)\. \*\*([^*]+)\*\*\s*\(([^)]*)\)", s)
    if not h:
        continue
    where = re.search(r"Where:\s*(.*)", s)
    print(f" {h.group(1)}. {h.group(2)} ({h.group(3)}) :: {where.group(1)[:200] if where else ''}")
print("\nCHANGES")
ch = section("Changes by file")
for line in ch.split("\n"):
    m = re.match(r"\|\s*`([^`]+)`\s*\|\s*([A-Za-z]+)\s*\|\s*(.*?)\s*\|\s*$", line)
    if m:
        print(f" {m.group(2):6s} {m.group(1)} :: {m.group(3)[:maxcell]}")
