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
// A third, built with -DOFF, is loaded between the two and is the one that changes anything.
// A console started again through its ROM can come back with the power register still
// saying the bay is on while the adapter answers every read with ones (seen on an
// SCPH-70011, 2026-12-22): the driver then takes the adapter as running, skips powering it
// on, and the Ethernet driver won't load. So if the bay says it's on and the adapter's
// revision reads as all ones or all zeros, the bay is shut down as the driver's own
// Dev9CardStop does it, for the driver to power on afresh. It says 1 if it did, 0 if not.
//
// The registers' places and meanings are from PS2SDK's public headers (dev9regs.h,
// speedregs.h) and its driver's source.

#include <irx.h>
#include <loadcore.h>
#ifdef AFTER
#include <dev9.h>
#endif
#ifdef OFF
#include <thbase.h>
#endif

#define BAY(offset) (*(volatile unsigned short *)(0xbf801460 + (offset)))
#define ADAPTER(offset) (*(volatile unsigned short *)(0xb0000000 + (offset)))

#if defined(AFTER)
IRX_ID("bayafter", 1, 0);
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
    // The adapter is read only if the bay says it is on: the driver never reads one that is off
    unsigned int revision = 0x11;
    says = 0;
    if ((BAY(0x0e) & 0xf0) == 0x30 && (BAY(0x0c) & 4))
        revision = ADAPTER(0x02) & 0xff;
    if (revision == 0xff || revision == 0) {
        BAY(0x06) = 1;
        BAY(0x04) = 0;
        BAY(0x00) = BAY(0x04);
        BAY(0x0c) = BAY(0x0c) & ~4;
        BAY(0x0c) = BAY(0x0c) & ~1;
        DelayThread(1000000);
        says = 1;
    }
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
