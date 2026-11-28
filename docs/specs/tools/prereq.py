"""Print, per build step, the sentences that state an ordering or prerequisite.
usage: python -I prereq.py <specs_dir> [spec-prefix ...]
"""
import glob, os, re, sys

sys.stdout.reconfigure(encoding="utf-8")
root = sys.argv[1]
only = sys.argv[2:]
KEY = re.compile(r"\b(needs?|Needs?|after|After|before|Before|merged?|Merge|lands?|Land|own PR|prerequisite|Prerequisite|first PR|ships? alone|shippable)\b")
for p in sorted(glob.glob(os.path.join(root, "[12]?-*.md"))):
    tag = os.path.basename(p)[:2]
    if only and tag not in only:
        continue
    t = open(p, encoding="utf-8").read()
    m = re.search(r"^## Build steps.*?$(.*?)(?=^## )", t, flags=re.S | re.M)
    if not m:
        print(tag, "NO BUILD STEPS SECTION")
        continue
    body = m.group(1)
    steps = re.split(r"(?m)^(?=\d+\. \*\*)", body)
    for s in steps:
        h = re.match(r"(\d+)\. \*\*([^*]+)\*\*", s)
        if not h:
            continue
        print(f"{tag}.{h.group(1)} {h.group(2)}")
        flat = re.sub(r"\s+", " ", s[h.end():])
        for sent in re.split(r"(?<=[.;])\s+", flat):
            if KEY.search(sent) and re.search(r"\b[12][A-F]\b|step \d|PR\b", sent):
                print("     -", sent[:260])
