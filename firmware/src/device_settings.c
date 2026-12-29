/* SPDX-License-Identifier: GPL-3.0-only */
/* Main-loop settings transaction. Needs the settings pack/store hooks,
 * flash_ok, boot_safe, patches_up and ui_dirty; for FM-1 LINK link_on, link_peer and link_sync (ui.c), ble_addr, ble_addr_make,
 * ble_forced, blk and blk_forget (midi_ble.c). */
/* DEVICE_SETTINGS: empty reads; 17 bytes set name[16] and return percent; the one byte 1 reads with the settings that
 * came later (D-1460), the one byte 2 with LIMITER too (D-1128), the one byte 3 with ASK TO SAVE too (D-908), and the
 * two bytes 3, v set ASK TO SAVE (v 1 ON, 0 OFF). Reply status, name[16], percent, physical serial[16]; to the one-byte
 * reads also VEL TO LEVEL in % (cfg.vel_level, 0 off), to 2 and 3 then LIMITER (cfg.limiter: 0 OFF, k = 1..4 -3k dB), and
 * to 3 then ASK TO SAVE (1 ON, 0 OFF). A firmware before a read or a write answers it status 1 with the 34 bytes, so the
 * editor knows it cannot report or set it (an editor that asks 1 gets the 35 bytes it knows). The two bytes 4 (which set
 * the controls layout on branch builds before the two images) answer status 1: an image has one layout, INFO's flags bit
 * 4 selects MODERN and bit 5 marks the earlier MODERN shortcuts (D-194, D-1962). Save before replying.
 *
 * FM-1 LINK (D-1870): the one byte 5 reads the 37 bytes
 * of 3, then a flags byte (DS_LINK_*: BLUETOOTH, FM-1 LINK, a peer remembered; bits 4..5 SYNC), the link's state now
 * (ble_link.h BLK_*), this FM-1's own Bluetooth address and the peer's, three lowest octets each, least significant
 * first (as link_peer). Written 5, role: 0 FM-1 LINK OFF (BLUETOOTH stays), 2 follow; 5, 1, a0, a1, a2: lead the FM-1
 * with that address and no other. Lead and follow turn BLUETOOTH on and SYNC off, and on what the clock and the
 * transport cross the link with: CLOCK OUT and TRANSPORT OUT on the leader, CLOCK IN and TRANSPORT IN on the follower. A
 * link to another FM-1 ends. The radio starts at the next quiet moment, as from the menu. */
#define DS_LINK_BT 1u
#define DS_LINK_ON 2u
#define DS_LINK_PEER 4u
#define DS_LINK_N 45u                   /* the reply's length */
typedef struct { uint8_t bt, on, sync, peer[4], ci, co, ti, to; } ds_link_t;
static void ds_link_get(ds_link_t *l)
{
    l->bt=cfg.bluetooth; l->on=link_on; l->sync=link_sync;
    l->ci=cfg.clock_in; l->co=cfg.clock_out; l->ti=cfg.transport_in; l->to=cfg.transport_out;
    memcpy(l->peer,link_peer,sizeof l->peer);
}
static void ds_link_set(const ds_link_t *l)
{
    cfg.bluetooth=l->bt; link_on=l->on; link_sync=l->sync;
    cfg.clock_in=l->ci; cfg.clock_out=l->co; cfg.transport_in=l->ti; cfg.transport_out=l->to;
    memcpy(link_peer,l->peer,sizeof link_peer);
}
static uint8_t ds_link_write(const uint8_t *p, uint32_t n)   /* the reply's status */
{
    ds_link_t old, now;
    uint8_t set[SET_LEN];
    if (p[1]>2 || n!=(p[1]==1 ? 5u : 2u)) return 1;
    if (!flash_ok || boot_safe || !patches_up) return 6;
    ds_link_get(&old);
    now=old;
    now.on=p[1]==1;
    if (p[1]) {
        now.bt=1; now.sync&=(uint8_t)~3u;
        if (now.on) {
            now.co=now.to=1;
            now.peer[0]=LINK_PEER_ON|LINK_PEER_RANDOM;   /* (every FM-1's address is random static, D-1384) */
            memcpy(now.peer+1,p+2,3);
        } else
            now.ci=now.ti=1;
    }
    ds_link_set(&now);
    settings_pack(set);
    if (store_write(SL_SETTINGS,0,set,SET_LEN)) { ds_link_set(&old); return 6; }
    if (p[1]) ble_forced=0;
    if (now.on && memcmp(old.peer,now.peer,sizeof old.peer)) blk_forget();
    ui_dirty=1;
    return 0;
}
static uint32_t ds_link_read(uint8_t *out)
{
    out[37]=(uint8_t)((cfg.bluetooth ? DS_LINK_BT : 0u) | (link_on ? DS_LINK_ON : 0u) |
                      (link_peer[0]&LINK_PEER_ON ? DS_LINK_PEER : 0u) | (link_sync&3u)<<4);
    out[38]=blk.run.sync ? 0u : blk.run.st;     /* (broadcast sync holds the radio: no link) */
    ble_addr_make();                            /* (the radio may not have started since the boot) */
    memcpy(out+39,ble_addr,3);
    memcpy(out+42,link_peer+1,3);
    return DS_LINK_N;
}
static __attribute__((noinline)) int m1_device_settings(const uint8_t *p, uint32_t n, uint8_t *out)   /* (not inlined: #1452) */
{
    uint8_t status=0, more=n && n<=2 && p[0]>=1 && p[0]<=3 && (n==1 || p[0]==3) ? p[0] : 0;
    if (n && n<=5 && p[0]==5) {
        more=5;
        if (n>1) status=ds_link_write(p,n);
    } else if (n && (!more || n==2)) {
        if (more ? p[1]>1 : n!=17 || p[16]>100 || !di_valid_name(p)) status=1;
        else if (!flash_ok || boot_safe || !patches_up) status=6;
        else {
            char old[17]; uint8_t level=di_level, ask=cfg.ask_off, set[SET_LEN];
            for (uint32_t i=0;i<17;i++) old[i]=di_name[i];
            if (more) cfg.ask_off=(uint8_t)!p[1];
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
    return more==3 ? 37 : (int)ds_link_read(out);
}
