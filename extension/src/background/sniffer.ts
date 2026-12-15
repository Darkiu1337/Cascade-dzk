/**
 * Media sniffing: observes responses (non-blocking `webRequest`) and keeps a
 * per-tab list of media (HLS/DASH manifests, progressive video/audio) in
 * `storage.session` so it survives service-worker restarts. Cleared when the
 * tab navigates, also when a single-page app moves to another view (#230).
 */
import { api } from '../shared/api';
import { type MediaItem, addMedia, classifyMedia, isIgnoredMediaUrl, mediaKey, mediaName, qualityFromUrl, streamRowCount, totalSize } from '../shared/media';
import { setTabCount } from './badge';
import { requestById } from './requests';

const SNIFF_TYPES = ['media', 'xmlhttprequest', 'other', 'object', 'main_frame', 'sub_frame'] as chrome.webRequest.ResourceType[];

const tabs = new Map<number, MediaItem[]>();
const loaded = new Map<number, Promise<MediaItem[]>>();
const persistTimers = new Map<number, ReturnType<typeof setTimeout>>();
const session = (api.storage as typeof api.storage & { session?: chrome.storage.StorageArea }).session;

const keyFor = (tabId: number) => `media:${tabId}`;

/** Bumped when a tab's list is cleared or the tab is removed, invalidating in-flight async work. */
const generations = new Map<number, number>();
const generationOf = (tabId: number) => generations.get(tabId) ?? 0;
const bumpGeneration = (tabId: number): void => {
  generations.set(tabId, generationOf(tabId) + 1);
};

/** The page each tab shows (without its #fragment), to tell a single-page app's new view from a scroll. */
const pages = new Map<number, string>();
const pageOf = (url: string) => url.split('#')[0]!;

type TabMediaListener = (tabId: number) => void;
const listeners = new Set<TabMediaListener>();

/** Called when a tab's list changes (a stream arrives, a navigation clears it): an open popup follows the page. */
export function onTabMediaChanged(cb: TabMediaListener): void {
  listeners.add(cb);
}

function notify(tabId: number): void {
  for (const cb of listeners) {
    try {
      cb(tabId);
    } catch {
      // The badge and the other listeners still run.
    }
  }
}

/** The tab's media list (loads from session storage after a worker restart). */
export function getTabMedia(tabId: number): Promise<MediaItem[]> {
  const mem = tabs.get(tabId);
  if (mem) return Promise.resolve(mem);
  let p = loaded.get(tabId);
  if (!p) {
    const generation = generationOf(tabId);
    let load: Promise<MediaItem[]>;
    load = (session ? session.get(keyFor(tabId)) : Promise.resolve({} as Record<string, unknown>))
      .then((r) => {
        // A clear/navigation or tab removal while the session read was pending wins over the
        // stale snapshot: never resurrect old media.
        if (generationOf(tabId) !== generation) return tabs.get(tabId) ?? [];
        const list = (r[keyFor(tabId)] as MediaItem[] | undefined) ?? [];
        // Items sniffed while loading take precedence.
        const cur = tabs.get(tabId);
        const merged = cur ? cur.reduce((acc, m) => addMedia(acc, m).list, list) : list;
        tabs.set(tabId, merged);
        return merged;
      })
      .catch(() => tabs.get(tabId) ?? [])
      .finally(() => {
        if (loaded.get(tabId) === load) loaded.delete(tabId);
      });
    p = load;
    loaded.set(tabId, load);
  }
  return p;
}

function persist(tabId: number): void {
  clearTimeout(persistTimers.get(tabId));
  persistTimers.set(
    tabId,
    setTimeout(() => {
      persistTimers.delete(tabId);
      const list = tabs.get(tabId) ?? [];
      if (!session) return;
      (list.length ? session.set({ [keyFor(tabId)]: list }) : session.remove(keyFor(tabId))).catch(() => {});
    }, 250),
  );
}

export function clearTab(tabId: number, keepUrl?: string): void {
  bumpGeneration(tabId);
  loaded.delete(tabId);
  const cur = tabs.get(tabId) ?? [];
  const kept = keepUrl ? cur.filter((m) => m.url === keepUrl) : [];
  tabs.set(tabId, kept);
  persist(tabId);
  setTabCount(tabId, streamRowCount(kept));
  if (cur.length !== kept.length) notify(tabId);
}

