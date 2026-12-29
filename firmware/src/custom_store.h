/* SPDX-License-Identifier: GPL-3.0-only */
/* Included by main.c after settings_rec.h and settings_ext.h. The map's first
 * byte is its version. Its own CRC protects it independently of the older EQ,
 * pad, etc. extension; the sector header commits all three parts together. */
_Static_assert(CUSTOM_LEN + 2u == SL_MAP_BYTES && SET_EXT_LEN == SL_EXT_MAX, "settings tail layout");

/* After sl_read accepted the base record. A missing, damaged or other image's
 * map leaves the stock controls installed by patch_boot. */
static void custom_load(void)
{
    uint8_t p[SL_MAP_BYTES];
    if (!st_read(sl_sector_addr(sl_sec[SL_SETTINGS]) + SL_PAYLOAD + SL_MAP_AT, p, sizeof p)
        && custom_valid(p, CTL_LAYOUT) && m1_crc16(p, CUSTOM_LEN) == (uint32_t)(p[CUSTOM_LEN] | p[CUSTOM_LEN + 1u] << 8))
        custom_apply(p);
}

static int settings_write(const uint8_t *set, const uint8_t *map)
{
    uint8_t tail[SL_SETTINGS_TAIL];
    uint32_t crc = m1_crc16(map, CUSTOM_LEN);
    memcpy(tail, map, CUSTOM_LEN);
    tail[CUSTOM_LEN] = (uint8_t)crc;
    tail[CUSTOM_LEN + 1u] = (uint8_t)(crc >> 8);
    settings_ext_pack(tail + SL_MAP_BYTES);
    return sl_write_ext(SL_SETTINGS, 0, set, SET_LEN, tail, sizeof tail);
}

static int store_write(uint32_t id, const char *name, const uint8_t *p, uint32_t len)
{
    if (!flash_ok)
        return -1;
    return id == SL_SETTINGS ? settings_write(p, custom_map) : sl_write(id, name, p, len);
}

/* proto.c has checked length, image and all roles. Never change the meaning of
 * a press between its two edges. Publish the new map only after the commit. */
static uint32_t m1_controls(const uint8_t *map)
{
    uint8_t set[SET_LEN];
    if (!patches_up)
        return S_WAIT;
    if (!flash_ok || boot_safe)
        return S_NONE;
    if (!map)
        return S_OK;
    if (fm1_in.buttons || fm1_in.pressed || fm1_in.released || pal_refuse())
        return S_WAIT;
    settings_pack(set);
    if (settings_write(set, map))
        return S_FLASH;
    custom_apply(map);
    custom_leds();
    return S_OK;
}
