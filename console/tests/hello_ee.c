// A program for trying RUN on the EE: it prints its arguments, reads host:hello.in if it's
// there, writes host:hello_ee.out, and sleeps, as a program run from ps2link would.

#include <fcntl.h>
#include <kernel.h>
#include <stdio.h>
#include <unistd.h>

int main(int argc, char *argv[]) {
    char text[64];
    int fd, length, i;

    setbuf(stdout, NULL);
    printf("hello_ee: started with %d argument(s)\n", argc);
    for (i = 0; i < argc; i++)
        printf("hello_ee: argv[%d] = %s\n", i, argv[i]);

    fd = open("host:hello.in", O_RDONLY);
    length = fd >= 0 ? read(fd, text, sizeof(text) - 1) : -1;
    if (fd >= 0)
        close(fd);
    if (length >= 0) {
        text[length] = 0;
        printf("hello_ee: host:hello.in says \"%s\"\n", text);
    } else {
        printf("hello_ee: no host:hello.in\n");
    }

    fd = open("host:hello_ee.out", O_WRONLY | O_CREAT | O_TRUNC);
    if (fd >= 0) {
        length = write(fd, "written by the EE\n", 18);
        close(fd);
        printf("hello_ee: wrote %d bytes to host:hello_ee.out\n", length);
    } else {
        printf("hello_ee: couldn't make host:hello_ee.out\n");
    }

    printf("hello_ee finished\n");
    SleepThread();
    return 0;
}
