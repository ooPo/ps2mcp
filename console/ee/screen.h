// The loader's screen: what someone watching the television sees while ps2mcp starts and
// waits. The icon and its name at the top, then what the console is doing, a thing to a row:
//
//     [icon]  ps2mcp 0.9.0
//             A PlayStation 2 that an AI agent can work with.
//     ------------------------------------------------------------
//       Console    SCPH-30001                      EE     PRId 0x2e20
//       BIOS       1.10 for America, 2000-07-27    FPU    FCR0 0x2e20
//       Drive      Controller 1.2.4                GS     Revision 0x15, ID 0x55
//     ------------------------------------------------------------
//       Address    192.168.1.251, port 19779
//       Network    dev9 netman smap ps2ip ioptrap ps2mcp
//       Last       host:demo.elf exited with 0
//       Now        Waiting for a program
//
// The text is PS2SDK's libdebug's, which also sets the picture up: 640 by 224, shown twice
// as tall, so a character is 8 pixels by 8 of memory. The background, the icon and the rule
// are sprites drawn here, sent to the GS a quadword at a time through the GIF's FIFO.
//
// Colours are as the GS has them: blue, green, red from the top byte down.

#include "icon.h"

#define COLOUR_TEXT 0xf0e8e0
#define COLOUR_DIM 0xa08878
#define COLOUR_TITLE 0xffffff
#define COLOUR_ACCENT 0xff8c4f
#define COLOUR_GOOD 0x90e080
#define COLOUR_BUSY 0xffe36f
#define COLOUR_BAD 0x6060ff
#define ICON_RULE 0x663a2d // the second rule: the colour of the icon's console

#define ROW_CONSOLE 12 // the console's rows: this, and the two after at the same spacing
#define ROW_ADDRESS 18
#define ROW_NETWORK 20
#define ROW_LAST 22
#define ROW_NOW 24
#define ROW_NOTE 26 // in the foot's place, until the screen is next drawn
#define COLUMN_SECOND 46 // the console's second column: its labels, and what they say
#define COLUMN_SECOND_VALUE 53
#define ROW_FOOT 26
#define COLUMN_LABEL 3
#define COLUMN_VALUE 14

#define SCREEN_GIF_STAT (*(volatile unsigned int *)0x10003020)
#define SCREEN_GIF_FIFO 0x10006000

// Sends the GIF a quadword, when it has room for one.
static void gif_put(unsigned long long low, unsigned long long high) {
    static unsigned long long quad[2] __attribute__((aligned(16)));
    unsigned int spins;
    for (spins = 0; (SCREEN_GIF_STAT >> 24 & 31) >= 15 && spins < 1000000; spins++) {
    }
    quad[0] = low;
    quad[1] = high;
    __asm__ volatile("lq $8, 0(%0)\n sq $8, 0(%1)" : : "r"(quad), "r"(SCREEN_GIF_FIFO) : "$8", "memory");
}

// A tag for `count` registers, each sent as its data and then its address.
static void gif_registers(int count) {
    gif_put((unsigned long long)count | 1 << 15 | 1ull << 60, 0xe);
}

static void screen_rectangle(int x, int y, int width, int height, unsigned int colour) {
    gif_registers(4);
    gif_put(6, 0x00);                                                    // PRIM: a sprite
    gif_put(colour | 0x80000000u | 0x3f800000ull << 32, 0x01);           // RGBAQ
    gif_put((unsigned long long)(x << 4) | (unsigned long long)(y << 4) << 16, 0x05); // XYZ2
    gif_put((unsigned long long)((x + width) << 4) | (unsigned long long)((y + height) << 4) << 16, 0x05);
}

// The background, the icon and the rule under them.
static void screen_backdrop(void) {
    unsigned int i;

    gif_registers(7);
    gif_put(1, 0x1a);                                // PRMODECONT: PRIM says how to draw
    gif_put(10ull << 16, 0x4c);                      // FRAME_1: at the start, 640 wide, 32 bits
    gif_put(1ull << 32, 0x4e);                       // ZBUF_1: no depth written
    gif_put(0x30000, 0x47);                          // TEST_1: every pixel passes
    gif_put(0, 0x18);                                // XYOFFSET_1
    gif_put(639ull << 16 | 447ull << 48, 0x40);      // SCISSOR_1
    gif_put(1, 0x46);                                // COLCLAMP

    screen_rectangle(0, 0, 640, 448, ICON_BACKGROUND);
    // A pixel of the icon is 8 of memory across and 4 down: square, on the television.
    for (i = 0; i < sizeof(icon_runs) / sizeof(icon_runs[0]); i++)
        screen_rectangle(24 + 8 * icon_runs[i].x, 16 + 4 * icon_runs[i].y, 8 * icon_runs[i].length, 4,
                         icon_runs[i].colour);
    screen_rectangle(24, 87, 592, 1, COLOUR_ACCENT);
    screen_rectangle(24, 139, 592, 1, ICON_RULE);
}

// Text at a row and column, in a colour. The rest of a row it writes to isn't cleared.
static void screen_text(int row, int column, unsigned int colour, const char *text) {
    scr_setXY(column, row);
    scr_setfontcolor(colour);
    scr_printf("%s", text);
}

// A row of the list: its label, and what it says, over whatever the row said before.
static void screen_row(int row, const char *label, unsigned int colour, const char *text) {
    char line[80];
    int length = 0;
    while (length < 79 - COLUMN_VALUE && text[length]) {
        line[length] = text[length];
        length++;
    }
    while (length < 79 - COLUMN_VALUE)
        line[length++] = ' ';
    line[length] = 0;
    screen_text(row, COLUMN_LABEL, COLOUR_DIM, label);
    screen_text(row, COLUMN_VALUE, colour, line);
}

// A label and what it says, with nothing else on the row touched.
static void screen_cell(int row, int column, int value_column, const char *label, unsigned int colour,
                        const char *text) {
    screen_text(row, column, COLOUR_DIM, label);
    screen_text(row, value_column, colour, text);
}

static void screen_start(const char *version) {
    init_scr();
    scr_setCursor(0);
    scr_setbgcolor(ICON_BACKGROUND);
    screen_backdrop();
    screen_text(4, 24, COLOUR_TITLE, "ps2mcp");
    screen_text(4, 31, COLOUR_DIM, version);
    screen_text(6, 24, COLOUR_TEXT, "A PlayStation 2 that an AI agent can work with.");
    screen_text(ROW_FOOT, COLUMN_LABEL, COLOUR_DIM, "ps2mcp is to an agent what ps2link is to a developer.");
}
