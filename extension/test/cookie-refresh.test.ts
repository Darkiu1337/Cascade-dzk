import { beforeEach, describe, expect, it, vi } from 'vitest';
import type { CookieLike } from '../src/shared/cookies';
import type { QueueItem, RefreshCookiesRequest } from '../src/shared/protocol';
import type { AuthRefreshState } from '../src/background/cookie-refresh';

let cookieStores: Array<{ id: string; incognito?: boolean }> = [];
let getAllCalls: Array<{ url: string; storeId?: string }> = [];
let cookieProvider: (details: { url: string; storeId?: string }) => CookieLike[] = () => [];
let persisted: AuthRefreshState = {};

(globalThis as unknown as { chrome: unknown }).chrome = {
  runtime: { getManifest: () => ({ version: '1.0.0' }) },
  storage: {
    local: { get: async () => ({}), set: async () => {} },
    onChanged: { addListener: () => {} },
  },
  cookies: {
    getAllCookieStores: async () => cookieStores,
    getAll: async (details: { url: string; storeId?: string }) => {
      getAllCalls.push(details);
      return cookieProvider(details);
    },
  },
};

const {
  AUTH_REFRESH_COOLDOWN_MS,
  AuthCookieRefresher,
  AUTH_REFRESH_MAX_ATTEMPTS,
} = await import('../src/background/cookie-refresh');

const laxPrefs: CookieLike[] = [{ name: 'prefs', value: 'p1', path: '/', sameSite: 'lax' }];
const allBank: CookieLike[] = [
  { name: 'session', value: 's1', path: '/', sameSite: 'strict' },
  ...laxPrefs,
];

function authItem(overrides: Partial<QueueItem> = {}): QueueItem {
  return {
    id: 'dl-1',
    name: 'file.zip',
    status: 'failed',
    received: 0,
    size: 0,
    speed: 0,
    kind: 'archive',
    error: 'login required',
    errorCode: 'auth_expired',
    url: 'https://bank.example/statement.pdf',
    pageUrl: 'https://bank.example/account',
    incognito: false,
    ...overrides,
  };
}

function memoryStore() {
  return {
    loadState: async () => JSON.parse(JSON.stringify(persisted)) as AuthRefreshState,
    saveState: async (state: AuthRefreshState) => {
      persisted = JSON.parse(JSON.stringify(state)) as AuthRefreshState;
    },
  };
}

function collector() {
  const requests: RefreshCookiesRequest[] = [];
  return {
    requests,
    refresh: async (request: RefreshCookiesRequest) => {
      requests.push(request);
      return { ok: true };
    },
  };
}

beforeEach(() => {
  cookieStores = [];
  getAllCalls = [];
  cookieProvider = () => [];
  persisted = {};
});

describe('auth-expired cookie refresh safety', () => {
  it('omits SameSite=Strict cookies when the page context is cross-site or unknown', async () => {
    cookieProvider = () => allBank;
    const { requests, refresh } = collector();
    const refresher = new AuthCookieRefresher({ ...memoryStore(), refresh, now: () => 1000 });

    await refresher.refresh([authItem({ pageUrl: 'https://evil.example/' })]);
    expect(requests[0]?.cookies).toBe('prefs=p1');

    await refresher.refresh(
      [authItem({ id: 'dl-2', pageUrl: '' })],
      undefined,
    );
    expect(requests[1]?.cookies).toBe('prefs=p1');
  });

  it('keeps Strict cookies only when the top-level initiator page is the same scheme+host', async () => {
    cookieProvider = () => allBank;
    const { requests, refresh } = collector();
    const refresher = new AuthCookieRefresher({
      ...memoryStore(),
      refresh,
      now: () => 1000,
    });

    await refresher.refresh([authItem()]);
    expect(requests[0]?.cookies).toBe('session=s1; prefs=p1');
  });

  it('skips account-lock hosts and items without a valid URL before reading cookies', async () => {
    cookieProvider = () => allBank;
    const { requests, refresh } = collector();
    const refresher = new AuthCookieRefresher({ ...memoryStore(), refresh, now: () => 1000 });

    await refresher.refresh([authItem({ url: 'https://www.instagram.com/p/abc/' })]);
    await refresher.refresh([authItem({ id: 'dl-2', url: undefined })]);
    await refresher.refresh([authItem({ id: 'dl-3', url: 'not a url' })]);
    expect(requests).toEqual([]);
    expect(getAllCalls).toEqual([]);
  });

  it('uses the incognito cookie store and skips safely when it cannot be established', async () => {
    cookieProvider = ({ storeId }) =>
      storeId === '1' ? [{ name: 'inc', value: 'yes', path: '/', sameSite: 'lax' }] : [{ name: 'regular', value: 'no', path: '/' }];
    const { requests, refresh } = collector();
    const item = authItem({ incognito: true });

    // No incognito store: never fall back to the regular store.
    cookieStores = [{ id: '0' }];
    await new AuthCookieRefresher({ ...memoryStore(), refresh, now: () => 1000 }).refresh([item]);
    expect(requests).toEqual([]);
    expect(getAllCalls).toEqual([]);

    // Incognito store exists: read only it, and for both URL and final URL.
    cookieStores = [{ id: '0' }, { id: '1', incognito: true }];
    await new AuthCookieRefresher({ ...memoryStore(), refresh, now: () => 2000 }).refresh([
      authItem({ id: 'dl-2', incognito: true, finalUrl: 'https://cdn.example/file' }),
    ]);
    expect(requests[0]?.cookies).toBe('inc=yes');
    expect(requests[0]?.finalUrlCookies).toBe('inc=yes');
    expect(getAllCalls.length).toBe(2);
    expect(getAllCalls.every((c) => c.storeId === '1')).toBe(true);
  });
});

