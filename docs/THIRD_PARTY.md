# Third-party components and licences

This project links three third-party components and compiles against the Linux UAPI
headers. None of them changes the project's own licensing, which is **still undecided**
(see the README: there is deliberately no `LICENSE` file yet).

| Component | Version / pin | Licence | How it is used | Obligations |
|---|---|---|---|---|
| **LVGL** | 9.2.2, commit `7f07a129e8d77f4984fff8e623fd5be18ff42e74` | MIT | statically linked into `lvgl_smoke`, `mqtt_hmi`, `display_stab`, and into the host preview tool | keep the copyright notice and permission text with the source |
| **MQTT-C** | pinned by `scripts/fetch_mqtt_c.sh` | MIT | statically linked into `mqtt_hmi` and the host simulator | same |
| **Montserrat** (LVGL-bundled subsets) | as shipped by LVGL 9.2.2 | SIL Open Font License 1.1 | compiled into the font data used by the UI | do not sell the fonts on their own; keep the OFL notice; do not use the reserved font name for modified versions |
| **Linux kernel UAPI headers** | host toolchain (`arm-linux-gnueabi-gcc` 15.2.0) | GPL-2.0 WITH Linux-syscall-note | `#include <linux/fb.h>`, `<linux/input.h>` at compile time | the syscall-note exception means no GPL obligation attaches to the binaries |

Everything else in this repository is original work by the project (code, docs,
reports). No GPL or copyleft code is linked into the shipped binaries.

## What is *not* vendored

`third_party/` is not tracked. `make build` fetches LVGL and MQTT-C at the pinned
commits into `third_party/`, and `third_party/` is gitignored, so the repository
contains no third-party source and no third-party binaries. That keeps the licence
surface small and the pins explicit; it also means a fresh clone needs network access
on the first build.

## Fonts

The UI uses LVGL's bundled Montserrat subsets (ASCII only). Adding another font means
adding its licence to this table — a font file without a licence is a release blocker.

## Before publishing a release

1. Decide the project licence (owner's decision, not the agent's).
2. Re-check the pins in `scripts/fetch_lvgl.sh` and `scripts/fetch_mqtt_c.sh` against
   the licences above.
3. Confirm that any photo added under `docs/images/` is the owner's own work and has
   its metadata stripped (see `docs/images/README.md`).
4. Include the MIT and OFL notices in whatever distribution package is produced; the
   binaries alone are not sufficient notice.
