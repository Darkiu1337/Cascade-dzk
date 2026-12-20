import { beforeEach, describe, expect, it, vi } from 'vitest';

const request = vi.fn();
const getAll = vi.fn(async (..._args: unknown[]): Promise<Array<{ name: string; value: string; path: string }>> => []);
const tabsGet = vi.fn(async () => ({ id: 3, url: 'https://example.com/page', incognito: false }) as chrome.tabs.Tab);
let state: { capabilities?: string[]; unsupportedFeatures?: string[] } = {};

vi.mock('../src/background/native', () => ({
  native: { request: (msg: unknown, opts?: unknown) => request(msg, opts) },
}));
vi.mock('../src/background/state', () => ({
  getState: async () => state,
  getConnection: () => ({ state: 'connected' }),
  markCapabilityUnsupported: async (cap: string) => {
    state = {
      ...state,
      capabilities: state.capabilities?.filter((c) => c !== cap),
      unsupportedFeatures: [...(state.unsupportedFeatures ?? []), cap],
    };
  },
}));

(globalThis as unknown as { chrome: unknown }).chrome = {
  runtime: { getManifest: () => ({ version: '1.0.0' }), id: 'ext' },
  tabs: { get: tabsGet },
  cookies: { getAll, getAllCookieStores: async () => [] },
};
(globalThis as unknown as { browser?: unknown }).browser = undefined;

const { ADD_LINK_TIMEOUT_MS, handleAddLink } = await import('../src/background/add-link');
const { isSupportedAddLinkUrl } = await import('../src/shared/add-link');

const magnet = 'magnet:?xt=urn:btih:0123456789abcdef0123456789abcdef01234567&dn=Example';

describe('addLink background handler', () => {
  beforeEach(() => {
    request.mockReset();
    getAll.mockReset();
    getAll.mockResolvedValue([{ name: 'session', value: 'abc', path: '/' }]);
    tabsGet.mockReset();
    tabsGet.mockResolvedValue({ id: 3, url: 'https://example.com/page', incognito: false } as chrome.tabs.Tab);
    state = { capabilities: ['addLink', 'torrents'], unsupportedFeatures: [] };
  });

  it('sends magnets without reading cookies and HTTP links with page cookies', async () => {
    request.mockResolvedValueOnce({ ok: true, accepted: true, kind: 'torrent', fileName: 'Example' });
    await expect(handleAddLink(magnet, 3)).resolves.toEqual({ ok: true });
    expect(getAll).not.toHaveBeenCalled();
    expect(request).toHaveBeenCalledTimes(1);
    expect(request.mock.calls[0]![0]).toMatchObject({
      type: 'addLink',
      url: magnet,
      pageUrl: 'https://example.com/page',
      referrer: 'https://example.com/page',
      cookies: '',
      incognito: false,
      browser: expect.any(String),
      userAgent: expect.any(String),
    });
    expect(request.mock.calls[0]![1]).toEqual({ timeoutMs: ADD_LINK_TIMEOUT_MS });
    expect(ADD_LINK_TIMEOUT_MS).toBe(20_000);

    request.mockResolvedValueOnce({ ok: true, accepted: true, kind: 'http', fileName: 'file.zip', size: 42, mime: 'application/zip' });
    await expect(handleAddLink('https://example.com/file.zip', 3)).resolves.toEqual({ ok: true });
    expect(getAll).toHaveBeenCalledTimes(1);
    expect(request.mock.calls[1]![0]).toMatchObject({
      type: 'addLink',
      url: 'https://example.com/file.zip',
      pageUrl: 'https://example.com/page',
      cookies: 'session=abc',
      incognito: false,
    });
  });

  it('surfaces accepted:false errors and degrades the capability on unsupported', async () => {
    request.mockResolvedValueOnce({
      ok: true,
      accepted: false,
      error: { code: 'invalid_magnet', message: 'Invalid torrent link.' },
    });
    await expect(handleAddLink(magnet, 3)).resolves.toEqual({
      ok: false,
      error: 'Invalid torrent link.',
      code: 'invalid_magnet',
    });
    expect(state.unsupportedFeatures).toEqual([]);

    request.mockRejectedValueOnce({ code: 'unsupported', message: 'Add link is not supported.' });
    await expect(handleAddLink(magnet, 3)).resolves.toMatchObject({ ok: false, code: 'unsupported' });
    expect(state.capabilities).toEqual(['torrents']);
    expect(state.unsupportedFeatures).toEqual(['addLink']);

    state = { capabilities: ['addLink', 'torrents'], unsupportedFeatures: [] };
    request.mockResolvedValueOnce({
      ok: true,
      accepted: false,
      error: { code: 'unsupported', message: 'This version cannot add links.' },
    });
    await expect(handleAddLink(magnet, 3)).resolves.toEqual({
      ok: false,
      error: 'This version cannot add links.',
      code: 'unsupported',
    });
    expect(state.capabilities).toEqual(['torrents']);
    expect(state.unsupportedFeatures).toEqual(['addLink']);

    // A build without torrents rejects a magnet without degrading the Add link feature.
    state = { capabilities: ['addLink'], unsupportedFeatures: [] };
    request.mockResolvedValueOnce({
      ok: true,
      accepted: false,
      error: { code: 'unsupported', message: "Torrent support isn't available in this build." },
    });
    await expect(handleAddLink(magnet, 3)).resolves.toEqual({
      ok: false,
      error: "Torrent support isn't available in this build.",
      code: 'torrents_unsupported',
    });
    expect(state.capabilities).toEqual(['addLink']);
    expect(state.unsupportedFeatures).toEqual([]);
  });

  it('rejects denied capabilities and unsupported schemes without calling the app', async () => {
    state = { capabilities: ['queue'], unsupportedFeatures: [] };
    await expect(handleAddLink(magnet, 3)).resolves.toMatchObject({ ok: false, code: 'unsupported' });
    expect(request).not.toHaveBeenCalled();

    state = { capabilities: ['addLink'], unsupportedFeatures: [] };
    await expect(handleAddLink('javascript:alert(1)', 3)).resolves.toMatchObject({ ok: false, code: 'invalid_link' });
    await expect(handleAddLink('magnet:', 3)).resolves.toMatchObject({ ok: false, code: 'invalid_link' });
    expect(request).not.toHaveBeenCalled();
    expect(isSupportedAddLinkUrl(magnet)).toBe(true);
    expect(isSupportedAddLinkUrl('ftps://example.com/a.torrent')).toBe(true);
    expect(isSupportedAddLinkUrl('https://example.com/')).toBe(true);
    expect(isSupportedAddLinkUrl('http://')).toBe(false);
    expect(isSupportedAddLinkUrl('file:///tmp/a.torrent')).toBe(false);
  });
});
