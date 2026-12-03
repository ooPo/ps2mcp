// ps2mcp's icon, sixteen pixels square, as runs of one colour. Written by scripts/make-icon:
// change the picture there.

#define ICON_BACKGROUND 0x26120b // blue, green, red: as the GS has them

static const struct {
    unsigned char x, y, length;
    unsigned int colour;
} icon_runs[] = {
    {7, 1, 1, 0xffe36f},
    {7, 2, 1, 0xffe36f},
    {6, 3, 1, 0xffe36f},
    {7, 3, 1, 0xffffff},
    {8, 3, 1, 0xffe36f},
    {4, 4, 2, 0xffe36f},
    {6, 4, 3, 0xffffff},
    {9, 4, 2, 0xffe36f},
    {6, 5, 1, 0xffe36f},
    {7, 5, 1, 0xffffff},
    {8, 5, 1, 0xffe36f},
    {7, 6, 1, 0xffe36f},
    {7, 7, 1, 0xffe36f},
    {7, 9, 1, 0xff8c4f},
    {1, 10, 14, 0x995c4a},
    {1, 11, 14, 0x663a2d},
    {1, 12, 2, 0x663a2d},
    {3, 12, 7, 0xff8c4f},
    {10, 12, 2, 0x663a2d},
    {12, 12, 1, 0xffe36f},
    {13, 12, 2, 0x663a2d},
    {1, 13, 14, 0x663a2d},
    {2, 14, 12, 0x663a2d},
};
