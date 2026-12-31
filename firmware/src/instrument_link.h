/* SPDX-License-Identifier: GPL-3.0-only */
/* Instrument commands never call the patch loader, patch commit or preset store.
 * m1_up is available only while this transfer owns the link. A new upload or disconnect discards its prefix.
 * See web/src/instrument-link.ts for the frame layout and the statuses shared with instrument_store.h. */
#pragma once
#if defined(M1_INSTRUMENTS)
static uint32_t ins_last_ms, ins_usb_session;
#elif defined(M1_INSTRUMENT_STORE_TEST) && defined(HOST_INSTRUMENT_RAM)
#define INS_REQUEST 0x0Fu
#define INS_REPLY 0x6Fu
static unsigned ins_received;
#else
#error "Instrument link requires instrument storage"
#endif
#define INS_CHUNK_BYTES 384u
#define INS_READ_BYTES 256u
enum { INS_LIST, INS_GET, INS_CHUNK, INS_INSTALL, INS_INVENTORY, INS_RECORD, INS_REMOVE };
enum { INS_CHECKSUM = -5, INS_INTERRUPTED = -6, INS_MISSING = -7 };
static unsigned ins_total, ins_crc;
#if defined(M1_INSTRUMENTS)
_Static_assert(8 + INS_CHUNK_BYTES <= M1_RX_MAX && 9 + INS_READ_BYTES <= M1_RX_MAX &&
               6 + (8 * (9 + INS_READ_BYTES) + 6) / 7 <= sizeof m1_tx, "instrument frames fit proto.c");
#endif

