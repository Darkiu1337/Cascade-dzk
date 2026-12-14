import { api } from '../shared/api';
import { capabilityDenied, isUnsupportedError } from '../shared/capabilities';
import type { NativeError } from '../shared/correlator';
import type { QueueItem, RefreshCookiesRequest } from '../shared/protocol';
import { locksAccount } from '../shared/rules';
import { cookieHeaderFor } from './context';
import { native } from './native';

/** Persisted per-download attempt/cooldown state for auth-expired cookie refreshes. */
export const AUTH_REFRESH_STORAGE_KEY = 'cascade.authRefresh';
export const AUTH_REFRESH_COOLDOWN_MS = 3 * 60_000;
export const AUTH_REFRESH_MAX_ATTEMPTS = 3;
export const AUTH_REFRESH_ATTEMPT_WINDOW_MS = 15 * 60_000;
const AUTH_REFRESH_RETENTION_MS = 60 * 60_000;

export interface AuthRefreshRecord {
  /** Timestamps (ms) of refreshCookies requests sent for this download id. */
  attempts: number[];
  /** Last evaluation/cooldown timestamp (ms). */
  lastAt: number;
}

export type AuthRefreshState = Record<string, AuthRefreshRecord>;

export interface AuthRefreshDeps {
  loadState: () => Promise<AuthRefreshState>;
  saveState: (state: AuthRefreshState) => Promise<void>;
  getCookies: (url: string, incognito: boolean, initiator: string | undefined) => Promise<string>;
  refresh: (request: RefreshCookiesRequest) => Promise<unknown>;
  now: () => number;
  onUnsupported?: () => void | Promise<void>;
}

function normalizeState(raw: unknown): AuthRefreshState {
  if (!raw || typeof raw !== 'object') return {};
  const out: AuthRefreshState = {};
  for (const [id, value] of Object.entries(raw as Record<string, unknown>)) {
    if (!id || !value || typeof value !== 'object') continue;
    const v = value as Record<string, unknown>;
    const attempts = Array.isArray(v.attempts)
      ? v.attempts.filter((t): t is number => typeof t === 'number' && Number.isFinite(t))
      : [];
    const lastAt = typeof v.lastAt === 'number' && Number.isFinite(v.lastAt) ? v.lastAt : 0;
    if (!lastAt) continue;
    out[id] = { attempts, lastAt };
  }
  return out;
}

async function loadPersistedState(): Promise<AuthRefreshState> {
  try {
    const stored = await api.storage.local.get(AUTH_REFRESH_STORAGE_KEY);
    return normalizeState(stored[AUTH_REFRESH_STORAGE_KEY]);
  } catch {
    return {};
  }
}

async function savePersistedState(state: AuthRefreshState): Promise<void> {
  try {
    await api.storage.local.set({ [AUTH_REFRESH_STORAGE_KEY]: state });
  } catch {
    /* storage unavailable: AuthCookieRefresher memory fallback still prevents tight loops */
  }
}

function defaultGetCookies(url: string, incognito: boolean, initiator: string | undefined): Promise<string> {
  // Same protection as capture: Strict cookies only when the initiator page is provably the
  // download's own scheme+host; unknown/cross-site initiators lose Strict cookies. Incognito
  // items read only the private store (empty if it cannot be established).
  return cookieHeaderFor(url, incognito, undefined, { initiator }).catch(() => '');
}

function defaultRefresh(request: RefreshCookiesRequest): Promise<unknown> {
  return native.request(request, { noLaunch: true, timeoutMs: 2500 });
}

/** Validates an auth-expired queue item before touching any cookie store. */
export function isAuthRefreshCandidate(item: QueueItem | undefined): item is QueueItem & { id: string; url: string } {
  if (!item || item.errorCode !== 'auth_expired' || typeof item.id !== 'string' || !item.id) return false;
  if (typeof item.url !== 'string' || !/^https?:/i.test(item.url)) return false;
  if (locksAccount(item.url)) return false;
  const finalUrl = typeof item.finalUrl === 'string' ? item.finalUrl.trim() : '';
  if (finalUrl && locksAccount(finalUrl)) return false;
  return true;
}

function authItemIds(items: QueueItem[]): Set<string> {
  const ids = new Set<string>();
  for (const item of items) {
    if (item && item.errorCode === 'auth_expired' && typeof item.id === 'string' && item.id) ids.add(item.id);
  }
  return ids;
}

