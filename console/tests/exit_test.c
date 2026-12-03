// A program that ends: it prints, and returns its first argument as a number from main.

#include <stdio.h>
#include <stdlib.h>

int main(int argc, char *argv[]) {
    int code = argc > 1 ? atoi(argv[1]) : 0;
    setbuf(stdout, NULL);
    printf("exit_test: returning %d\n", code);
    return code;
}
