import { beforeEach, describe, expect, it, vi } from 'vitest';

const sendMessage = vi.fn(async () => ({}));
const request = vi.fn();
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
  tabs: { sendMessage, get: async () => ({ id: 1, url: 'https://example.com/' }) },
  cookies: { getAll: async () => [], getAllCookieStores: async () => [] },
  storage: {
    local: { get: async () => ({}), set: async () => {} },
    onChanged: { addListener: () => {} },
  },
};
(globalThis as unknown as { browser?: unknown }).browser = undefined;

const { handleMenuClick } = await import('../src/background/menus');
const { collectInPage } = await import('../src/background/collect');
const { decideCapture, isExplicitTorrentHandoff, isHandoffUrl } = await import('../src/shared/rules');
const { DEFAULT_SETTINGS } = await import('../src/shared/settings');

const magnet = 'magnet:?xt=urn:btih:0123456789abcdef0123456789abcdef01234567&dn=Example';
const tab = { id: 1, url: 'https://example.com/' } as chrome.tabs.Tab;
const click = {
  menuItemId: 'cascade-link',
  linkUrl: magnet,
  frameId: 0,
} as unknown as chrome.contextMenus.OnClickData;

describe('explicit torrent handoff', () => {
  beforeEach(() => {
    sendMessage.mockClear();
    request.mockClear();
    state = {};
  });

  it('keeps automatic capture strict while accepting magnet links only explicitly', () => {
    expect(isExplicitTorrentHandoff(magnet)).toBe(true);
    expect(isExplicitTorrentHandoff('https://example.com/a.zip')).toBe(false);
    expect(isHandoffUrl(magnet)).toBe(false);
    expect(
      decideCapture({ url: magnet, filename: 'a.torrent', mime: 'application/x-bittorrent' }, DEFAULT_SETTINGS, {
        paused: false,
        bypass: false,
      }).capture,
    ).toBe(false);
  });

  it('keeps collectInPage self-contained when injected into the page', () => {
    const anchors = [
      { href: 'https://example.com/file.zip', textContent: 'zip', getAttribute: () => null },
      { href: magnet, textContent: 'magnet', getAttribute: () => null },
    ];
    const oldDoc = (globalThis as { document?: unknown }).document;
    const oldWin = (globalThis as { window?: unknown }).window;
    const oldLoc = (globalThis as { location?: unknown }).location;
    (globalThis as { document?: unknown }).document = {
      baseURI: 'https://example.com/page',
      querySelectorAll: (selector: string) =>
        selector.includes('a[href]') ? anchors : [],
    };
    (globalThis as { window?: unknown }).window = { getSelection: () => null };
    (globalThis as { location?: unknown }).location = { href: 'https://example.com/page' };
    try {
      const fn = new Function('return (' + collectInPage.toString() + ')')() as (mode: string) => {
        pageUrl: string;
        items: Array<{ url: string; kind: string }>;
      };
      const result = fn('links');
      const urls = result.items.map((item) => item.url);
      expect(urls).toContain('https://example.com/file.zip');
      expect(urls).toContain(magnet);
    } finally {
      (globalThis as { document?: unknown }).document = oldDoc;
      (globalThis as { window?: unknown }).window = oldWin;
      (globalThis as { location?: unknown }).location = oldLoc;
    }
  });

  it('shows the unified message without calling the app when the capability is denied', async () => {
    state = { capabilities: ['queue'], unsupportedFeatures: [] };
    await handleMenuClick(click, tab);
    expect(request).not.toHaveBeenCalled();
    expect(sendMessage).toHaveBeenCalledWith(
      1,
      { kind: 'toast', text: "Torrent support isn't available in this build." },
      { frameId: 0 },
    );
  });

  it('delivers the magnet and surfaces an accepted:false error to the user', async () => {
    state = { capabilities: ['torrents'], unsupportedFeatures: [] };
    request.mockResolvedValueOnce({
      accepted: false,
      error: { code: 'invalid_magnet', message: 'Invalid torrent link.' },
    });
    await handleMenuClick(click, tab);
    expect(request).toHaveBeenCalledTimes(1);
    expect(request.mock.calls[0]![0]).toMatchObject({ type: 'download', url: magnet });
    expect(sendMessage).toHaveBeenCalledWith(
      1,
      { kind: 'toast', text: 'Invalid torrent link.' },
      { frameId: 0 },
    );
  });
});
