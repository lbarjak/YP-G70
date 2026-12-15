# Samsung YP-G70 – Hardware Discovery

Discovery date: 2026-12-15

## System

- Model: Samsung Galaxy S WiFi 5.0 (YP-G70)
- Android: 2.3.6
- Kernel: Linux 2.6.35.7
- Kernel build: April 26, 2012
- Hardware identifier: SMDKC110
- SoC: Samsung S5PC110 Hummingbird
- CPU: ARM Cortex-A8
- Architecture: ARMv7-A
- CPU extensions: NEON, VFPv3
- CPU cores: 1
- MemTotal: 385576 kB
- Swap: none

## ADB

- USB vendor/product ID: 04e8:685e
- USB debugging: enabled
- Shell UID: 2000
- Shell GID: 2000
- Root access: not available through su
- Writable deployment directory: /data/local/tmp/

Shell supplementary groups:

    graphics, input, log, mount, adb,
    sdcard_rw, net_bt_admin, net_bt, inet

## Display

- Driver: s3cfb
- Primary device: /dev/graphics/fb0
- Additional devices: fb1, fb2, fb3, fb4
- Physical resolution: 480 x 800
- Virtual resolution: 480 x 1600
- Bits per pixel: 32
- Pixel format: BGRA
- Framebuffer size: 3072000 bytes
- Double buffering
- Device permissions: root:graphics, 0660

Verified:

- Direct framebuffer read
- Direct framebuffer write
- mmap2 with MAP_SHARED
- Correct RGB color rendering
- Access without root privileges

Android graphics remain active and may overwrite
framebuffer contents.

## Touchscreen

- Controller: Cypress CYTMA340
- Driver name: cytma340_input
- Device: /dev/input/event5
- Device permissions: root:input, 0660
- X range: 0-479
- Y range: 0-799

Observed multitouch events:

| Code | Name |
|---|---|
| 0x35 | ABS_MT_POSITION_X |
| 0x36 | ABS_MT_POSITION_Y |
| 0x32 | ABS_MT_WIDTH_MAJOR |
| 0x30 | ABS_MT_TOUCH_MAJOR |

Observed touch-major values:

- 10: finger touching
- 0: finger released

Coordinate scaling is not required.

Interactive drawing was successfully demonstrated.

## Input devices

| Device | Name |
|---|---|
| event0 | sec_jack |
| event1 | accelerometer_sensor |
| event2 | mmc328x |
| event3 | orientation_sensor |
| event4 | s3c-keypad |
| event5 | cytma340_input |

## Audio

- ALSA card: smdkc110 mc1n2
- Device directory: /dev/snd/
- Playback device: pcmC0D0p
- Capture device: pcmC0D0c
- Device ownership: system:audio

Direct audio access has not been verified.
The ADB shell is not a member of the audio group.

## Wireless and peripherals

Discovered platform devices and drivers:

- bcm4329_wlan.1
- dhd
- bthid
- pvrsrvkm
- max8998-pmic
- s3c-usbgadget
- android_usb
- usb_mass_storage
- rndis
- Si4709_driver
- vibrator

Native access has not yet been tested.

## Storage

- Internal storage: mmcblk0, approximately 8 GB
- External microSD: mmcblk1, approximately 8 GB
- Internal filesystem: RFS
- External filesystem: VFAT

Internal partitions include system, dbdata, cache,
data and user storage.

No partitions have been modified.

## Native execution

Host compiler:

    arm-linux-gnueabi-gcc 15.2.0

Verified build flags:

    -march=armv7-a
    -marm
    -Os
    -static
    -nostdlib
    -fno-pie
    -no-pie
    -fno-stack-protector

Verified ARM EABI system calls:

| Number | System call |
|---|---|
| 1 | exit |
| 3 | read |
| 4 | write |
| 5 | open |
| 6 | close |
| 19 | lseek |
| 91 | munmap |
| 192 | mmap2 |

## Outstanding investigations

- Compatible libc
- LVGL integration
- Framebuffer ioctl parameters
- Exclusive touchscreen access
- Android graphics coexistence
- Display power management
- Native networking
- Audio permissions
- Bootloader capabilities
- Mainline Linux compatibility

## Safety status

Original firmware and kernel remain unchanged.
All experiments have been performed without rooting.
