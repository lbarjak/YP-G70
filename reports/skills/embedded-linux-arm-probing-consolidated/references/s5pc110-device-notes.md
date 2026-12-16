# Dated device notes — S5PC110, Android 2.3.6, s3cfb

Everything here was measured on **one** device (Samsung YP-G70, `GINGERBREAD.XXKPL`,
Android 2.3.6, kernel 2.6.35.7, Cortex-A8 1 GHz, 385 MB usable RAM) and is kept
because it is the soil this skill grew in. None of it is a rule about ARM Linux:
re-measure before relying on any line, and treat a difference as information rather
than as a driver bug.

## Framebuffer

```
node            /dev/graphics/fb0   (no /dev/fb0 at all; fb1..fb4 exist, smem_len 0)
visible         480 x 800
virtual         480 x 1600        (two pages, double buffered)
bpp             32                BGRA: r=16 g=8 b=0 a=24
line_length     1920              (= 480 * 4)
smem_len        3 072 000         (= 1920 * 1600)
page            1 536 000 bytes
```

- `yoffset` stayed 0 in every early run; a real `page_switch` was observed only much
  later, so "the driver never flips" was a correct observation at the time and a
  wrong generalisation afterwards.
- Full-frame copy: 6.5 ms isolated, 14–16 ms sustained (see SKILL §7 for the budget).

## Input

```
/dev/input/event5   cytma340_input   ABS_MT_POSITION_X 0..479, Y 0..799
```

- Advertises `BTN_TOUCH` (bit 330), never emits it; contact is `ABS_MT_TOUCH_MAJOR`
  0x0a/0x00 with `SYN_MT_REPORT`+`SYN_REPORT`. Type A decoding by observed events.
- `/dev/input/` also holds event2/3/4, mouse0, mice; the touch panel is event5.

## Backlight and power

```
/sys/class/backlight/s5p_bl/brightness    172 while awake, readable by shell
/sys/class/backlight/s5p_bl/actual_brightness  same value
/sys/class/leds/                          does not exist
```

`dumpsys power` (values seen on this build):

```
mIsPowered=true mPowerState=3          (SCREEN_BRIGHT_BIT|SCREEN_ON_BIT)
mPowerState=SCREEN_BRIGHT_BIT SCREEN_ON_BIT
mDimScreen=true mStayOnConditions=0
mScreenOffReason=3 mUserState=3
mKeylightDelay=3000 mDimDelay=590000 mScreenOffDelay=7000
mScreenOffTimeoutSetting=600000 mMaximumScreenOffTimeout=2147483647
```

Do not read `mScreenOffTimeoutSetting` as "the panel sleeps after 10 minutes": an
idle device kept `mPowerState=3` and `brightness=172` for 6 minutes of sampling while
`mScreenOffTime` climbed past 740 s. The effective timeout comes from settings, not
from that field. `[N]` — the sleep transition itself was never observed by the agent;
the owner confirmed that a manual sleep/wake returns to the HMI `[O]`.

## Android 2.3 toolbox

Missing: `uname`, `grep`, `sed`, `head`, `awk`, `wc`, `pidof`, `time`, `md5sum`,
`pgrep`, `od`, `which`, `ls -l` colours… `rm` rejects `-f`. `kill -TERM` is silently
ignored (use `kill -15`). `head -c` absent, so binary inspection runs on the host.
`/system/bin/sh` exists, `/bin/sh` does not.

## Boot chain (summary — details in `references/boot-chain-and-firmware.md`)

iROM (BL0) → BL1 in 96 KB iRAM → PBL → SBL → OS. Primary boot source latched from
soldered `OM[5:0]` resistors. MMC boot tries channel 0 first; the card slot is on
channel 2 and only reachable after a failed first boot. Resolve channels from
`/sys/class/mmc_host` (`s3c-sdhci.N` = channel N), never from block-device index:
eMMC ch0, microSD ch2, BCM4329 SDIO Wi-Fi ch3 on this device `[V]`.

Firmware: the stock package was never obtainable anonymously (SamMobile 403/Akamai,
FOTA `Access Denied`, mirrors dead); the SoC user manual, a 64 KB `irom.dump` and
`irom.dis` from `github.com/OSLL/boots` were. `fw_bcm4329.bin` is **absent** from
`/vendor/firmware/`, so the Wi-Fi module cannot be loaded by a hypothetical native
boot.

## What none of this buys you

- Display ownership: not obtainable from user space on this SoC generation `[V]`.
- A reliable self-test of sleep/lock behaviour: it needs a human hand (§8 of
  `SKILL.md`).
