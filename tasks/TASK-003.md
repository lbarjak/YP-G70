# TASK-003 – Cypress Type A touch decoder correction

Read HERMES_WORKING_RULES.md. Continue from feature/lvgl-smoke-test on a new feature/touch-decoder-fix branch.

## Human observations
Unlocked screen displays the LVGL UI except Android status bar. Locked screen shows Android with LVGL dynamic fields overlaid. Coordinates and event counters change on touch; Android does not react while grabbed. LVGL buttons do not respond. Physical rendering and event delivery verified, button interaction not verified.

## Actual getevent trace
Single tap, application stopped:
```
0003 0035 000000ba
0003 0036 00000255
0003 0032 000001cb
0003 0030 0000000a
0000 0002 00000000
0000 0000 00000000
0003 0035 000000ba
0003 0036 00000255
0003 0032 000001cb
0003 0030 00000000
0000 0002 00000000
0000 0000 00000000
```

## Diagnosis and implementation
src/evdev_decode.c ignores ABS_MT_TOUCH_MAJOR when have_btn_touch is true. Cypress advertises BTN_TOUCH but emits none in this trace. Implement explicit Cypress Type A contact decoding: TOUCH_MAJOR > 0 means pressed, zero means released; commit coherent state at SYN_REPORT. Preserve support for genuine BTN_TOUCH devices. Do not rely solely on advertised capabilities. Ensure rapid press/release pairs are not lost when draining multiple frames in one LVGL read callback; inspect evdev_port.c and use appropriate buffering/continue_reading if necessary. Keep scope single-finger; document limitations.

Add regression tests replaying the exact trace with have_btn_touch=true, movement while held, rapid taps, release, and existing BTN_TOUCH behavior. Run all existing tests, build, deploy, verify native startup and safe grab release. Request human button test; do not mark it verified prematurely.

Do not change display ownership or power management, root, firmware, system services or system files. No unrelated changes.

Commit and push sources, tests, raw trace as text and reports/TASK-003_touch_decoder.md. Do not merge. Give exact human test command. Stop and wait for supervisor. Final line KÉSZ after successful push, otherwise ELAKADT.