async function record(tabId: number, item: MediaItem): Promise<void> {
  const generation = generationOf(tabId);
  await getTabMedia(tabId);
  // A clear/navigation or tab removal during the await invalidates this response.
  if (generationOf(tabId) !== generation) return;
  // Re-read after the await: several responses in the same tick must not overwrite each other.
  const cur = tabs.get(tabId) ?? [];
  const { list, changed } = addMedia(cur, item);
  if (!changed) return;
  tabs.set(tabId, list);
  persist(tabId);
  setTabCount(tabId, streamRowCount(list));
  // HLS segments never show in the popup: only what does is worth a refresh.
  if (item.kind !== 'segment') notify(tabId);
}

function headerNameEquals(name: string, lower: string): boolean {
  if (name.length !== lower.length) return false;
  for (let i = 0; i < name.length; i++) {
    let c = name.charCodeAt(i);
    if (c >= 65 && c <= 90) c += 32;
    if (c !== lower.charCodeAt(i)) return false;
  }
  return true;
}

function header(headers: chrome.webRequest.HttpHeader[] | undefined, name: string): string | undefined {
  return headers?.find((h) => headerNameEquals(h.name, name))?.value;
}

export function initSniffer(): void {
  api.webRequest.onHeadersReceived.addListener(
    (d) => {
      if (d.tabId < 0 || d.statusCode < 200 || d.statusCode >= 300) return;
      if (isIgnoredMediaUrl(d.url)) return;
      const contentType = header(d.responseHeaders, 'content-type');
      const cls = classifyMedia({ url: d.url, contentType, resourceType: d.type });
      if (!cls) return;
      // A top-level HTML-ish navigation is never media; a direct .mp4 navigation is.
      const size = totalSize(d.statusCode, header(d.responseHeaders, 'content-length'), header(d.responseHeaders, 'content-range'));
      const req = requestById(d.requestId);
      const headers: Record<string, string> = {};
      if (req?.referer) headers.Referer = req.referer;
      if (req?.origin) headers.Origin = req.origin;
      const quality = qualityFromUrl(d.url);
      const item: MediaItem = {
        key: mediaKey(d.url),
        url: d.url,
        kind: cls.kind,
        streamKind: cls.streamKind,
        name: mediaName(d.url, cls.kind),
        ts: Date.now(),
        ...(contentType ? { mime: contentType.split(';')[0]!.trim() } : {}),
        ...(size !== undefined && cls.kind !== 'hls' && cls.kind !== 'dash' ? { size } : {}),
        ...(quality ? { quality } : {}),
        ...(Object.keys(headers).length ? { headers } : {}),
        ...((d as { documentUrl?: string }).documentUrl || (d as { initiator?: string }).initiator
          ? { frameUrl: (d as { documentUrl?: string }).documentUrl ?? (d as { initiator?: string }).initiator! }
          : {}),
      };
      void record(d.tabId, item);
    },
    { urls: ['<all_urls>'], types: SNIFF_TYPES },
    ['responseHeaders'],
  );

  // New document in the tab → forget the previous page's media.
  api.webNavigation?.onCommitted.addListener((d) => {
    if (d.frameId !== 0) return;
    pages.set(d.tabId, pageOf(d.url));
    clearTab(d.tabId, d.url);
  });
  // A single-page app shows another view without loading a page (Dragonchan12, #230): the list
  // belongs to the view. Only a new address counts, a #fragment change doesn't; nor does the first
  // change after a worker restart, when the previous address isn't known.
  api.webNavigation?.onHistoryStateUpdated?.addListener((d) => {
    if (d.frameId !== 0) return;
    const page = pageOf(d.url);
    const before = pages.get(d.tabId);
    pages.set(d.tabId, page);
    if (before !== undefined && before !== page) clearTab(d.tabId, d.url);
  });
  api.tabs.onRemoved.addListener((tabId) => {
    bumpGeneration(tabId);
    tabs.delete(tabId);
    pages.delete(tabId);
    loaded.delete(tabId);
    const timer = persistTimers.get(tabId);
    if (timer !== undefined) {
      clearTimeout(timer);
      persistTimers.delete(tabId);
    }
    session?.remove(keyFor(tabId)).catch(() => {});
  });
}
