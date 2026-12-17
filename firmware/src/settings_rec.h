/* SPDX-License-Identifier: GPL-3.0-only */
/* The settings record's 16 bytes (main.c's comment above SET_VERSION says what each holds), packed and read back. Included
 * by main.c after bank_fmt and bank_set; firmware/test/settings_rec_test.c checks it (byte 4 bit 7: the image's layout) */
#define SET_VERSION 1u
#define SET_MIN 12u
#define SET_LEN 16u
static void settings_pack(uint8_t *d)
{
    d[0] = SET_VERSION;
    d[1] = (uint8_t)cur_preset;
    d[2] = (uint8_t)(octave + 8);
    d[3] = cfg.leds;
    d[4] = (uint8_t)(cfg.accel | (cfg.quick ? 0u : 2u) | (uint8_t)(out_mono << 2) | (cfg.editor_ignore ? 16u : 0u)   /* (bits 2..3: OUTPUT, #612; bit 4: EDITOR, #702) */
                     | (eng_click_get() == ENG_CLICK_ALWAYS ? 32u : eng_click_get() == ENG_CLICK_OFF ? 64u : 0u)   /* (bits 5..6: CLICK) */
                     | (CTL_LAYOUT ? 128u : 0u));   /* (bit 7: the layout of the image that wrote the record, 1 MODERN,
                                                 * D-1962; nothing reads it: an image has one layout, D-194) */
    d[6] = (uint8_t)(co_set_byte(cfg.clock_in, cfg.clock_out, cfg.transport_in, cfg.transport_out) | (out_off ? 4u : 0u));
                                                /* (bits 1, 3, 4: CLOCK OUT, TRANSPORT OUT, TRANSPORT IN off, #473, #596:
                                                 * clock_out.h; bit 2: 3.5MM OUT off, #631) */
    gt_pack(d);                                 /* bytes 5 and 7: the global tempo and TEMPO (D-907) */
    d[8] = cfg.ch;
    d[9] = cfg.midi_out;                        /* (was the mixer's level before #60: values over 1 read as on) */
    d[10] = bank_fmt;
    d[11] = (uint8_t)sel;
    d[12] = cfg.count_in;
    d[13] = (uint8_t)bank_set;
    d[14] = (uint8_t)(bank_set >> 8);
    d[15] = (uint8_t)(bank_set >> 16);
}
static int settings_unpack(const uint8_t *d, uint32_t len, uint32_t *slot, uint32_t *module)
{
    if (len < SET_MIN || d[0] != SET_VERSION)
        return -1;
    *slot = d[1];
    octave = clampi((int32_t)d[2] - 8, -3, 3);
    cfg.leds = d[3] > 2u ? 2u : d[3];
    cfg.accel = d[4] & 1u;
    cfg.quick = !(d[4] & 2u);
    out_mono = (uint8_t)(d[4] >> 2 & 3u);       /* (a record from before reads as STEREO) */
    if (out_mono > 2u)
        out_mono = 0;
    cfg.editor_ignore = (uint8_t)(d[4] >> 4 & 1u);  /* (a record from before reads as ALLOW) */
    eng_click_mode((d[4] >> 5 & 3u) == 1u ? ENG_CLICK_ALWAYS : (d[4] >> 5 & 3u) == 2u ? ENG_CLICK_OFF : ENG_CLICK_COUNT_IN);   /* (CLICK, to the engine) */
    cfg.clock_in = d[6] & 1u;
    cfg.clock_out = co_set_clock_out(d[6]);     /* (a record from before reads as ON) */
    cfg.transport_out = co_set_transport_out(d[6]);   /* (#596: a record from before reads as ON) */
    cfg.transport_in = co_set_transport_in(d[6]);
    out_off = (uint8_t)(d[6] >> 2 & 1u);        /* (a record from before reads as ON) */
    gt_unpack(d, len);                          /* bytes 5 and 7 (CPU in the bar and program change before): the global tempo */
    cfg.ch = d[8] > 16u ? 0u : d[8];
    cfg.midi_out = d[9] == 0u ? 0u : 1u;
    bank_fmt = d[10];
    *module = d[11];
    cfg.count_in = len > 12u ? (d[12] > 2u ? 2u : d[12]) : 0u;
    bank_set = len > 15u ? (uint32_t)d[13] | (uint32_t)d[14] << 8 | (uint32_t)d[15] << 16 : 0u;
    return 0;
}

