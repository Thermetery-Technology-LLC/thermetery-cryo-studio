"""List the files that several specs change, from each spec's change table.
usage: python -I hotfiles.py <specs_dir>
"""
import glob, os, re, sys
from collections import defaultdict

sys.stdout.reconfigure(encoding="utf-8")
root = sys.argv[1]
by_file = defaultdict(dict)
ROW = re.compile(r"^\|\s*`([^`|]+)`\s*\|\s*([A-Za-z]+)\s*\|")
for p in sorted(glob.glob(os.path.join(root, "[12]?-*.md"))):
    tag = os.path.basename(p)[:2]
    for line in open(p, encoding="utf-8"):
        m = ROW.match(line)
        if m and "/" in m.group(1) or (m and "." in m.group(1)):
            by_file[m.group(1).strip()][tag] = m.group(2).lower()
print("files in change tables:", len(by_file))
hot = sorted(((len(v), f, v) for f, v in by_file.items() if len(v) >= 3), reverse=True)
print("files changed by 3 or more specs:", len(hot))
for n, f, v in hot:
    print(f"{n:2d}  {f}  <- {' '.join(sorted(v))}")
# overlap of 2C with the early solver and export work
def files(tag):
    return {f for f, v in by_file.items() if tag in v}
for a, b in [("2C", "2B"), ("2C", "2D"), ("2C", "1C"), ("2C", "1A"), ("2B", "1C"), ("2B", "1A"), ("1C", "1A"), ("2D", "1C"), ("1B", "1A"), ("2E", "2D"), ("2F", "2D")]:
    s = sorted(files(a) & files(b))
    print(f"{a}&{b}: {len(s)}", "; ".join(os.path.basename(x) for x in s)[:300])
