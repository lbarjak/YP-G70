# Display behaviour and stabilization

The panel belongs to the Android framework: the compositor inside `system_server`
composes layers into `/dev/graphics/fb0` and the status bar, keyguard and
launcher keep drawing over whatever a native application puts there. This
document records what a native application can and cannot control, and what the
display stabilization work in TASK-007 changed.

Background and measurements: `reports/TASK-004_display_investigation.md` and
`reports/TASK-007_display_stabilization.md`.

## What the kernel gives us

| Property | Value | Consequence |
|---|---|---|
| device | `/dev/graphics/fb0` (`s3cfb`) | `/dev/fb0` does not exist on this image |
| visible | 480 × 800 | the part of the mapping that can be on screen |
| virtual | 480 × 1600 | two full pages: the panel is double buffered |
| stride | 1920 bytes | equals 480 × 4, so a page is one contiguous block |
| page | 1 536 000 bytes | one full-frame copy costs 6.5 ms cold, 14–16 ms sustained |
| bpp | 32, BGRA | the port renders ARGB8888 |
| `yoffset` | 0 in every run we measured | the driver did not flip pages while a native app ran |

Everything is discovered with `FBIOGET_VSCREENINFO` / `FBIOGET_FSCREENINFO`;
nothing is hard-coded. `fb1`–`fb4` have no backing memory (`smem_start=0`) and
must not be touched.

## Viewport: the status bar is not ours (TASK-014)

The top **38 rows** of the panel belong to the Android status bar. The
application owns rows `[38, 800)`, i.e. a **480 × 762** surface, and:

- `lv_display_create()` is called with 480 × 762, so LVGL never sees the strip;
- every flush and every full-frame blit is shifted down by `y_offset`
  (`fbdev_port_init_ex(..., y_offset)`), and `viewport_rows()` guarantees the
  first row written is never below `y_offset`, in **either** framebuffer page;
- a write that would touch the strip is refused and counted as `guard_blocks`
  (0 in every run so far);
- touch coordinates are shifted the other way (`evdev_port_set_statusbar()`), a
  press that starts in the strip is dropped, and a press that leaves the surface
  is **released at the boundary** so no widget can be left stuck.

`src/viewport.c` holds the arithmetic and the touch state machine, free of LVGL
and ioctls, and `tests/host/test_viewport.c` (41 checks) covers mapping, clipping
and boundary release. The HMI defaults are now `--display shadow --refresh 5
--statusbar 38`; `--statusbar 0` restores full-screen drawing, and
`--display direct` restores the legacy write path.

Measured on the device with the display-only harness: 39–40 blits in 8 s at 5 Hz,
`guard_blocks=0`, and the status-bar rows (0–37 and 800–837) hash-identical before
and after the run. One run also observed a real `page_switch` — the first time the
driver flipped pages — and the blit followed it correctly.

## Two write strategies (`src/fbdev_port.c`)

`FBDEV_MODE_DIRECT` (default, unchanged behaviour): every LVGL flush copies its
area straight into the page that is displayed right now. `yoffset` is read for
each flush, so a page flip by the driver cannot silently send our pixels into the
invisible buffer — the latent bug recorded in TASK-004 §5 is closed.

`FBDEV_MODE_SHADOW` (opt-in): LVGL flushes composite into a 1.5 MB full-frame
shadow buffer owned by the application, and `fbdev_port_present()` copies the
whole shadow into the displayed page at a bounded rate (`--refresh event|1|5|10`).

Cost on the device, 10 s runs of the stabilization harness:

| mode | CPU (% of one core) | presented frames/s | blit avg | blit max |
|---|---|---|---|---|
| direct | 32.1 | – | – | – |
| shadow, event driven | 60.2 | 25.1 | 14.0 ms | 37.9 ms |
| shadow, 10 Hz | 46.0 | 9.7 | 15.3 ms | 45.6 ms |
| shadow, 5 Hz | 38.3 | 4.9 | 15.7 ms | 42.2 ms |
| shadow, 1 Hz | 33.0 | 1.0 | 15.2 ms | 17.4 ms |

Shadow mode at 1–5 Hz therefore costs ~1–6 percentage points over the legacy
path, and buys coherent frames: every frame on the panel comes from one memcpy of
one buffer, so it cannot mix two animation ticks.

## What it does not buy

Ownership. Measured with the harness frame left on screen: within 20 s Android
repainted the status bar (rows 0–37) and the lock-screen clock block (rows 520–760)
into our frame; during another idle period the framework replaced the whole
screen with the keyguard. A full-frame redraw is a mitigation that reduces tearing
and stale content of *our* frames; it cannot stop the compositor from overwriting
them.

Restoration on exit is also not ours to do: the app stops drawing and lets Android
repaint. No snapshot is restored automatically (that would fight the compositor and
re-introduce stale content).

## Harness

`apps/display_stab/` renders a hostile pattern (moving full-width band, static
grid, counters) through the real LVGL pipeline and the real port. It opens no
input device and does no networking, so it is safe to run while the MQTT safety
gate is closed.

```bash
make stab && make deploy-stab
make run-stab                  # shadow, event driven, 10 s
make run-stab SHADOW=0         # legacy direct mode
make run-stab HZ=5 SECONDS=20  # shadow, 5 Hz, 20 s
make stop-stab                 # emergency stop via the pid file
```

## Limits

- No vsync: a full-frame copy is not synchronised with the panel, it only removes
  the *composition* tearing, not the scan-out tearing.
- The blit is ~110–245 MB/s, far below what the memory bus can do; it degrades when
  the display controller and the compositor are active.
- Within-run tearing could not be measured: a readback of the 1.5 MB page takes
  ~14 ms itself, so it cannot observe a 15 ms frame atomically.
- Panel power, brightness and the status bar remain framework-owned; see the APK
  study in the TASK-007 report.
