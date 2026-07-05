# CoolProp build patches

Patches in this directory are `git apply`-ed to the CoolProp submodule tree at configure time
by `cmake/CoolProp.cmake` (each guarded by a per-patch stamp so re-configure is idempotent).

## Status (N0.2)

**Empty.** CoolProp v6.6.0 built cleanly under w64devkit GCC 16.1.0 with **no source patches**.
The only build prerequisites were:

1. Recursive submodule init of the externals the sources include:
   `Eigen`, `msgpack-c`, `fmtlib` (named in D-N1) plus `rapidjson`, `IF97`, `REFPROP-headers`
   (also `#include`d by CoolProp sources — the REFPROP backend TU compiles but is inert unless a
   REFPROP DLL is present at runtime).
2. The generated fluid-data headers from `dev/generate_headers.py` (run automatically by
   `cmake/CoolProp.cmake`; needs Python + git).

Neither is a source patch, so this directory stays empty until a real cross-compiler break needs
one.

## Adding a patch

1. Make the change in the submodule working tree, then:
   `cd native/third_party/CoolProp && git diff > ../patches/NNNN-short-description.patch`
2. Reset the submodule tree: `git checkout .`
3. Document it below (what broke, which compiler, why the patch is safe).
4. `cmake/CoolProp.cmake` picks up `*.patch` files here automatically on the next configure.

Per the N0.2 brief timebox: at most 3 serious fix attempts before committing what builds plus a
stuck-report. (Not reached — the build is clean.)

## Applied patches

_(none)_
