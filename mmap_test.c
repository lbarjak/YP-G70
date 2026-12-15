typedef unsigned int u32;

static inline long syscall6(long n, long a, long b,
                            long c, long d, long e, long f)
{
    register long r0 asm("r0") = a;
    register long r1 asm("r1") = b;
    register long r2 asm("r2") = c;
    register long r3 asm("r3") = d;
    register long r4 asm("r4") = e;
    register long r5 asm("r5") = f;
    register long r7 asm("r7") = n;

    asm volatile("svc 0"
        : "+r"(r0)
        : "r"(r1), "r"(r2), "r"(r3),
          "r"(r4), "r"(r5), "r"(r7)
        : "memory", "cc");

    return r0;
}

void _start(void)
{
    int fd = syscall6(5,
        (long)"/dev/graphics/fb0", 2, 0, 0, 0, 0);

    if (fd < 0) {
        syscall6(1, 1, 0, 0, 0, 0, 0);
        __builtin_unreachable();
    }

    /* ARM Linux mmap2 */
    unsigned long addr = syscall6(
        192, 0, 3072000, 3, 1, fd, 0);

    if (addr >= (unsigned long)-4095) {
        syscall6(1, 2, 0, 0, 0, 0, 0);
        __builtin_unreachable();
    }

    volatile u32 *fb = (volatile u32 *)addr;

    for (int y = 0; y < 1600; y++) {
        for (int x = 0; x < 480; x++) {
            u32 color;

            if (x < 160)
                color = 0xFFFF0000;
            else if (x < 320)
                color = 0xFF00FF00;
            else
                color = 0xFF0000FF;

            fb[y * 480 + x] = color;
        }
    }

    syscall6(91, addr, 3072000, 0, 0, 0, 0);
    syscall6(6, fd, 0, 0, 0, 0, 0);
    syscall6(1, 0, 0, 0, 0, 0, 0);
    __builtin_unreachable();
}
