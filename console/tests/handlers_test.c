// handlers_test: asks the kernel to send it the exceptions a program can die of, as a
// program that studies them does (SetVCommonHandler and SetVTLBRefillHandler), and leaves
// them so. With "sleep" it then sleeps, to be stopped; without, it exits. Either way the
// loader is to come back and run the next program: the kernel's tables still point into
// this one when it's gone. For scripts/console-test's case handlers.

#include <kernel.h>
#include <stdio.h>
#include <string.h>

static void on_exception(void) {
    for (;;) {
    }
}

int main(int argc, char **argv) {
    static const int causes[] = {4, 5, 6, 7, 9, 10, 11, 12, 13};
    unsigned int i;

    setbuf(stdout, NULL);
    for (i = 1; i <= 3; i++) {
        SetVTLBRefillHandler(i, on_exception);
        SetVCommonHandler(i, on_exception);
    }
    for (i = 0; i < sizeof(causes) / sizeof(causes[0]); i++)
        SetVCommonHandler(causes[i], on_exception);
    FlushCache(0);
    printf("handlers_test: the kernel's handlers are this program's\n");
    if (argc > 1 && !strcmp(argv[1], "sleep")) {
        printf("handlers_test: sleeping for ever\n");
        SleepThread();
    }
    return 7;
}
