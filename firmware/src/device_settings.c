/* SPDX-License-Identifier: GPL-3.0-only */
/* Main-loop settings transaction. Needs the settings pack/store hooks,
 * flash_ok, boot_safe, patches_up and ui_dirty. */
/* DEVICE_SETTINGS: empty reads; 17 bytes set name[16] and return percent; the one byte 1 reads with the settings that
 * came later (D-1460), the one byte 2 with LIMITER too (D-1128), the one byte 3 with ASK TO SAVE too (D-908), and the
 * two bytes 3, v set ASK TO SAVE (v 1 ON, 0 OFF). Reply status, name[16], percent, physical serial[16]; to the one-byte
 * reads also VEL TO LEVEL in % (cfg.vel_level, 0 off), to 2 and 3 then LIMITER (cfg.limiter: 0 OFF, k = 1..4 -3k dB), and
 * to 3 then ASK TO SAVE (1 ON, 0 OFF). A firmware before a read or a write answers it status 1 with the 34 bytes, so the
 * editor knows it cannot report or set it (an editor that asks 1 gets the 35 bytes it knows). The two bytes 4, layout
 * set GLO > SYSTEM > UPDATE > CONTROLS (#552, feature bit 50: 0 CLASSIC, 1 MODERN) as turning the row does, its message
 * too; INFO's flags bit 4 then says MODERN, an INFO follows, and the reply is the 34 bytes. Save before replying. */
static __attribute__((noinline)) int m1_device_settings(const uint8_t *p, uint32_t n, uint8_t *out)   /* (not inlined: #1452) */
{
    uint8_t status=0, more=n && n<=2 && p[0]>=1 && p[0]<=3 && (n==1 || p[0]==3) ? p[0] : 0, lay=n==2 && p[0]==4;
    if (n && (!more || n==2)) {
        if (more || lay ? p[1]>1 : n!=17 || p[16]>100 || !di_valid_name(p)) status=1;
        else if (!flash_ok || boot_safe || !patches_up) status=6;
        else {
            char old[17]; uint8_t level=di_level, ask=cfg.ask_off, set[SET_LEN];
            for (uint32_t i=0;i<17;i++) old[i]=di_name[i];
            if (lay)                                    /* (menu.c: switches only on a change) */
                setting_step(MR_CONTROLS, (int32_t)p[1]*2-1);
            else if (more) cfg.ask_off=(uint8_t)!p[1];
            else {
                for (uint32_t i=0;i<16;i++) di_name[i]=(char)p[i];
                di_name[16]=0; di_level=p[16];
            }
            settings_pack(set);
            if (store_write(SL_SETTINGS,0,set,SET_LEN)) {
                for (uint32_t i=0;i<17;i++) di_name[i]=old[i];
                di_level=level; cfg.ask_off=ask; status=6;
            }
            ui_dirty=1;
        }
    }
    out[0]=status;
    for (uint32_t i=0;i<16;i++) { out[1+i]=(uint8_t)di_name[i]; out[18+i]=di_serial[i]; }
    out[17]=di_level;
    if (!more || status==1) return 34;
    out[34]=cfg.vel_level;
    if (more==1) return 35;
    out[35]=cfg.limiter;
    if (more==2) return 36;
    out[36]=(uint8_t)!cfg.ask_off;
    return 37;
}