/** Removes records for ids that left `auth_expired` (or the queue) and prunes old attempts. */
export function reconcileAuthRefreshState(stored: AuthRefreshState, items: QueueItem[], now: number): AuthRefreshState {
  const active = authItemIds(items);
  const next: AuthRefreshState = {};
  for (const [id, rec] of Object.entries(stored)) {
    if (!active.has(id)) continue;
    if (!rec || !Number.isFinite(rec.lastAt) || now - rec.lastAt > AUTH_REFRESH_RETENTION_MS) continue;
    const attempts = rec.attempts.filter((at) => now - at < AUTH_REFRESH_ATTEMPT_WINDOW_MS);
    if (!attempts.length && now - rec.lastAt >= AUTH_REFRESH_COOLDOWN_MS) continue;
    next[id] = { attempts, lastAt: rec.lastAt };
  }
  return next;
}

function sameState(a: AuthRefreshState, b: AuthRefreshState): boolean {
  return JSON.stringify(a) === JSON.stringify(b);
}

function cloneRecord(rec: AuthRefreshRecord): AuthRefreshRecord {
  return { attempts: [...rec.attempts], lastAt: rec.lastAt };
}

function cloneState(state: AuthRefreshState): AuthRefreshState {
  const out: AuthRefreshState = {};
  for (const [id, rec] of Object.entries(state)) out[id] = cloneRecord(rec);
  return out;
}

function mergeAuthRefreshState(a: AuthRefreshState, b: AuthRefreshState): AuthRefreshState {
  const out: AuthRefreshState = {};
  const ids = new Set([...Object.keys(a), ...Object.keys(b)]);
  for (const id of ids) {
    const ra = a[id];
    const rb = b[id];
    if (!ra || !rb) {
      const rec = ra ?? rb;
      if (rec) out[id] = cloneRecord(rec);
      continue;
    }
    const attempts = [...new Set([...ra.attempts, ...rb.attempts])].sort((x, y) => x - y);
    out[id] = { attempts, lastAt: Math.max(ra.lastAt, rb.lastAt) };
  }
  return out;
}

export class AuthCookieRefresher {
  private chain: Promise<void> = Promise.resolve();
  /** Ids claimed by a pending refresh call (added synchronously, released when it settles). */
  private readonly inFlight = new Set<string>();
  /** Fallback cooldown/attempt state when `storage.local` reads or writes fail. */
  private memoryState: AuthRefreshState = {};
  private readonly deps: AuthRefreshDeps;

  constructor(deps: Partial<AuthRefreshDeps> = {}) {
    this.deps = {
      loadState: deps.loadState ?? loadPersistedState,
      saveState: deps.saveState ?? savePersistedState,
      getCookies: deps.getCookies ?? defaultGetCookies,
      refresh: deps.refresh ?? defaultRefresh,
      now: deps.now ?? (() => Date.now()),
      ...(deps.onUnsupported ? { onUnsupported: deps.onUnsupported } : {}),
    };
  }

  refresh(
    items: QueueItem[] | undefined,
    capabilities?: string[],
    onUnsupported?: () => void | Promise<void>,
    unsupportedFeatures?: string[],
  ): Promise<void> {
    if (!Array.isArray(items)) return Promise.resolve();
    const denied = capabilityDenied(capabilities, 'refreshCookies', unsupportedFeatures);
    // Claim candidate ids synchronously before any await so popup poll + watchdog calls in the
    // same tick cannot both refresh the same download.
    const claimed = new Set<string>();
    if (!denied) {
      const seen = new Set<string>();
      for (const item of items) {
        if (!isAuthRefreshCandidate(item) || seen.has(item.id)) continue;
        seen.add(item.id);
        if (!this.inFlight.has(item.id)) {
          this.inFlight.add(item.id);
          claimed.add(item.id);
        }
      }
    }
    const run = this.chain
      .then(() =>
        this.run(
          items,
          claimed,
          denied,
          capabilities,
          unsupportedFeatures,
          denied ? undefined : (onUnsupported ?? this.deps.onUnsupported),
        ),
      )
      .finally(() => {
        for (const id of claimed) this.inFlight.delete(id);
      });
    this.chain = run.catch(() => {});
    return run;
  }

  /** Mirrors the effective state in memory even when storage rejects. */
  private async persist(state: AuthRefreshState): Promise<boolean> {
    this.memoryState = cloneState(state);
    try {
      await this.deps.saveState(state);
      return true;
    } catch {
      return false;
    }
  }