describe('auth-expired cookie refresh request', () => {
  it('sends finalUrlCookies using the same incognito/page context', async () => {
    cookieProvider = ({ url }) =>
      url.includes('cdn.example')
        ? [{ name: 'cdn', value: 'c2', path: '/', sameSite: 'lax' }]
        : [{ name: 'session', value: 's1', path: '/', sameSite: 'strict' }];
    const { requests, refresh } = collector();
    const refresher = new AuthCookieRefresher({ ...memoryStore(), refresh, now: () => 1000 });

    await refresher.refresh([
      authItem({
        url: 'https://bank.example/file',
        finalUrl: 'https://cdn.example/file',
        pageUrl: 'https://bank.example/page',
      }),
    ]);
    expect(requests[0]).toMatchObject({
      type: 'refreshCookies',
      downloadId: 'dl-1',
      cookies: 'session=s1',
      finalUrlCookies: 'cdn=c2',
    });
  });

  it('still sends when only finalUrl cookies are available', async () => {
    cookieProvider = ({ url }) =>
      url.includes('cdn.example') ? [{ name: 'cdn', value: 'c2', path: '/', sameSite: 'lax' }] : [];
    const { requests, refresh } = collector();
    const refresher = new AuthCookieRefresher({ ...memoryStore(), refresh, now: () => 1000 });

    await refresher.refresh([
      authItem({
        url: 'https://bank.example/file',
        finalUrl: 'https://cdn.example/file',
        pageUrl: '',
      }),
    ]);
    expect(requests[0]).toMatchObject({ cookies: '', finalUrlCookies: 'cdn=c2' });
  });

  it('does not send when both cookie headers are empty', async () => {
    const { requests, refresh } = collector();
    const refresher = new AuthCookieRefresher({ ...memoryStore(), refresh, now: () => 1000 });

    await refresher.refresh([authItem()]);
    expect(requests).toEqual([]);
    expect(persisted['dl-1']).toBeUndefined();

    // Once cookies become available a later poll refreshes immediately.
    cookieProvider = () => laxPrefs;
    await refresher.refresh([authItem()]);
    expect(requests.length).toBe(1);
  });
});