/* Return bytes after the nine-byte reply header, or a refusal. Only INSTALL and REMOVE can write. */
static int instrument_command(const uint8_t *p, unsigned n, uint8_t *reply)
{
    unsigned op = p[0], slot = p[1], off = fc_u16(p + 2), total = fc_u16(p + 4), crc = fc_u16(p + 6);
#if defined(M1_INSTRUMENTS)
    if (!m1_flash_ok()) return INS_FLASH;
#endif
    if (op == INS_INVENTORY) {
        ins_received = 0;
        if (n != 8 || slot != 255 || off || total || crc) return INS_BAD;
        uint64_t projects = 0;
        uint32_t labels = ~0u;
        for (unsigned s = 0; s < bank_slots; s++) {
            if (!((bank_mask | instrument_mask) >> s & 1u)) continue;
            sl_hdr_t h;
            if (sl_head(s, &h, 0)) return INS_FLASH;
            if (sl_project(h.magic)) projects |= UINT64_C(1) << s;
            else if (!sl_instrument(h.magic)) continue;
            labels = fc_crc32(labels, (const uint8_t *)h.name, M1_NAME);
        }
        for (unsigned i = 0; i < 8; i++) {
            reply[9 + i] = instrument_mask >> (8 * i);
            reply[17 + i] = projects >> (8 * i);
        }
        eng_put32(reply + 25, sl_seq);
        eng_put32(reply + 29, ~labels);
        return 24;
    }
    if (op == INS_GET || op == INS_LIST || op == INS_RECORD || op == INS_REMOVE) {
        ins_received = 0;
        if (op == INS_REMOVE ? n != 16 || off : n != 8) return INS_BAD;
        if (op == INS_LIST) {
            if (slot != 255 || off || total || crc) return INS_BAD;
            for (unsigned i = 0; i < 8; i++) reply[9 + i] = instrument_mask >> (8 * i);
            return 8;
        }
        if (slot >= bank_slots || !((instrument_mask | (op == INS_RECORD ? bank_mask : 0)) >> slot & 1u))
            return INS_MISSING;
        sl_hdr_t h;
        if (sl_head(slot, &h, !off && op != INS_REMOVE)) return INS_FLASH;
        if (!sl_instrument(h.magic) && !(op == INS_RECORD && sl_project(h.magic))) return INS_MISSING;
        if (off || op == INS_REMOVE ? h.len != total || h.crc != crc : total || crc) return INS_INTERRUPTED;
        if (op == INS_REMOVE) {
#if defined(M1_INSTRUMENTS)
            if (m1_ins_busy()) return INS_INTERRUPTED;
#endif
            /* Re-read and verify the record, then check active and saved references before retiring it. */
            return instrument_remove(slot, fc_u32(p + 8), fc_u32(p + 12));
        }
        if (off >= h.len) return INS_BAD;
        /* Keep replies within the normal GET size, even when returning the exact slot label. */
        unsigned label = op == INS_RECORD && !off ? M1_NAME : 0;
        unsigned bytes = h.len - off < INS_READ_BYTES - label ? h.len - off : INS_READ_BYTES - label;
        reply[4] = h.len;
        reply[5] = h.len >> 8;
        reply[6] = h.crc;
        reply[7] = h.crc >> 8;
        if (off) {
            if (instrument_slice(sl_sec[slot], off, reply + 9, bytes)) return INS_FLASH;
        } else {
            if (label) memcpy(reply + 9, h.name, label);
            memcpy(reply + 9 + label, sl_buf, bytes);
        }
        return label + bytes;
    }
    if (slot != 255 || total < INS_HEADER || total > M1_PATCH_MAX || off > total) return INS_BAD;
#if defined(M1_INSTRUMENTS)
    /* Recheck on INSTALL as well as on every chunk. */
    if (m1_ins_busy()) return INS_INTERRUPTED;
    /* A disconnect can look like a suspended bus or stopped frames before the next reset. */
    unsigned session = usb.resets + usb.suspends + usb.frame_stalls;
    if (ins_received && (fm1_ms - ins_last_ms >= 2000u || session != ins_usb_session))
        ins_received = 0;
#endif
    if (op == INS_CHUNK) {
        unsigned bytes = n - 8;
        if (!bytes || bytes > INS_CHUNK_BYTES || bytes > total - off) return INS_BAD;
#if defined(M1_INSTRUMENTS)
        ins_last_ms = fm1_ms;
#endif
        if (!off) {
#if defined(M1_INSTRUMENTS)
            /* A new CHUNK takes the scratch from patch/sample, pattern and effect uploads. No old
             * COMMIT, SLOT, SMP_PUT or continuation can consume the bytes we are about to write. */
            m1_up_got = m1_up_total = fx_put_got = 0;
            ins_usb_session = session;
#endif
            ins_received = 0;
            ins_total = total;
            ins_crc = crc;
        }
        if (total != ins_total || crc != ins_crc) return INS_INTERRUPTED;
        /* Lost reply: acknowledge the same chunk without extending the transfer a second time. */
        if (off + bytes == ins_received && !memcmp(m1_up + off, p + 8, bytes)) return 0;
        if (off != ins_received) return INS_INTERRUPTED;
        memcpy(m1_up + off, p + 8, bytes);
        ins_received += bytes;
        return 0;
    }
    if (op != INS_INSTALL || n != 8 || off != total) return INS_BAD;
    if (total != ins_received || total != ins_total || crc != ins_crc) return INS_INTERRUPTED;
    ins_received = 0;
    if (m1_crc16(m1_up, total) != crc) return INS_CHECKSUM;
    int result = instrument_install(m1_up, total, 0);
    return result < 0 ? result : 0;
}

static unsigned instrument_reply(const uint8_t *p, unsigned n, uint8_t *reply)
{
    if (n < 8) {
        ins_received = 0;
        return 0;
    }
    /* proto.c replies in place. Nothing writes the status over byte 8 until CHUNK has consumed it. */
    if (reply != p) memcpy(reply, p, 8);
    int rc = instrument_command(p, n, reply);
    if (rc < 0) ins_received = 0;
    reply[8] = rc < 0 ? -rc : 0;
    return 9 + (rc > 0 ? rc : 0);
}
