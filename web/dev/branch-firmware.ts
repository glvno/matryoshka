// SPDX-License-Identifier: GPL-3.0-only
// The dev server's Flash tab installs this checkout's firmware, not the packages the app bundles: firmware/matryoshka.json,
// .fwsc (MODERN's), matryoshka-legacy.json and .fwsc (LEGACY's, D-1962) and the screen font that goes with it (matryoshka-font.bin, #602) are answered with the firmware CI build of the
// checked-out commit (scripts/branch-firmware.mjs: never an older firmware), after emu:smoke passed on it (started on the
// first request, about four minutes; the tab polls); the font is a 404 when the run has none. The published site and
// `npm run build` are unchanged. MATRYOSHKA_BUNDLED_FIRMWARE=1 npm run dev serves the bundled one.
import { existsSync, readFileSync } from 'node:fs';
import { join } from 'node:path';
import type { IncomingMessage, ServerResponse } from 'node:http';
import type { Plugin } from 'vite';
import { download, findBuild, gateDir, smoke, smokeState } from '../scripts/branch-firmware.mjs';

interface Build { id?: string; headSha?: string; sha: string; branch: string; same?: boolean; dirty: boolean; error?: string }

export function branchFirmware(): Plugin {
  let memo: { at: number; build: Promise<Build> } | null = null;
  const build = (): Promise<Build> => {
    if (!memo || Date.now() - memo.at > 15_000) memo = { at: Date.now(), build: findBuild() as Promise<Build> };
    return memo.build;
  };
  const send = (res: ServerResponse, status: number, type: string, body: string | Buffer): void => {
    res.statusCode = status;
    res.setHeader('Content-Type', type);
    res.setHeader('Cache-Control', 'no-store');
    res.end(body);
  };
  const json = (res: ServerResponse, o: object): void => send(res, 200, 'application/json', JSON.stringify(o));

  return {
    name: 'branch-firmware',
    apply: 'serve',
    configureServer(server) {
      if (process.env.MATRYOSHKA_BUNDLED_FIRMWARE) return;
      server.middlewares.use(async (req: IncomingMessage, res: ServerResponse, next: () => void) => {
        const path = (req.url ?? '').split('?')[0];
        // (each image's, D-1962: matryoshka.* MODERN's, matryoshka-legacy.* LEGACY's)
        const own = /\/firmware\/(matryoshka(?:-legacy)?)\.(json|fwsc)$/.exec(path), stem = own?.[1] ?? 'matryoshka';
        const isJson = own?.[2] === 'json';
        const isFont = path.endsWith('/firmware/matryoshka-font.bin');
        if (!own && !isFont) return next();
        try {
          const b = await build();
          const label = b.id
            ? `the ${b.branch} branch's CI build (commit ${b.headSha!.slice(0, 7)}${b.same ? '' : `, the same firmware as ${b.sha.slice(0, 7)}`}, run ${b.id})` +
              (b.dirty ? '; firmware/ has uncommitted changes, which it does not have' : '')
            : '';
          if (!b.id) {
            if (isJson) return json(res, { version: '?', product: '?', size: 0, sha256: '', dev: `dev server: ${b.error}`, wait: 'Nothing to install from this branch yet (MATRYOSHKA_BUNDLED_FIRMWARE=1 npm run dev serves the bundled package).' });
            return send(res, 409, 'text/plain', b.error ?? 'no build');
          }
          const dir: string = await download(b.id);
          // Both images use the same font. A font request must not start a test of the other layout.
          if (isFont) {
            const font = join(dir, 'matryoshka-font.bin');
            if (!existsSync(font)) return send(res, 404, 'text/plain', `run ${b.id} has no screen font`);
            if (![stem, 'matryoshka-legacy'].some(name => smokeState(dir, name) === 'passed'))
              return send(res, 409, 'text/plain', 'emu:smoke has not passed on this build');
            return send(res, 200, 'application/octet-stream', readFileSync(font));
          }
          if (!existsSync(join(dir, `${stem}.json`))) return send(res, 404, 'text/plain', `run ${b.id} has no ${stem}.json`);
          const log = join(gateDir(dir, stem), 'smoke.log');
          let state: string = smokeState(dir, stem);
          if (state === 'none') {
            void smoke(dir, stem, true).then((ok: boolean) => server.config.logger.info(`[branch-firmware] emu:smoke ${ok ? 'passed' : 'FAILED'} on run ${b.id} (${log})`));
            server.config.logger.info(`[branch-firmware] emu:smoke started on run ${b.id} (${stem})`);
            state = 'running';
          }
          if (isJson) {
            const side = JSON.parse(readFileSync(join(dir, `${stem}.json`), 'utf8')) as { font?: string | number };
            // (build.py names the font in hex; the Install panel takes the number, as sync-firmware.mjs writes it)
            if (typeof side.font === 'string') side.font = Number.parseInt(side.font, 16);
            const wait = state === 'running' ? 'emu:smoke is running on it (about four minutes); installing opens when it passes.'
              : state === 'failed' ? `emu:smoke failed on this build: nothing to install (${log}; delete smoke.failed there to run it again).`
              : undefined;
            return json(res, { ...side, dev: `dev server: ${label}`, ...(wait ? { wait } : {}) });
          }
          if (state !== 'passed') return send(res, 409, 'text/plain', 'emu:smoke has not passed on this build');
          return send(res, 200, 'application/octet-stream', readFileSync(join(dir, `${stem}.fwsc`)));
        } catch (e) {
          if (isJson) return json(res, { version: '?', product: '?', size: 0, sha256: '', dev: `dev server: ${(e as Error).message}`, wait: 'Nothing to install.' });
          return send(res, 500, 'text/plain', (e as Error).message);
        }
      });
    },
  };
}
