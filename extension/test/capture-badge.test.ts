import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';

const action = {
  setBadgeText: vi.fn(async (_details: { text: string }) => {}),
  setBadgeBackgroundColor: vi.fn(async (_details: { color: string }) => {}),
  setTitle: vi.fn(async (_details: { title: string }) => {}),
};

const store: Record<string, unknown> = {};
(globalThis as unknown as { chrome: unknown }).chrome = {
  action,
  runtime: { getManifest: () => ({ version: '1.0.0' }) },
  storage: {
    local: {
      get: async (key: string) => (key in store ? { [key]: store[key] } : {}),
      set: async (patch: Record<string, unknown>) => Object.assign(store, patch),
    },
    onChanged: { addListener: () => {} },
  },
  cookies: { getAllCookieStores: async () => [], getAll: async () => [] },
};

const { maybeHandOff } = await import('../src/background/capture');
const { native } = await import('../src/background/native');
const { NativeError } = await import('../src/shared/correlator');
const { showUnreachable } = await import('../src/background/badge');

const candidate = {
  url: 'https://example.com/file.zip',
  filename: 'file.zip',
  mime: 'application/zip',
};

describe('capture hand-off failure badge', () => {
  beforeEach(() => {
    showUnreachable(false);
    vi.clearAllMocks();
  });

  afterEach(() => {
    vi.restoreAllMocks();
    showUnreachable(false);
  });

  it('does not mark the app unreachable for app-level refusals', async () => {
    vi.spyOn(native, 'request').mockRejectedValueOnce(new NativeError('unsupported', 'not supported'));
    expect(await maybeHandOff({ candidate, incognito: false })).toBe(false);
    expect(action.setBadgeText).not.toHaveBeenCalledWith({ text: '!' });
  });

  it('marks the app unreachable for transport failures', async () => {
    vi.spyOn(native, 'request').mockRejectedValueOnce(new NativeError('timeout', 'no reply'));
    expect(await maybeHandOff({ candidate, incognito: false })).toBe(false);
    expect(action.setBadgeText).toHaveBeenLastCalledWith({ text: '!' });
  });
});
