/* SPDX-License-Identifier: GPL-3.0-only */
/* Factory reset numbers precede user records. Neither is the index of
 * a patch in the merged factory images, or a durable user identity. */
#ifdef MT_SOURCES
#ifdef MT_USER_SOURCES
/* Metadata lookup (dst == NULL) must not borrow the patch buffers. Fetch
 * verifies the stored envelope and supplies the decoded, normalized graph.
 * Bind the turn to a specific revision even if the slot changes on release. */
typedef struct { uint32_t id, revision, fnv, user; } mt_ref_t;
static mt_ref_t mt_preview, mt_fetched;
static int mt_source_valid(const uint8_t *p, unsigned len);
static int mt_user_read(unsigned slot, char *name, uint8_t *dst, unsigned cap, mt_ref_t *ref)
{
    unsigned index = slot - MT_SOURCES;
    if (index >= MT_USER_SOURCES) return -1;
    ref->user = 1;
    int n = mt_user_source(index, name, dst, cap, &ref->fnv, &ref->id, &ref->revision);
    if (n <= 0 || (unsigned)n > M1_PATCH_MAX || !ref->id || !ref->revision || !name[0]) return -1;
    name[M1_NAME] = 0;
    /* mt_user_source verifies the bytes against the validated slot index
     * before copying. Metadata-only callers never parse a graph. */
    return n;
}
#define MT_TOTAL (MT_SOURCES + MT_USER_SOURCES)
#else
#define MT_TOTAL MT_SOURCES
#endif
static const char *mt_name(unsigned slot)
{
#ifdef MT_USER_SOURCES
    if (slot >= MT_SOURCES) {
        static char user[M1_NAME + 1];
        mt_ref_t ref;
        return mt_user_read(slot, user, 0, 0, &ref) > 0 ? user : 0;
    }
#endif
    const char *name = slot < MT_SOURCES ? def_nth(MT_NAMES, slot) : 0;
    return name && *name ? name : 0;
}

/* Main loop only (serialized with FACT). Accept exactly one match in the merged list, never a shadowed
 * tier copy. fc_patch checks the coded bytes; additionally bind the selected record (including its revision,
 * excluding only the data offset) and all decoded bytes, even the sections the bank's rest CRC omits.
 * dst is scratch, unspecified on failure. */
static int mt_source(unsigned slot, uint8_t *dst, unsigned cap)
{
#ifdef MT_USER_SOURCES
    if (slot >= MT_SOURCES) {
        char name[M1_NAME + 1];
        int n = mt_user_read(slot, name, dst, cap, &mt_fetched);
        return n > 0 && !memcmp(&mt_preview, &mt_fetched, sizeof mt_preview) ? n : -1;
    }
#endif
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
#ifdef MT_USER_SOURCES
    mt_fetched = (mt_ref_t){slot + 1u, 0, MT_PARTS[slot].fnv, 0};
#endif
    return n;
}
#endif
