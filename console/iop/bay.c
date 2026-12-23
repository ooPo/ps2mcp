// What the expansion bay and its network adapter say for themselves, for the loader to show
// when a network module won't load: a console with nothing to read the IOP's printing on has
// no other way to say why (docs/games.md, 2026-12-22). A module comes back to the EE as one
// number, so this is two modules of a few instructions each, loaded, asked and gone: the
// answer is in the thirty bits above the two that say the module isn't staying.
//
// The first build is loaded before the bay's driver, and reads only the bay's own registers
// in the IOP, which are there whether or not anything is in the bay: bits 0 to 7 the bay's
// controller (0x20 a PC card slot, 0x30 an expansion bay), 8 to 15 its power register (bit 2
// is the one PS2SDK's driver takes as "already on", and skips its test of the adapter for),
// 16 to 19, 20 to 23 and 24 to 29 the low bits of the registers at 0x1F801460, 62 and 64.
//
// The second, built with -DAFTER, is loaded once the bay's driver has loaded, since it calls
// it and reads the adapter's own registers, which that driver has just read itself: bits 0
// to 7 the adapter's revision, 8 to 15 what it says it has (bit 0 Ethernet), 16 to 23 the
// power register again, and 24 to 26 what the driver says of the Ethernet address: 0 it has
// one whose sum is right, 1 the adapter's EEPROM answered with an error, 2 the driver's test
// of the Ethernet chip failed all eight times, 3 the address is all zeros, 4 its sum is wrong.
//
// A third, built with -DSTOP, is for a bay its driver took as running whose adapter answers
// every read with ones, as an SCPH-70011 started again through its ROM was found
// (docs/games.md, 2026-12-22). It asks the driver to shut the bay down, with the driver's
// own Dev9CardStop, and the loader then starts the IOP afresh, where the driver finds the
// bay off and powers it on. Nothing here touches the adapter before the driver has: a
// module that read it first stopped that console dead.
//
// A fourth, built with -DOFF, is loaded before the driver and shuts down a bay that says it
// is on, so that the driver always powers the adapter on itself. A driver that takes a
// dead adapter as running is worse than a second lost: its interrupt handler loops while
// the adapter's interrupt status and mask have a bit in common, and from an adapter that
// answers ones they always have, so the first interrupt from the bay stops the IOP inside
// the driver's load, with no module named on the screen. It writes only the bay's own
// registers in the IOP, the ones the first module reads, as Dev9CardStop writes them, and
// never the adapter's. It says 1 if it shut the bay down.
//
// The registers' places and meanings are from PS2SDK's public headers (dev9regs.h,
// speedregs.h) and its driver's source.

#include <irx.h>
#include <loadcore.h>
#if defined(AFTER) || defined(STOP)
#include <dev9.h>
#endif
#ifdef OFF
#include <thbase.h>
#endif

#define BAY(offset) (*(volatile unsigned short *)(0xbf801460 + (offset)))
#define ADAPTER(offset) (*(volatile unsigned short *)(0xb0000000 + (offset)))

#if defined(AFTER)
IRX_ID("bayafter", 1, 0);
#elif defined(STOP)
IRX_ID("baystop", 1, 0);
#elif defined(OFF)
IRX_ID("bayoff", 1, 0);
#else
IRX_ID("baybefore", 1, 0);
#endif

int _start(int argc, char *argv[]) {
    unsigned int says;
    (void)argc;
    (void)argv;
#if defined(OFF)
    says = 0;
    if ((BAY(0x0e) & 0xf0) == 0x30 && (BAY(0x0c) & 4)) {
        BAY(0x06) = 1;
        BAY(0x04) = 0;
        BAY(0x00) = BAY(0x04);
        BAY(0x0c) = BAY(0x0c) & ~4;
        BAY(0x0c) = BAY(0x0c) & ~1;
        DelayThread(1000000);
        says = 1;
    }
#elif defined(STOP)
    Dev9CardStop();
    says = 1;
#elif defined(AFTER)
    unsigned short address[4] = {0, 0, 0, 0};
    unsigned int how = 0;
    const int got = SpdGetEthernetID(address);
    if (got == -1)
        how = 1;
    else if (got < 0)
        how = 2;
    else if (!address[0] && !address[1] && !address[2])
        how = 3;
    else if ((unsigned short)(address[0] + address[1] + address[2]) != address[3])
        how = 4;
    says = (ADAPTER(0x02) & 0xff) | (ADAPTER(0x04) & 0xff) << 8 | (BAY(0x0c) & 0xff) << 16 | how << 24;
#else
    says = (BAY(0x0e) & 0xff) | (BAY(0x0c) & 0xff) << 8 | (BAY(0x00) & 0xf) << 16 | (BAY(0x02) & 0xf) << 20 |
           (BAY(0x04) & 0x3f) << 24;
#endif
    return (int)(says << 2 | MODULE_NO_RESIDENT_END);
}
