# ImPlot

- **Upstream:** https://github.com/epezent/implot (branch `master`)
- **Version / tag:** master, pinned commit
- **Commit:** `d65a2bef53d32502407de3a4be80f191e2f412d7`
- **License:** MIT (see `LICENSE`)
- **Archive fetched:** `https://github.com/epezent/implot/archive/d65a2bef53d32502407de3a4be80f191e2f412d7.tar.gz`
  — SHA256 `624bac9f5eb9559194a6ad4052148217f1c24db68151529208eafcd012fecbf9`

## Trim description

Kept (core library — links against our vendored Dear ImGui):
- `implot.h`, `implot_internal.h`, `implot.cpp`, `implot_items.cpp`

Dropped: `implot_demo.cpp`, `example/`, `README.md`, `TODO.md`.

Pinned to a commit rather than a release tag: ImPlot has not tagged a release compatible with a
current docking-branch ImGui, so master is the practical stable source (common vendoring practice).
