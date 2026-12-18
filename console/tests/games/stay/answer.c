// What asks the part that stays, in its trial (docs/games.md): a module on the IOP that
// stands where ps2mcp's own would. Twice a second it sends a request to the mailbox in the
// EE's memory, for a word of the game's program, and says what answer came back. A game's
// IOP may show nothing a module prints, so each request also carries how many answers have
// come back right and the last word answered, for the part to say on the EE's side. The
// part has the IOP load it after the game's restart.

#include <irx.h>
#include <loadcore.h>
#include <sifman.h>
#include <stdio.h>
#include <thbase.h>

IRX_ID("ps2mcp_stay_answer", 1, 1);

enum { MAILBOX = 0x000CFFC0, WATCHED = 0x00100000 };

static unsigned request[4] __attribute__((aligned(16)));
static volatile unsigned answer[4] __attribute__((aligned(16)));

static SifDmaTransfer_t transfer;
static unsigned got;
static iop_thread_t thread;

static void ask(void* unused) {
    (void)unused;
    for (unsigned number = 1;; ++number) {
        request[0] = number;
        request[1] = WATCHED + (number % 4) * 4;
        request[2] = (unsigned)answer;
        request[3] = got;
        transfer.src = request, transfer.dest = (void*)MAILBOX, transfer.size = sizeof request, transfer.attr = 0;
        sceSifSetDma(&transfer, 1);
        DelayThread(500000);
        if (answer[0] == number) {
            ++got;
            if (number % 8 == 1) {
                printf("answer: request %u, the word at %08x is %08x\n", number, request[1], answer[1]);
            }
        } else {
            printf("answer: request %u got no answer\n", number);
        }
    }
}

int _start(int argc, char** argv) {
    (void)argc, (void)argv;
    thread.attr = TH_C, thread.thread = ask, thread.stacksize = 0x1000, thread.priority = 40;
    const int number = CreateThread(&thread);
    if (number < 0 || StartThread(number, 0) < 0) {
        return MODULE_NO_RESIDENT_END;
    }
    printf("answer: started, asking through the mailbox at %08x\n", MAILBOX);
    return MODULE_RESIDENT_END;
}
