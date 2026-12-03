// thread_dump: prints what the kernel says of its threads, and what the inside of an
// interrupt handler looks like: its stack pointer and Status, beside the main thread's.
// It's for finding out how a thread is told from a handler. With "stay" it then spins, its
// handler still being called, for a debugger to halt.

#include <kernel.h>
#include <stdio.h>

static volatile unsigned int handler_sp, handler_status, handler_count;

static int on_vertical_blank(int cause) {
    unsigned int sp, status;
    (void)cause;
    __asm__ volatile("move %0, $sp\n mfc0 %1, $12" : "=r"(sp), "=r"(status));
    handler_sp = sp;
    handler_status = status;
    handler_count++;
    ExitHandler();
    return 0;
}

int main(int argc, char *argv[]) {
    ee_thread_status_t status;
    unsigned int sp, cop0_status;
    int id;

    setbuf(stdout, NULL);
    __asm__ volatile("move %0, $sp\n mfc0 %1, $12" : "=r"(sp), "=r"(cop0_status));
    printf("thread_dump: the main thread is %d, sp 0x%08x, Status 0x%08x\n", GetThreadId(), sp, cop0_status);
    for (id = 0; id < 12; id++) {
        int result = ReferThreadStatus(id, &status);
        printf("thread_dump: %2d answers %d: status 0x%02x, stack 0x%08x, size 0x%x, priority %d\n", id, result,
               status.status, (unsigned int)status.stack, status.stack_size, status.current_priority);
    }
    AddIntcHandler(INTC_VBLANK_S, on_vertical_blank, 0);
    EnableIntc(INTC_VBLANK_S);
    while (handler_count < 3) {
    }
    printf("thread_dump: in a handler, sp 0x%08x, Status 0x%08x\n", handler_sp, handler_status);
    printf("thread_dump finished\n");
    if (argc > 1 && argv[1][0] == 's') // "stay": goes on, its handler with it, to be halted
        for (;;) {
        }
    return 0;
}
