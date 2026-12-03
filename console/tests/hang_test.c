// A program that never ends: it spins in its main thread ("spin", the default), or sleeps
// ("sleep"). Something else has to stop it.

#include <kernel.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char *argv[]) {
    ee_thread_status_t status;
    volatile unsigned int count = 0;

    setbuf(stdout, NULL);
    memset(&status, 0, sizeof(status));
    ReferThreadStatus(GetThreadId(), &status);
    printf("hang_test: thread %d of priority %d, about to %s for ever\n", GetThreadId(),
           status.current_priority, argc > 1 ? argv[1] : "spin");
    if (argc > 1 && !strcmp(argv[1], "sleep"))
        SleepThread();
    for (;;)
        count++;
    return 0;
}
