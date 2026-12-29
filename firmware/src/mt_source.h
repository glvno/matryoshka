/* SPDX-License-Identifier: GPL-3.0-only */
/* main.c, after factory.c. The browser uses the firmware's catalogue, not the names in writable flash.
 * A slot is a factory reset number, never a user slot or an index into the merged images. */
#ifdef MT_SOURCES
static const char *mt_name(unsigned slot)
{
    const char *name = slot < MT_SOURCES ? def_nth(MT_NAMES, slot) : 0;
    return name && *name ? name : 0;
}

/* Main loop only (serialized with FACT). Accept exactly one match in the merged list, never a shadowed
 * tier copy. fc_patch checks the coded bytes; additionally bind the selected record (including its revision,
 * excluding only the data offset) and all decoded bytes, even the sections the bank's rest CRC omits.
 * dst is scratch, unspecified on failure. */
static int mt_source(unsigned slot, uint8_t *dst, unsigned cap)
{
    uint8_t rec[FC_REC];
    uint32_t index = FC_NOIDX, crc = 0;
    if (fc_writing || !mt_name(slot))
        return -1;
    for (uint32_t i = 0; i < fc_npatches(); i++) {
        if (fc_rec(i, rec))
            return -1;
        if (fc_u16(rec + 30) != slot)
            continue;
        if (index != FC_NOIDX)
            return -1;
        index = i;
        crc = fc_crc32(fc_crc32(~0u, rec, M1_NAME), rec + 24, FC_REC - 24);
    }
    if (index == FC_NOIDX)
        return -1;
    int n = fc_patch(index, dst, cap);
    if (n <= 0 || ~fc_crc32(crc, dst, n) != MT_PARTS[slot].crc || fc_fnv32(0x811C9DC5u, dst, n) != MT_PARTS[slot].fnv)
        return -1;
    return n;
}
#endif
