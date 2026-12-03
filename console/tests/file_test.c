// file_test: reads a file of the host's and goes on printing: what a program does that keeps
// its data on the host. It exits with the number of things that went wrong.

#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>

int main(int argc, char *argv[]) {
    static unsigned char buffer[4096];
    const char *name = argc > 1 ? argv[1] : "host:file_test.elf";
    int fd, length, total = 0, wrong = 0;

    setbuf(stdout, NULL);
    printf("file_test: opening %s\n", name);
    fd = open(name, O_RDONLY);
    printf("file_test: open answered %d\n", fd);
    if (fd < 0)
        return 100;
    while ((length = read(fd, buffer, sizeof(buffer))) > 0)
        total += length;
    printf("file_test: read %d bytes, the last read answering %d\n", total, length);
    wrong += total == 0 || length != 0;
    close(fd);
    printf("file_test finished, %d wrong\n", wrong);
    return wrong;
}
