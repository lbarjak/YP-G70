/* Display stabilization harness (TASK-007).
 *
 * Renders a deliberately hostile pattern through the real LVGL pipeline and the
 * real fbdev port, and reports what it cost. No network, no input device, no
 * replay: it cannot send anything anywhere, which keeps it outside the MQTT
 * safety gate and makes the numbers comparable between runs.
 *
 *   --mode direct|shadow     direct = legacy partial flush, shadow = full frame
 *   --refresh event|1|5|10   presenter rate limit (shadow mode only)
 *   --seconds N              bounded runtime (default 10)
 *   --buf-lines N            partial render buffer height (default 80)
 *   --fb NODE                framebuffer node (default /dev/graphics/fb0)
 *   --pidfile PATH           where to leave the pid for the emergency stop
 *   --statusbar N            reserve the top N rows (TASK-014 viewport check)
 *
 * The pattern: a full-width gradient band that moves every tick (so a torn
 * frame is obvious), a counter, and a static grid that must never break up.
 */
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "lvgl.h"
#include "fbdev_port.h"

static volatile sig_atomic_t g_stop;

static void on_signal(int sig)
{
    (void)sig;
    g_stop = 1;
}

static void write_pidfile(const char *path)
{
    FILE *f = fopen(path, "w");
    if (!f) {
        fprintf(stderr, "pidfile: cannot write %s: errno=%d (%s)\n", path, errno, strerror(errno));
        return;
    }
    fprintf(f, "%ld\n", (long)getpid());
    fclose(f);
    printf("pidfile: %s pid=%ld\n", path, (long)getpid());
}

static uint32_t tick_cb(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)((uint64_t)ts.tv_sec * 1000u + (uint64_t)(ts.tv_nsec / 1000000));
}

static int64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* utime + stime of this process, in milliseconds. */
static long cpu_ms(void)
{
    FILE *f = fopen("/proc/self/stat", "r");
    if (!f) return -1;

    char buf[512];
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;

    /* Fields after the parenthesised command name: state, ppid, ... start at
     * the first space after the last ')'. utime is field 14, stime 15. */
    char *p = strrchr(buf, ')');
    if (!p) return -1;
    p++;

    long utime = 0, stime = 0;
    /* Skip 11 fields (state .. cmajflt) then read utime, stime. */
    for (int i = 0; i < 11; i++) {
        while (*p == ' ') p++;
        while (*p && *p != ' ') p++;
    }
    if (sscanf(p, "%ld %ld", &utime, &stime) != 2) return -1;

    long hz = sysconf(_SC_CLK_TCK);
    if (hz <= 0) hz = 100;
    return (long)((utime + stime) * 1000 / hz);
}

struct ui {
    lv_obj_t *band;
    lv_obj_t *counter;
    lv_obj_t *fps;
    lv_obj_t *grid;
    int tick;
};

static void anim_cb(lv_timer_t *t)
{
    struct ui *u = lv_timer_get_user_data(t);
    u->tick++;

    /* A 40px tall band that sweeps the screen: any incompletely updated frame
     * shows up as a discontinuity in the band. */
    int32_t y = (u->tick * 7) % (int32_t)(lv_display_get_vertical_resolution(NULL) - 40);
    lv_obj_set_pos(u->band, 0, y);

    lv_label_set_text_fmt(u->counter, "tick %d", u->tick);
    lv_label_set_text_fmt(u->fps, "phase %d", u->tick % 100);
}

static void build_ui(struct ui *u, uint32_t xres, uint32_t yres)
{
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x101820), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    /* Static grid: horizontal hairlines every 40 px. If a frame is composed of
     * pieces taken at different times, these lines break. */
    u->grid = lv_obj_create(scr);
    lv_obj_remove_style_all(u->grid);
    lv_obj_set_size(u->grid, (int32_t)xres, (int32_t)yres);
    lv_obj_set_pos(u->grid, 0, 0);
    lv_obj_set_style_border_width(u->grid, 0, 0);
    for (uint32_t y = 40; y < yres; y += 40) {
        lv_obj_t *line = lv_obj_create(scr);
        lv_obj_remove_style_all(line);
        lv_obj_set_size(line, (int32_t)xres, 1);
        lv_obj_set_pos(line, 0, (int32_t)y);
        lv_obj_set_style_bg_color(line, lv_color_hex(0x20404f), 0);
        lv_obj_set_style_bg_opa(line, LV_OPA_COVER, 0);
    }

    u->band = lv_obj_create(scr);
    lv_obj_remove_style_all(u->band);
    lv_obj_set_size(u->band, (int32_t)xres, 40);
    lv_obj_set_pos(u->band, 0, 0);
    lv_obj_set_style_bg_color(u->band, lv_color_hex(0x2aa0ff), 0);
    lv_obj_set_style_bg_opa(u->band, LV_OPA_COVER, 0);

    u->counter = lv_label_create(scr);
    lv_obj_set_style_text_font(u->counter, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(u->counter, lv_color_hex(0xffffff), 0);
    lv_obj_set_pos(u->counter, 16, 60);

    lv_obj_t *title = lv_label_create(scr);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(0xe0e0e0), 0);
    lv_label_set_text(title, "display stabilization harness");
    lv_obj_set_pos(title, 16, 16);

    u->fps = lv_label_create(scr);
    lv_obj_set_style_text_font(u->fps, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(u->fps, lv_color_hex(0x9ad0ff), 0);
    lv_obj_set_pos(u->fps, 16, 100);
}

