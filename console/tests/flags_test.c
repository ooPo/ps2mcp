// flags_test: watches the SIF's flags from the EE for three seconds, as a program would see
// them, and says every value they took. The EE's resident puts a bit down within a vertical
// blank of the IOP raising it, so a host's read never finds one: this spins on the register
// between blanks. On a target nobody asked to watch itself they're to stay as they are; on
// one that was, the beat's bit (0x8000) is seen. For scripts/console-test.

#include <stdio.h>

#define SMFLG (*(volatile unsigned int *)0x1000f230)

static inline unsigned int count(void) {
    unsigned int value;
    __asm__ volatile("mfc0 %0, $9" : "=r"(value));
    return value;
}

int main(void) {
    unsigned int seen[8], kinds = 0, i, now, last = count(), elapsed = 0;

    setbuf(stdout, NULL);
    while (elapsed < 3u * 294912000u) { // COP0's Count runs at the processor's clock
        const unsigned int flags = SMFLG;
        for (i = 0; i < kinds && seen[i] != flags; i++)
            ;
        if (i == kinds && kinds < 8)
            seen[kinds++] = flags;
        now = count();
        elapsed += now - last;
        last = now;
    }
    printf("flags");
    for (i = 0; i < kinds; i++)
        printf(" 0x%08x", seen[i]);
    printf("\nflags_test finished\n");
    return 0;
}
