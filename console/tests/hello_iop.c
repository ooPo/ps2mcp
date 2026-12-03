// A module for trying RUN on the IOP: it prints its arguments, reads host:hello.in if it's
// there, and doesn't stay resident.

#include <ioman.h>
#include <irx.h>
#include <loadcore.h>
#include <stdio.h>

IRX_ID("hello_iop", 1, 0);

int _start(int argc, char *argv[]) {
    char text[64];
    int fd, length, i;

    printf("hello_iop: started with %d argument(s)\n", argc);
    for (i = 0; i < argc; i++)
        printf("hello_iop: argv[%d] = %s\n", i, argv[i]);
    fd = open("host:hello.in", O_RDONLY);
    length = fd >= 0 ? read(fd, text, sizeof(text) - 1) : -1;
    if (fd >= 0)
        close(fd);
    if (length >= 0) {
        text[length] = 0;
        printf("hello_iop: host:hello.in says \"%s\"\n", text);
    } else {
        printf("hello_iop: no host:hello.in\n");
    }
    printf("hello_iop finished\n");
    return MODULE_NO_RESIDENT_END;
}
