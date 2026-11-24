# stb (stb_image_write only)

- **Upstream:** https://github.com/nothings/stb
- **Version:** stb_image_write v1.16 (the header's first line reads
  `/* stb_image_write - v1.16 - public domain - http://nothings.org/stb`)
- **Commit:** `a570af1f275acc0efac14ead09bcd6fbc961c98c` (2022-03-13, "stb_image_write: silence C++
  warnings for = {0}"), the last change to `stb_image_write.h` before 2026: the file as it stood on
  stb's master branch from March 2022 until June 2026. The v1.16 release commit is `1ee679ca`
  (2021-07-12); this commit adds only the `= {0}` warning fix on top of it.
- **License:** `MIT OR Unlicense`, the upstream dual licence (see `LICENSE`, and the same text at the
  end of the header).
- **Files fetched (raw, per file, no archive), 2026-11-24:**
  - `stb_image_write.h` from
    `https://raw.githubusercontent.com/nothings/stb/a570af1f275acc0efac14ead09bcd6fbc961c98c/stb_image_write.h`
    — SHA256 `39338e4875cfcd13c391bc96e78757b912d9ed27c0cf9d19db06eb8ce09ec23d`
  - `LICENSE` from
    `https://raw.githubusercontent.com/nothings/stb/a570af1f275acc0efac14ead09bcd6fbc961c98c/LICENSE`
    — SHA256 `bebfe904b14301657e4e5d655c811d51fd31b97c455b9cc2d8600d6bac6cff63`

## Trim description

Only `stb_image_write.h` and the licence are vendored; the rest of the stb repository is not.
Unmodified. Used by `native/apps/cryostudio/png_write.cpp` (E17 1C.6, File > Export PNG items), the
single translation unit that defines `STB_IMAGE_WRITE_IMPLEMENTATION`, with `STB_IMAGE_WRITE_STATIC`
(every stb symbol stays private to that unit) and `STBI_WRITE_NO_STDIO` (encoding is to memory only;
the app writes the bytes itself). The directory is a SYSTEM include path for the targets that
compile `png_write.cpp`, so warnings from the vendored header stay out of the project's
`-Wall -Wextra -Werror` set while `png_write.cpp`'s own code stays strict. PNG output is
deterministic: stb's built-in deflate (fixed Huffman, or stored blocks when that is smaller) and its
per-row filter choice use integer arithmetic only, and no time chunk is written.

## Newer upstream versions (not taken)

Upstream changed `stb_image_write.h` again from June 2026 under the same v1.16 label, then released
v1.17 to v1.19 in November 2026 (for example `48d5fa5a` avoids an int overflow on very large images,
`91adb0ae` frees memory on a failed PNG allocation). Spec 1C names v1.16; these were not reviewed
for this step. Image sizes here are bounded by the window's framebuffer.
