import { describe, expect, it, vi } from 'vitest';

const getAll = vi.fn(async () => []);
const connectNative = vi.fn(() => {
  throw new Error('should not request for unsupported folder links');
});
(globalThis as unknown as { chrome: unknown }).chrome = {
  runtime: {
    getManifest: () => ({ version: '1.0.0' }),
    connectNative,
    sendNativeMessage: vi.fn(),
    lastError: undefined,
  },
  storage: {
    local: { get: async () => ({}), set: async () => {} },
    onChanged: { addListener: () => {} },
  },
  cookies: { getAll, getAllCookieStores: async () => [] },
};

const { sendResolveFolder } = await import('../src/background/folder');

describe('sendResolveFolder', () => {
  it('refuses generic host pages before reading cookies or calling the app', async () => {
    const reply = await sendResolveFolder('https://github.com/owner/repo');
    expect(reply).toMatchObject({ ok: true, accepted: false });
    expect(reply.message).toBeTruthy();
    expect(getAll).not.toHaveBeenCalled();
    expect(connectNative).not.toHaveBeenCalled();
  });
});
