// SPDX-License-Identifier: GPL-3.0-only
import { describe, expect, it } from 'vitest';
import { ensureRigIgnored, RigIsolationError } from './rig-link.mjs';

const B = { glo: 7 };
const ENC = { select: 0, algo: 1, k1: 2, k4: 5 };
/** a rig's menu: from 1.42 five areas stepped by SELECT, EDITOR on LINK > CONNECTIONS' K4 (#1861); `areas: false` the
 *  menu before it, its tabs' pages stepped by ALGO, EDITOR on SYSTEM 2/4's K1 (seven steps on) */
function target({ supported = true, ignored = false, menu = true, applies = true, areas = true } = {}) {
  const at = () => (areas ? 3 : 7);
  return {
    ignored, saved: false, writes: [], place: 0, open: false,
    async info() { return { features: supported ? 1 << 19 : 0, editorIgnored: this.ignored }; },
    async home() { this.open = false; return true; },
    async tap() { this.open = !this.open; this.place = 0; },
    async elapse() {},
    async waitText(s) { return this.open && (areas ? s === 'TIME SIG' && this.place === 0 : s === 'ALGO tab'); },
    async turn(enc) {
      this.writes.push(enc);
      if (enc === (areas ? ENC.select : ENC.algo)) this.place = (this.place + 1) % (areas ? 5 : 11);
      if (enc === (areas ? ENC.k4 : ENC.k1) && applies && this.open && this.place === at()) this.ignored = true;
    },
    async screen() {
      const v = { s: this.ignored ? 'IGNORE' : 'ALLOW' };
      if (!this.open || !menu || this.place !== at()) return { texts: [{ s: 'FROM EDITOR' }] };
      return { texts: areas ? [{ s: 'LINK' }, { s: 'CONNECTIONS' }, { s: 'BLUETOOTH' }, { s: 'FM-1 LINK' }, { s: 'FORGET' }, { s: 'EDITOR' }, v]
        : [{ s: 'SYSTEM 2/4' }, { s: 'EDITOR' }, v] };
    },
    async diag(n) { if (n !== 129) throw new Error('unexpected diagnostic'); this.saved = this.ignored; },
  };
}

describe('rig editor isolation', () => {
  it('changes ALLOW to IGNORE on LINK > CONNECTIONS, saves settings, and restores IGNORE after a reset', async () => {
    const rig = target();
    await ensureRigIgnored(rig, B, ENC);
    expect(rig.ignored).toBe(true);
    expect(rig.saved).toBe(true);
    expect(rig.open).toBe(false);
    expect(rig.writes).toEqual([ENC.select, ENC.select, ENC.select, ENC.k4]);
    rig.ignored = rig.saved = false;
    await ensureRigIgnored(rig, B, ENC);
    expect(rig.ignored).toBe(true);
    expect(rig.saved).toBe(true);
  });
  it('finds EDITOR on SYSTEM 2/4 on firmware before the areas', async () => {
    const rig = target({ areas: false });
    await ensureRigIgnored(rig, B, ENC);
    expect(rig.ignored).toBe(true);
    expect(rig.saved).toBe(true);
    expect(rig.writes).toEqual([...Array(7).fill(ENC.algo), ENC.k1]);
  });
  it('leaves an already ignored rig and its panel state alone', async () => {
    const rig = target({ ignored: true });
    rig.open = true;
    await ensureRigIgnored(rig, B, ENC);
    expect(rig.open).toBe(true);
    expect(rig.writes).toEqual([]);
  });
  it('persists an already ignored rig before an install or a new run', async () => {
    const rig = target({ ignored: true });
    await ensureRigIgnored(rig, B, ENC, true);
    expect(rig.saved).toBe(true);
    expect(rig.writes).toEqual([]);
  });
  it('refuses unsupported firmware before touching the panel', async () => {
    const rig = target({ supported: false });
    await expect(ensureRigIgnored(rig, B, ENC)).rejects.toBeInstanceOf(RigIsolationError);
    expect(rig.writes).toEqual([]);
  });
  it('never turns a settings knob when only the FROM EDITOR footer matches', async () => {
    for (const areas of [true, false]) {
      const rig = target({ menu: false, areas });
      await expect(ensureRigIgnored(rig, B, ENC)).rejects.toThrow(/EDITOR row/);
      expect(rig.writes).not.toContain(ENC.k1);
      expect(rig.writes).not.toContain(ENC.k4);
      expect(rig.saved).toBe(false);
    }
  });
  it('refuses to proceed when INFO still reports ALLOW after turning the setting', async () => {
    const rig = target({ applies: false });
    await expect(ensureRigIgnored(rig, B, ENC)).rejects.toThrow(/INFO/);
    expect(rig.saved).toBe(false);
    expect(rig.open).toBe(false);
  });
  it('treats a lost device as a fatal isolation failure', async () => {
    const rig = target();
    rig.info = async () => { throw new Error('the rig did not answer'); };
    await expect(ensureRigIgnored(rig, B, ENC)).rejects.toBeInstanceOf(RigIsolationError);
  });
});