static void usage(const char *argv0)
{
    printf("usage: %s [options]\n"
           "  --mode direct|shadow   write strategy (default shadow)\n"
           "  --refresh event|1|5|10 presenter rate limit (default event)\n"
           "  --seconds N            run time, default 10\n"
           "  --buf-lines N          partial render buffer rows, default 80\n"
           "  --fb NODE              framebuffer node, default /dev/graphics/fb0\n"
           "  --pidfile PATH         pid file, default /data/local/tmp/display_stab.pid\n"
           "  --statusbar N          reserve the top N panel rows (default 0)\n"
           "This program does no networking and opens no input device.\n", argv0);
}

int main(int argc, char **argv)
{
    const char *fb_node = "/dev/graphics/fb0";
    int mode = FBDEV_MODE_SHADOW;
    uint32_t refresh_hz = 0;
    int seconds = 10;
    int buf_lines = 80;
    const char *pidfile = "/data/local/tmp/display_stab.pid";
    int statusbar = 0;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--mode") && i + 1 < argc) {
            const char *m = argv[++i];
            if (!strcmp(m, "shadow")) mode = FBDEV_MODE_SHADOW;
            else if (!strcmp(m, "direct")) mode = FBDEV_MODE_DIRECT;
            else { printf("unknown mode %s\n", m); return 2; }
        } else if (!strcmp(argv[i], "--refresh") && i + 1 < argc) {
            const char *r = argv[++i];
            if (!strcmp(r, "event")) refresh_hz = 0;
            else refresh_hz = (uint32_t)atoi(r);
        } else if (!strcmp(argv[i], "--seconds") && i + 1 < argc) {
            seconds = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "--buf-lines") && i + 1 < argc) {
            buf_lines = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "--fb") && i + 1 < argc) {
            fb_node = argv[++i];
        } else if (!strcmp(argv[i], "--pidfile") && i + 1 < argc) {
            pidfile = argv[++i];
        } else if (!strcmp(argv[i], "--statusbar") && i + 1 < argc) {
            statusbar = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) {
            usage(argv[0]);
            return 0;
        } else {
            printf("unknown option %s\n", argv[i]);
            usage(argv[0]);
            return 2;
        }
    }

    if (seconds <= 0 || seconds > 600) {
        printf("refusing a runtime of %d s (1..600)\n", seconds);
        return 2;
    }

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    if (pidfile) write_pidfile(pidfile);

    /* LVGL must be up before the port creates a display object. */
    lv_init();
    lv_tick_set_cb(tick_cb);

    struct fbdev_port fb;
    int rc = fbdev_port_init_ex(&fb, fb_node, buf_lines, mode, refresh_hz, statusbar);
    if (rc != 0) {
        printf("display_stab: framebuffer init failed (%d)\n", rc);
        return 1;
    }

    fbdev_port_print(&fb);
    printf("display_stab: mode=%s refresh=%s seconds=%d statusbar=%d view=%dx%d\n",
           mode == FBDEV_MODE_SHADOW ? "shadow" : "direct",
           refresh_hz ? "limited" : "event", seconds, statusbar, fb.xres, fb.view_h);

    struct ui u;
    memset(&u, 0, sizeof u);
    build_ui(&u, fb.xres, fb.yres);
    lv_timer_create(anim_cb, 33, &u);   /* ~30 Hz content change */

    const int64_t t_start = now_ms();
    const long cpu_start = cpu_ms();
    uint64_t loops = 0;
    uint64_t presents = 0;

    while (!g_stop && (now_ms() - t_start) < (int64_t)seconds * 1000) {
        uint32_t idle = lv_timer_handler();
        presents += (uint64_t)fbdev_port_present(&fb);
        loops++;

        if (idle > 5) idle = 5;
        if (idle) usleep(idle * 1000);
    }

    const int64_t wall = now_ms() - t_start;
    const long cpu_end = cpu_ms();

    /* Leave the harness frame on screen on purpose: restoring a snapshot would
     * fight Android and is exactly what the task forbids doing automatically. */

    printf("\n-- run summary --\n");
    printf("display_stab: wall_ms=%lld loops=%llu presents=%llu\n",
           (long long)wall, (unsigned long long)loops, (unsigned long long)presents);
    printf("display_stab: cpu_ms=%ld cpu_pct_of_one_core=%.1f\n",
           cpu_end - cpu_start,
           wall > 0 ? 100.0 * (double)(cpu_end - cpu_start) / (double)wall : 0.0);
    if (fb.present_blits) {
        printf("display_stab: blit_avg_us=%llu blit_max_us=%llu\n",
               (unsigned long long)(fb.present_us_total / fb.present_blits),
               (unsigned long long)fb.present_us_max);
        printf("display_stab: frame_bytes=%u blits_per_s=%.1f\n",
               fb.yres * fb.line_length,
               wall > 0 ? 1000.0 * (double)fb.present_blits / (double)wall : 0.0);
    }
    fbdev_port_stats(&fb);

    fbdev_port_close(&fb);
    if (pidfile) unlink(pidfile);
    printf("display_stab: clean exit\n");
    return 0;
}
