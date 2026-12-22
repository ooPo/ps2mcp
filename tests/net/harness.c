// The network piece (console/net) on a PC, for scripts/net-test: it's given a tap device,
// which Linux sees as an Ethernet card with a wire to this program, and sends back every
// byte that comes on its one connection. So Linux's own TCP is what it's tried against.
//
//     harness <tap> <address> [--lose-in <n>] [--lose-out <n>] [--slow]
//
// --lose-in and --lose-out drop every nth frame each way, as a bad wire would. --slow
// takes what comes only a little at a time, so its window shuts.

#include <errno.h>
#include <fcntl.h>
#include <linux/if.h>
#include <linux/if_tun.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#include "net.h"

static int tap, lose_in, lose_out, slow;
static unsigned frames_in, frames_out;
static unsigned char out[NET_FRAME];

unsigned char *net_frame_to_send(void) {
    return out;
}
void net_changed(void) {
}

void net_send(unsigned char *frame, unsigned length) {
    unsigned char padded[60] = {0};
    if (lose_out && ++frames_out % lose_out == 0) {
        return;
    }
    if (length < 60) { // As the card does
        memcpy(padded, frame, length);
        frame = padded, length = 60;
    }
    if (write(tap, frame, length) < 0 && errno != EIO) { // EIO: Linux hasn't the card up yet
        perror("harness: write");
    }
}

static unsigned now(void) {
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (unsigned)(time.tv_sec * 1000 + time.tv_nsec / 1000000);
}

int main(int argc, char **argv) {
    static const unsigned char mac[6] = {0x02, 0, 0, 0, 0, 0x02};
    unsigned char address[4], frame[2048], held[1024];
    unsigned parts[4], holding = 0, sent = 0;
    struct ifreq request = {0};
    if (argc < 3 || sscanf(argv[2], "%u.%u.%u.%u", &parts[0], &parts[1], &parts[2], &parts[3]) != 4) {
        fprintf(stderr, "harness <tap> <address> [--lose-in <n>] [--lose-out <n>] [--slow]\n");
        return 2;
    }
    for (int i = 3; i < argc; ++i) {
        if (!strcmp(argv[i], "--lose-in") && i + 1 < argc) {
            lose_in = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "--lose-out") && i + 1 < argc) {
            lose_out = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "--slow")) {
            slow = 1;
        }
    }
    for (int i = 0; i < 4; ++i) {
        address[i] = (unsigned char)parts[i];
    }
    tap = open("/dev/net/tun", O_RDWR);
    request.ifr_flags = IFF_TAP | IFF_NO_PI;
    strncpy(request.ifr_name, argv[1], IFNAMSIZ - 1);
    if (tap < 0 || ioctl(tap, TUNSETIFF, &request) < 0) {
        perror("harness: the tap device");
        return 1;
    }
    net_start();
    net_is(mac, address, 19779);
    net_announce();
    for (;;) {
        struct pollfd waiting = {tap, POLLIN, 0};
        if (poll(&waiting, 1, slow ? 20 : 5) > 0) {
            const int length = (int)read(tap, frame, sizeof frame);
            if (length > 0 && !(lose_in && ++frames_in % lose_in == 0)) {
                net_frame(frame, (unsigned)length);
            }
        }
        net_time(now());
        if (!net_open()) {
            holding = sent = 0;
            continue;
        }
        // What came goes back
        if (sent == holding) {
            holding = net_take(held, slow ? 100 : sizeof held);
            sent = 0;
        }
        sent += net_give(held + sent, holding - sent);
        if (sent == holding && net_ended()) {
            net_hang_up();
        }
    }
}
