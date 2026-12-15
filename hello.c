void _start(void)
{
    const char msg[] = "Hello from Samsung YP-G70!\n";

    asm volatile(
        "mov r0, #1\n"
        "mov r1, %0\n"
        "mov r2, %1\n"
        "mov r7, #4\n"
        "svc #0\n"
        "mov r0, #0\n"
        "mov r7, #1\n"
        "svc #0\n"
        :
        : "r"(msg), "r"(sizeof(msg)-1)
        : "r0", "r1", "r2", "r7", "memory"
    );

    __builtin_unreachable();
}
