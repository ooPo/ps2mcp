// pad_test: reads the controller in port 1 as programs do, with the console's own SIO2MAN and
// PADMAN and PS2SDK's libpad, and prints what it reads each time that changes. It ends when
// select and start are down together, exiting with 0, or after about its argument in seconds
// (20 if there's none), exiting with 1; after none, exiting with 2 before it has asked padman
// for anything. With a second argument, "analog", it asks the
// controller for its sticks as well, once it's found one, and for its pressures.

#include <kernel.h>
#include <libpad.h>
#include <loadfile.h>
#include <sifrpc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char area[512] __attribute__((aligned(64)));

static volatile int frames;

static int on_vblank(int cause) {
    (void)cause;
    frames++;
    ExitHandler();
    return 0;
}

int main(int argc, char *argv[]) {
    struct padButtonStatus pad;
    int seconds = argc > 1 ? atoi(argv[1]) : 20;
    int state = -1, buttons = -1, mode = -1, sticks = -1, result;
    int analog = argc > 2 && !strcmp(argv[2], "analog"), asked = 0;

    setbuf(stdout, NULL);
    SifInitRpc(0);
    result = SifLoadModule("rom0:SIO2MAN", 0, NULL);
    printf("pad_test: SIO2MAN answered %d\n", result);
    result = SifLoadModule("rom0:PADMAN", 0, NULL);
    printf("pad_test: PADMAN answered %d\n", result);
    if (seconds == 0) // the modules loaded and nothing asked of them
        return 2;
    padInit(0);
    // A third argument has libpad keep what's read somewhere else than the last run did.
    result = padPortOpen(0, 0, argc > 3 ? area + 256 : area);
    printf("pad_test: the port opened, %d\n", result);
    EnableIntc(INTC_VBLANK_S);
    AddIntcHandler(INTC_VBLANK_S, on_vblank, 0);

    while (frames < seconds * 60) {
        int now = padGetState(0, 0), last = frames;
        if (now != state)
            printf("pad_test: state %d\n", state = now);
        if (now == PAD_STATE_STABLE && analog && asked < 2) {
            if (asked == 0)
                result = padSetMainMode(0, 0, PAD_MMODE_DUALSHOCK, PAD_MMODE_LOCK);
            else
                result = padEnterPressMode(0, 0);
            printf("pad_test: asked for %s, %d\n", asked ? "pressures" : "sticks", result);
            asked++;
            continue;
        }
        if ((now == PAD_STATE_STABLE || now == PAD_STATE_FINDCTP1) && padRead(0, 0, &pad) != 0) {
            int down = 0xffff ^ pad.btns;
            int at = pad.rjoy_h << 24 | pad.rjoy_v << 16 | pad.ljoy_h << 8 | pad.ljoy_v;
            if ((pad.mode >> 4) != 7)
                at = 0;
            if (down != buttons || pad.mode != mode || at != sticks) {
                buttons = down, mode = pad.mode, sticks = at;
                printf("pad_test: buttons 0x%04x, mode 0x%02x, sticks 0x%08x, cross pressed 0x%02x\n", buttons, mode,
                       sticks, (pad.mode & 0xf) > 3 ? pad.cross_p : 0);
            }
            if ((down & 0x0009) == 0x0009) {
                printf("pad_test finished: select and start\n");
                return 0;
            }
        }
        while (frames == last) {
        }
    }
    printf("pad_test finished: nothing ended it\n");
    return 1;
}
