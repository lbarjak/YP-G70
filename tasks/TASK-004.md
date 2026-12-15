# TASK-004 – Display ownership investigation

Read HERMES_WORKING_RULES.md. Branch feature/display-investigation from feature/touch-decoder-fix.

## Record human validation of TASK-003
Actual physical run: 8 PRESS ME clicks, RESET after 4, EXIT after another 4. 10 presses, 10 releases, 31 frames, 124 ABS events, 0 KEY events, 62 SYN events, queue_overflow=0. btn_touch_cap=1, btn_touch_seen=0, contact_seen=1. Clean exit and exclusive grab released. User reports only a small central part of Android UI returned after EXIT; pressing physical Home restored the whole UI. Physical buttons verified; complete display restoration not verified. Do not claim visual diagnostics or highlight verified if not reported.

## Investigation only
Map fb0–fb4: permissions, sysfs, read-only FBIOGET queries, geometry, memory, available driver documentation and potential hardware overlay/window roles. Distinguish evidence from inference. Inspect current fbdev_port.c and main.c for restoration behavior. Investigate Android compositor coexistence, status bar, display blanking and power management via read-only observations. Identify safe non-root options for fullscreen display ownership, restoring Android UI and keeping panel awake, including a minimal Android companion if appropriate as a proposal only. Compare alternatives and recommend incremental experiments requiring approval. Do not assume framebuffer numbering equals layer order.

No framebuffer writes, mutating ioctls, input injection, Android service changes, APK installation, root, firmware, reboot, system file changes or power changes in this task. Read-only probes permitted; preserve their source and build instructions. No changes to application implementation. Document any unavailable data rather than bypassing permissions.

Commit and push reports/TASK-004_display_investigation.md and any read-only probe sources plus a human validation addendum for TASK-003. No merge. Stop after report; final line KÉSZ or ELAKADT.