  private async loadEffectiveState(
    items: QueueItem[],
    now: number,
  ): Promise<{ state: AuthRefreshState; dirty: boolean }> {
    let stored: AuthRefreshState = {};
    try {
      stored = normalizeState(await this.deps.loadState());
    } catch {
      stored = {};
    }
    // Prune the in-memory fallback alongside the persisted map so old records don't accumulate.
    this.memoryState = reconcileAuthRefreshState(this.memoryState, items, now);
    const merged = mergeAuthRefreshState(stored, this.memoryState);
    const state = reconcileAuthRefreshState(merged, items, now);
    this.memoryState = cloneState(state);
    return { state, dirty: !sameState(stored, state) || !sameState(merged, state) };
  }

  private async run(
    items: QueueItem[],
    claimed: Set<string>,
    denied: boolean,
    capabilities?: string[],
    unsupportedFeatures?: string[],
    onUnsupported?: () => void | Promise<void>,
  ): Promise<void> {
    const now = this.deps.now();
    const { state, dirty: initialDirty } = await this.loadEffectiveState(items, now);
    let dirty = initialDirty;
    if (denied) {
      if (dirty) await this.persist(state);
      return;
    }

    const due: Array<QueueItem & { id: string; url: string }> = [];
    const queued = new Set<string>();
    for (const item of items) {
      if (!isAuthRefreshCandidate(item) || queued.has(item.id) || !claimed.has(item.id)) continue;
      const rec = state[item.id];
      if (rec) {
        if (rec.attempts.length >= AUTH_REFRESH_MAX_ATTEMPTS) continue;
        if (now - rec.lastAt < AUTH_REFRESH_COOLDOWN_MS) continue;
      }
      queued.add(item.id);
      due.push(item);
    }
    if (!due.length) {
      if (dirty) await this.persist(state);
      return;
    }

    let unsupportedNotified = false;
    try {
      for (const item of due) {
        // Revalidate before each item: an earlier item may have reported `unsupported` or the
        // caller may have flipped the capability off while this run was queued.
        if (capabilityDenied(capabilities, 'refreshCookies', unsupportedFeatures)) break;
        const incognito = item.incognito === true;
        const pageUrl = typeof item.pageUrl === 'string' ? item.pageUrl.trim() : '';
        const initiator = pageUrl || undefined;
        const url = item.url;
        const cookies = await this.deps.getCookies(url, incognito, initiator).catch(() => '');
        const rawFinal = typeof item.finalUrl === 'string' ? item.finalUrl.trim() : '';
        const finalUrl = rawFinal && rawFinal !== url && /^https?:/i.test(rawFinal) ? rawFinal : undefined;
        const finalUrlCookies = finalUrl ? await this.deps.getCookies(finalUrl, incognito, initiator).catch(() => '') : undefined;
        if (!cookies && !finalUrlCookies) continue;

        // Record the attempt before awaiting the app so worker suspension/restart still respects
        // the cooldown and max-attempt cap.
        const rec = state[item.id] ?? { attempts: [], lastAt: now };
        const attempts = rec.attempts.filter((at) => now - at < AUTH_REFRESH_ATTEMPT_WINDOW_MS);
        attempts.push(now);
        state[item.id] = { attempts, lastAt: now };
        dirty = !(await this.persist(state));

        const request: RefreshCookiesRequest = {
          type: 'refreshCookies',
          id: item.id,
          cookies,
          ...(finalUrlCookies ? { finalUrlCookies } : {}),
        };
        try {
          await this.deps.refresh(request);
          delete state[item.id];
          dirty = !(await this.persist(state));
        } catch (e) {
          const err = e as Partial<NativeError> & { message?: string };
          if (isUnsupportedError(err)) {
            if (!unsupportedNotified) {
              unsupportedNotified = true;
              if (onUnsupported) {
                try {
                  await onUnsupported();
                } catch {
                  /* ignore */
                }
              }
            }
            console.debug('[cascade] refreshCookies unsupported:', item.id);
            // Stop this run: remaining due items would just repeat the unsupported request.
            break;
          }
          console.debug('[cascade] refreshCookies failed:', item.id, err?.code ?? 'error', err?.message ?? String(e));
        }
      }
    } finally {
      if (dirty) await this.persist(state);
    }
  }
}

export const authCookieRefresher = new AuthCookieRefresher();

export function refreshExpiredCookies(
  items: QueueItem[] | undefined,
  capabilities?: string[],
  onUnsupported?: () => void | Promise<void>,
  unsupportedFeatures?: string[],
): Promise<void> {
  return authCookieRefresher.refresh(items, capabilities, onUnsupported, unsupportedFeatures);
}
