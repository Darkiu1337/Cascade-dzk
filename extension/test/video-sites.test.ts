import { describe, expect, it } from 'vitest';
import { DEFAULT_VIDEO_SITES } from '../src/shared/settings';

// The app sends its own list once connected, so the two copies must not drift apart (an
// embedded youtube-nocookie.com player lost its formats that way). No Node typings here.
declare const process: {
  getBuiltinModule(id: 'node:fs'): {
    existsSync(path: URL): boolean;
    readFileSync(path: URL, encoding: 'utf8'): string;
  };
};
const fs = process.getBuiltinModule('node:fs');
const appList = new URL('../../crates/cascade-core/src/manager/capture.rs', import.meta.url);
// The app lives in a separate repository; skip the cross-check when it isn't checked out next to us.
const rust = fs.existsSync(appList) ? fs.readFileSync(appList, 'utf8') : null;

describe.skipIf(!rust)('video sites', () => {
  it('match the app list (crates/cascade-core/src/manager/capture.rs VIDEO_SITES)', () => {
    const block = /const VIDEO_SITES: &\[&str\] = &\[([\s\S]*?)\];/.exec(rust!)?.[1] ?? '';
    const app = [...block.matchAll(/"([^"]+)"/g)].map((m) => m[1]);
    expect(app.length).toBeGreaterThan(10);
    expect([...app].sort()).toEqual([...DEFAULT_VIDEO_SITES].sort());
  });
});
