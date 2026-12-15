import { api } from '../shared/api';
import { normalizeUnsupportedFeatures } from '../shared/capabilities';
import type { NativeError } from '../shared/correlator';
import type { ConnectionInfo } from '../shared/messages';
import type { CaptureSettings } from '../shared/protocol';
import { STATE_KEY, type StoredState, defaultState, normalizeSettings, normalizeState } from '../shared/settings';
import { normalizeTheme, themesEqual } from '../shared/theme';

let cached: StoredState | null = null;
let loading: Promise<StoredState> | null = null;

/** Loads the persisted state (cached in memory for the life of the worker). */
export function getState(): Promise<StoredState> {
  if (cached) return Promise.resolve(cached);
  loading ??= api.storage.local
    .get(STATE_KEY)
    .then((r) => (cached = normalizeState(r[STATE_KEY])))
    .catch(() => (cached = defaultState()))
    .finally(() => {
      loading = null;
    });
  return loading;
}

/** Synchronous view (may be null right after a worker start). */
export function peekState(): StoredState | null {
  return cached;
}

export async function updateState(patch: Partial<StoredState>): Promise<StoredState> {
  const cur = await getState();
  const next = { ...cur, ...patch } as Record<string, unknown>;
  for (const key of Object.keys(patch)) {
    if ((patch as Record<string, unknown>)[key] === undefined) delete next[key];
  }
  cached = next as unknown as StoredState;
  await api.storage.local.set({ [STATE_KEY]: cached });
  return cached;
}

function sameStringList(a: string[] | undefined, b: string[] | undefined): boolean {
  if (a === b) return true;
  if (!a || !b || a.length !== b.length) return false;
  for (let i = 0; i < a.length; i++) if (a[i] !== b[i]) return false;
  return true;
}

function sameSettings(a: CaptureSettings, b: CaptureSettings): boolean {
  return (
    a.captureEnabled === b.captureEnabled &&
    a.minSize === b.minSize &&
    a.bypassKey === b.bypassKey &&
    a.showVideoButton === b.showVideoButton &&
    a.videoButtonStyle === b.videoButtonStyle &&
    sameStringList(a.extensions, b.extensions) &&
    sameStringList(a.mimeTypes, b.mimeTypes) &&
    sameStringList(a.excludedSites, b.excludedSites) &&
    sameStringList(a.videoSites, b.videoSites)
  );
}

/** Settings from the app's hello reply; ignored while the user has local overrides. */
export async function applyAppSettings(
  partial: Partial<CaptureSettings> | undefined,
  appVersion?: string,
  force = false,
  rawTheme?: unknown,
  capabilities?: string[],
): Promise<void> {
  const cur = await getState();
  const patch: Partial<StoredState> = {};
  if (appVersion && cur.appVersion !== appVersion) patch.appVersion = appVersion;
  // An explicit capability list (even []) is authoritative; absent means an older/legacy app,
  // so keep the persisted unknown/previous state instead of replacing it with an empty denial.
  if (capabilities !== undefined) {
    if (!sameStringList(cur.capabilities, capabilities)) patch.capabilities = capabilities;
    // An explicit list that advertises a feature again supersedes an older degradation marker.
    const unsupported = normalizeUnsupportedFeatures(cur.unsupportedFeatures);
    if (unsupported) {
      const remaining = unsupported.filter((f) => !capabilities.includes(f));
      if (remaining.length !== unsupported.length) patch.unsupportedFeatures = remaining.length ? remaining : undefined;
    }
  }
  if (partial && (cur.settingsSource === 'app' || force)) {
    const settings = normalizeSettings(partial);
    if (cur.settingsSource !== 'app' || !sameSettings(cur.settings, settings)) {
      patch.settings = settings;
      patch.settingsSource = 'app';
    }
  }
  const theme = normalizeTheme(rawTheme);
  if (theme && !themesEqual(cur.theme, theme)) patch.theme = theme;
  if (!Object.keys(patch).length) return;
  await updateState(patch);
}

/**
 * Remembers that the app answered `unsupported` for a feature. The degradation is recorded
 * separately from the app's explicit capability list so a legacy/unknown app keeps `capabilities`
 * undefined (allowing unrelated features such as queue/control to keep working). For an explicit
 * capability list we also remove the feature from that list.
 */
export async function markCapabilityUnsupported(capability: string): Promise<StoredState> {
  const cur = await getState();
  const patch: Partial<StoredState> = {};
  const unsupported = normalizeUnsupportedFeatures(cur.unsupportedFeatures) ?? [];
  if (!unsupported.includes(capability)) patch.unsupportedFeatures = [...unsupported, capability];
  if (Array.isArray(cur.capabilities) && cur.capabilities.includes(capability)) {
    patch.capabilities = cur.capabilities.filter((c) => c !== capability);
  }
  if (!Object.keys(patch).length) return cur;
  return updateState(patch);
}

/** Updates only the live theme palette when any native reply carries one. */
export async function applyAppTheme(rawTheme: unknown): Promise<void> {
  const theme = normalizeTheme(rawTheme);
  if (!theme) return;
  const cur = await getState();
  if (!themesEqual(cur.theme, theme)) await updateState({ theme });
}

// Keep the cache coherent when Options/another context writes storage.
api.storage.onChanged.addListener((changes, area) => {
  if (area === 'local' && changes[STATE_KEY]) cached = normalizeState(changes[STATE_KEY].newValue);
});

// ---- connection indicator ---------------------------------------------------

const connection: ConnectionInfo = { state: 'unknown' };
const connectionListeners: Array<(c: ConnectionInfo) => void> = [];

export function getConnection(): ConnectionInfo {
  return { ...connection };
}

export function onConnectionChange(l: (c: ConnectionInfo) => void): void {
  connectionListeners.push(l);
}

export function markConnected(appVersion?: string): void {
  const changed = connection.state !== 'connected';
  connection.state = 'connected';
  if (appVersion) connection.appVersion = appVersion;
  delete connection.error;
  delete connection.errorCode;
  connection.checkedAt = Date.now();
  if (changed) connectionListeners.forEach((l) => l(getConnection()));
}

/** Records a failed exchange. Only transport/app-availability errors change the state. */
export function markFailure(err: NativeError): void {
  let state: ConnectionInfo['state'];
  switch (err.code) {
    case 'host_missing':
    case 'host_forbidden':
      state = 'host_missing';
      break;
    case 'app_not_running':
    case 'app_unreachable':
    case 'timeout':
    case 'host_exited':
    case 'disconnected':
    case 'unauthorized':
      state = 'app_down';
      break;
    default:
      return; // an app-level error means the app is reachable
  }
  const changed = connection.state !== state;
  connection.state = state;
  connection.error = err.message;
  connection.errorCode = err.code;
  connection.checkedAt = Date.now();
  if (changed) connectionListeners.forEach((l) => l(getConnection()));
}
