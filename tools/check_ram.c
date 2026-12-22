/* SPDX-License-Identifier: GPL-3.0-only */
/* tools/pack_ram.py pipes the linked .text and its packed tail through the boot decoder before packaging. */
#include "../firmware/src/ram_unpack.h"

/* The Linux toolchain container has libc but not its development headers. */
extern int getchar(void), putchar(int), atoi(const char *);

int main(int argc, char **argv)
{
    static uint8_t app[1u << 20], raw[1u << 16];
    if (argc != 3)
        return 1;
    uint32_t text = atoi(argv[1]), len = atoi(argv[2]), n = 0;
    int c;
    while ((c = getchar()) >= 0 && n < sizeof app)
        app[n++] = (uint8_t)c;
    if (n < text || len > sizeof raw || !ram_unpack(app, text, n - text, raw, len))
        return 1;
    for (n = 0; n < len; n++)
        if (putchar(raw[n]) < 0)
            return 1;
    return 0;
}
