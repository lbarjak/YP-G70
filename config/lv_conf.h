/**
 * @file lv_conf.h
 * Minimal LVGL 9.2 configuration for the Samsung YP-G70 (S5PC110, s3cfb).
 *
 * Only the settings this project cares about are defined here; every other
 * option falls back to the defaults in lvgl/src/lv_conf_internal.h. That keeps
 * this file reviewable and makes an LVGL upgrade show up as a diff only where
 * behaviour could actually change.
 *
 * Display: 480x800, 32 bpp. The framebuffer is XRGB8888/BGRA in memory, so
 * LVGL is told ARGB8888 (little-endian byte order BGRA) - verified by
 * framebuffer read-back, not assumed.
 */

#ifndef LV_CONF_H
#define LV_CONF_H

/* ---- Colour depth ------------------------------------------------------ */
#define LV_COLOR_DEPTH 32

/* ---- Memory ------------------------------------------------------------ */
/* Static binary, no swap, MemFree hovers around 15 MB: keep the LVGL heap
 * deliberately small. Widgets are created once at start-up. */
#define LV_USE_STDLIB_MALLOC LV_STDLIB_BUILTIN
#define LV_MEM_SIZE (96 * 1024U)

/* ---- Tick / timing ----------------------------------------------------- */
/* CLOCK_MONOTONIC via clock_gettime(), supplied by main.c. */
#define LV_DEF_REFR_PERIOD 30 /* [ms] ~33 fps ceiling */
#define LV_USE_OS LV_OS_NONE

/* ---- Logging ----------------------------------------------------------- */
/* LV_USE_LOG 1 with a printf backend works on this platform (glibc printf is
 * verified) and is worth the few kB while the UI is being validated. */
#define LV_USE_LOG 1
#define LV_LOG_LEVEL LV_LOG_LEVEL_WARN
#define LV_LOG_PRINTF 1

/* ---- Fonts ------------------------------------------------------------- */
#define LV_FONT_MONTSERRAT_14 1
#define LV_FONT_MONTSERRAT_20 1
#define LV_FONT_MONTSERRAT_28 1
#define LV_FONT_DEFAULT &lv_font_montserrat_20

/* ---- Drivers ----------------------------------------------------------- */
/* This project ports fbdev and evdev itself (src/fbdev_port.c,
 * src/evdev_port.c) so that EVIOCGRAB ownership and event accounting stay
 * under application control. LVGL's own linux drivers stay off. */
#define LV_USE_LINUX_FBDEV 0
#define LV_USE_EVDEV 0

/* ---- Asserts ----------------------------------------------------------- */
/* A failing assert on a headless device must not silently reboot the app. */
#define LV_USE_ASSERT_NULL 1
#define LV_USE_ASSERT_MALLOC 1

#endif /* LV_CONF_H */