describe('auth-expired cookie refresh cooldown, attempts and concurrency', () => {
  it('persists cooldown/attempts across worker restarts and stops after max attempts', async () => {
    cookieProvider = () => laxPrefs;
    const requests: RefreshCookiesRequest[] = [];
    const refresh = async (request: RefreshCookiesRequest) => {
      requests.push(request);
      throw Object.assign(new Error('still failing'), { code: 'app_error' });
    };
    const store = memoryStore();
    let now = 10_000;
    const make = () => new AuthCookieRefresher({ ...store, refresh, now: () => now });

    await make().refresh([authItem()]);
    expect(requests.length).toBe(1);
    // Simulated service-worker restart with the same persisted state: cooldown still applies.
    await make().refresh([authItem()]);
    expect(requests.length).toBe(1);

    for (let i = 1; i < AUTH_REFRESH_MAX_ATTEMPTS; i++) {
      now += AUTH_REFRESH_COOLDOWN_MS + 1;
      await make().refresh([authItem()]);
    }
    expect(requests.length).toBe(AUTH_REFRESH_MAX_ATTEMPTS);

    now += AUTH_REFRESH_COOLDOWN_MS + 1;
    await make().refresh([authItem()]);
    expect(requests.length).toBe(AUTH_REFRESH_MAX_ATTEMPTS);

    // Once the item leaves auth_expired (or disappears), retry state is cleared.
    await make().refresh([authItem({ errorCode: 'http_error' })]);
    expect(persisted['dl-1']).toBeUndefined();
    await make().refresh([authItem()]);
    expect(requests.length).toBe(AUTH_REFRESH_MAX_ATTEMPTS + 1);
  });

  it('clears retry state when the id disappears or a refresh succeeds', async () => {
    cookieProvider = () => laxPrefs;
    const { requests, refresh } = collector();
    const store = memoryStore();
    const refresher = new AuthCookieRefresher({ ...store, refresh, now: () => 1000 });

    await refresher.refresh([authItem()]);
    expect(persisted['dl-1']).toBeUndefined();
    await refresher.refresh([authItem()]);
    expect(requests.length).toBe(2);

    await refresher.refresh([]);
    expect(persisted).toEqual({});
  });

  it('serializes calls and never duplicates an in-flight refresh for the same item', async () => {
    let release!: () => void;
    const gate = new Promise<void>((resolve) => {
      release = resolve;
    });
    let calls = 0;
    const refresher = new AuthCookieRefresher({
      ...memoryStore(),
      getCookies: async () => 'a=1',
      refresh: async () => {
        calls++;
        await gate;
        return { ok: true };
      },
      now: () => 1000,
    });

    const p1 = refresher.refresh([authItem()]);
    const p2 = refresher.refresh([authItem()]);
    release();
    await Promise.all([p1, p2]);
    expect(calls).toBe(1);
  });

  it('reports unsupported once and keeps the attempt recorded', async () => {
    const onUnsupported = vi.fn();
    const refresher = new AuthCookieRefresher({
      ...memoryStore(),
      getCookies: async () => 'a=1',
      refresh: async () => {
        throw Object.assign(new Error('unknown'), { code: 'unsupported' });
      },
      now: () => 1000,
      onUnsupported,
    });

    await refresher.refresh([authItem()]);
    expect(onUnsupported).toHaveBeenCalledTimes(1);
    expect(persisted['dl-1']?.attempts).toEqual([1000]);
  });

  it('stops processing remaining due items after unsupported and calls onUnsupported once per run', async () => {
    cookieProvider = () => laxPrefs;
    const requests: RefreshCookiesRequest[] = [];
    const onUnsupported = vi.fn();
    const refresher = new AuthCookieRefresher({
      ...memoryStore(),
      refresh: async (request: RefreshCookiesRequest) => {
        requests.push(request);
        throw Object.assign(new Error('unknown'), { code: 'unsupported' });
      },
      onUnsupported,
      now: () => 1000,
    });

    await refresher.refresh([
      authItem({ id: 'dl-1' }),
      authItem({ id: 'dl-2', url: 'https://bank.example/other.pdf' }),
      authItem({ id: 'dl-3', url: 'https://bank.example/third.pdf' }),
    ]);
    expect(requests.map((r) => r.downloadId)).toEqual(['dl-1']);
    expect(onUnsupported).toHaveBeenCalledTimes(1);
    expect(persisted['dl-1']?.attempts).toEqual([1000]);
    expect(persisted['dl-2']).toBeUndefined();
    expect(persisted['dl-3']).toBeUndefined();
  });

  it('does not send items when refreshCookies is explicitly degraded', async () => {
    cookieProvider = () => laxPrefs;
    const requests: RefreshCookiesRequest[] = [];
    const refresher = new AuthCookieRefresher({
      ...memoryStore(),
      refresh: async (request: RefreshCookiesRequest) => {
        requests.push(request);
        return { ok: true };
      },
      now: () => 1000,
    });

    await refresher.refresh([authItem()], undefined, undefined, ['refreshCookies']);
    expect(requests).toEqual([]);
  });

  it('does not keep a previously clean cache when a later storage read fails', async () => {
    let loads = 0;
    let fail = false;
    const refresher = new AuthCookieRefresher({
      loadState: async () => {
        loads++;
        if (fail) throw new Error('storage read failed');
        return {};
      },
      saveState: async () => {},
      getCookies: async () => '',
      now: () => 1000,
    });
    await refresher.refresh([]);
    expect(loads).toBe(1);

    // A candidate forces a reload; its failure must invalidate the clean cache.
    fail = true;
    await refresher.refresh([authItem()]);
    expect(loads).toBe(2);
    await refresher.refresh([]);
    expect(loads).toBe(3);
  });

  it('keeps cooldown/attempt state in memory when storage read and write fail', async () => {
    cookieProvider = () => laxPrefs;
    const requests: RefreshCookiesRequest[] = [];
    let now = 10_000;
    const refresher = new AuthCookieRefresher({
      loadState: async () => {
        throw new Error('storage read failed');
      },
      saveState: async () => {
        throw new Error('storage write failed');
      },
      refresh: async (request: RefreshCookiesRequest) => {
        requests.push(request);
        throw Object.assign(new Error('still failing'), { code: 'app_error' });
      },
      now: () => now,
    });

    await refresher.refresh([authItem()]);
    expect(requests.length).toBe(1);

    // A poll 1.5s later during cooldown must not spam the app even without persisted state.
    now += 1500;
    await refresher.refresh([authItem()]);
    expect(requests.length).toBe(1);

    for (let i = 1; i < AUTH_REFRESH_MAX_ATTEMPTS; i++) {
      now += AUTH_REFRESH_COOLDOWN_MS + 1;
      await refresher.refresh([authItem()]);
    }
    expect(requests.length).toBe(AUTH_REFRESH_MAX_ATTEMPTS);

    now += AUTH_REFRESH_COOLDOWN_MS + 1;
    await refresher.refresh([authItem()]);
    expect(requests.length).toBe(AUTH_REFRESH_MAX_ATTEMPTS);

    // Leaving auth_expired prunes the in-memory record so a new auth_expired starts fresh.
    await refresher.refresh([authItem({ errorCode: 'http_error' })]);
    await refresher.refresh([authItem()]);
    expect(requests.length).toBe(AUTH_REFRESH_MAX_ATTEMPTS + 1);
  });
});
