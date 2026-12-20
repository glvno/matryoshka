#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Which of MODERN's controls-chart jobs a change runs (D-1964, D-1966; the rebuild's step 11, .github/workflows/controls.yml).

- check: the checker at 3 held on a slice alone, every button group (tools/chart_check.sh), for each slice whose file
  changed, every slice when a file they share changed;
- join: the join check over all slices (npm run chart-join), a button group a job, when any chart file changed;
- agree: the agreement runs (tools/chart_agree.sh) for each slice whose file changed, every slice when a shared chart file
  or the panel firmware they drive changed; at 2 held, at 3 held on release candidates and at night.
Release candidates (`--mode rc`) and the nightly run (`--mode nightly`) run every job on every slice.
Prints GitHub step outputs: check, agree (JSON lists of slices), join (true / false), held (the agreement's).
"""
import argparse
import fnmatch
import json
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SLICES = {'S1': 'steps', 'S2': 'tracks', 'S3': 'device', 'S4': 'song', 'S5': 'steprec', 'S6': 'take', 'S7': 'menu', 'S8': 'cards'}
S6_CHARTS = ['S1+S6', 'S2+S6', 'S3+S6', 'S1+S5+S6']
SLICE_DIR = 'web/src/controls-chart/modern/slices/'
# what every slice's proof reads: the format and checker, the machine, the rows, the composition, this workflow
SHARED = ['web/src/controls-chart/*.ts', 'web/src/controls-chart/modern/*.ts', 'web/scripts/controls-chart/*',
          'web/src/controls-layout.ts', 'web/src/controls.ts', '.github/workflows/controls.yml', 'tools/controls_ci.py',
          'tools/chart_check.sh', 'tools/chart_agree.sh']
# what the agreement runs drive: the host panel core and its harness
FIRMWARE = ['firmware/src/panel.c', 'firmware/src/seq_ui.c', 'firmware/src/held_ui.c', 'firmware/src/help_ui.c',
            'firmware/src/pages_ui.c', 'firmware/src/menu.c', 'firmware/src/ui.c', 'firmware/src/pal_ui.c',
            'firmware/src/palette.c', 'firmware/src/sandbox_ui.c', 'firmware/src/midi_learn.c', 'firmware/src/controls.h',
            'firmware/test/statechart_agree.c', 'firmware/test/controls_test.h', 'firmware/test/panel_test.c']


def plan(changed, mode, present):
    if mode in ('rc', 'nightly'):
        return {'check': present, 'join': bool(present), 'agree': present, 'held': 3}
    # (fnmatch's * crosses '/': a slice's own file is never a shared one)
    hit = lambda pats: any(fnmatch.fnmatch(f, p) for f in changed if not f.startswith(SLICE_DIR) for p in pats)
    own = [s for s in present if SLICE_DIR + SLICES[s] + '.ts' in changed]
    shared = hit(SHARED)
    check = present if shared else own
    agree = present if shared or hit(FIRMWARE) else own
    return {'check': check, 'join': bool(shared or own), 'agree': agree, 'held': 2}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--base', default='', help='the commit the change is compared with (a push: the one before; a PR: its base)')
    ap.add_argument('--mode', default='targeted', choices=['targeted', 'rc', 'nightly'])
    a = ap.parse_args()
    present = [s for s, f in SLICES.items() if (ROOT / SLICE_DIR / (f + '.ts')).exists()]
    base = a.base if a.base and set(a.base) != {'0'} else 'HEAD~1'
    changed = [] if a.mode != 'targeted' else subprocess.check_output(['git', 'diff', '--name-only', f'{base}...HEAD'], cwd=ROOT).decode().split()
    p = plan(changed, a.mode, present)
    # (S6 has no page of its own: its charts are the slices it is joined with, modern.ts JOINS)
    joins = lambda xs: [c for x in xs for c in (S6_CHARTS if x == 'S6' else [x])]
    p['check'], p['agree'] = joins(p['check']), joins(p['agree'])
    print(f"check={json.dumps(p['check'])}\njoin={'true' if p['join'] else 'false'}\nagree={json.dumps(p['agree'])}\nheld={p['held']}")


if __name__ == '__main__':
    main()
