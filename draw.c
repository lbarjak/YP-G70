typedef unsigned int u32;

struct input_event {
    int sec;
    int usec;
    unsigned short type;
    unsigned short code;
    int value;
};

static inline long syscall3(long n, long a, long b, long c)
{
    register long r0 asm("r0") = a;
    register long r1 asm("r1") = b;
    register long r2 asm("r2") = c;
    register long r7 asm("r7") = n;

    asm volatile("svc 0"
        : "+r"(r0)
        : "r"(r1), "r"(r2), "r"(r7)
        : "memory", "cc");

    return r0;
}

static u32 screen[480 * 1600];

static void refresh(int fd)
{
    syscall3(19, fd, 0, 0);
    syscall3(4, fd, (long)screen, sizeof(screen));
}

void _start(void)
{
    int fb = syscall3(5, (long)"/dev/graphics/fb0", 2, 0);
    int ts = syscall3(5, (long)"/dev/input/event5", 0, 0);

    if (fb < 0 || ts < 0)
        syscall3(1, 1, 0, 0);

    struct input_event ev;
    int x = 0, y = 0, touch = 0;

    refresh(fb);

    while (syscall3(3, ts, (long)&ev, sizeof(ev)) == sizeof(ev)) {
        if (ev.type == 3) {
            if (ev.code == 0x35) x = ev.value;
            if (ev.code == 0x36) y = ev.value;
            if (ev.code == 0x30) touch = ev.value;
        }

        if (ev.type == 0 && ev.code == 0 && touch) {
            for (int dy = -5; dy <= 5; dy++) {
                for (int dx = -5; dx <= 5; dx++) {
                    int px = x + dx;
                    int py = y + dy;

                    if (px >= 0 && px < 480 &&
                        py >= 0 && py < 800) {
                        screen[py * 480 + px] = 0xFFFFFF00;
                        screen[(py + 800) * 480 + px] = 0xFFFFFF00;
                    }
                }
            }
            refresh(fb);
        }
    }

    syscall3(1, 0, 0, 0);
    __builtin_unreachable();
}
