/**
 * Short-lived map of recent requests and the headers the browser sent
 * (`webRequest.onSendHeaders` with `extraHeaders` in Chromium so Cookie and
 * Referer are visible). The downloads API exposes no request headers, so
 * capture and media sniffing look requests up here.
 */
import { IS_FIREFOX, api } from '../shared/api';

export interface RequestInfo {
  requestId: string;
  url: string;
  /** First URL of a redirect chain. */
  originalUrl?: string;
  method: string;
  tabId: number;
  frameId: number;
  type: string;
  referer?: string;
  origin?: string;
  cookie?: string;
  ts: number;
}

const TTL_MS = 60_000;
const MAX_BY_URL = 400;

const byId = new Map<string, RequestInfo>();
const byUrl = new Map<string, RequestInfo>();

export const TRACKED_TYPES = ['main_frame', 'sub_frame', 'media', 'xmlhttprequest', 'other', 'object'] as chrome.webRequest.ResourceType[];

function remember(info: RequestInfo): void {
  byUrl.delete(info.url);
  byUrl.set(info.url, info);
  if (byUrl.size > MAX_BY_URL) {
    const cutoff = Date.now() - TTL_MS;
    for (const [k, v] of byUrl) {
      if (byUrl.size <= MAX_BY_URL * 0.75 && v.ts >= cutoff) break;
      byUrl.delete(k);
    }
  }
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

function pickHeaders(headers: chrome.webRequest.HttpHeader[] | undefined): {
  referer?: string;
  origin?: string;
  cookie?: string;
} {
  const out: { referer?: string; origin?: string; cookie?: string } = {};
  for (const h of headers ?? []) {
    if (h.value === undefined) continue;
    if (out.referer === undefined && headerNameEquals(h.name, 'referer')) out.referer = h.value;
    else if (out.origin === undefined && headerNameEquals(h.name, 'origin')) out.origin = h.value;
    else if (out.cookie === undefined && headerNameEquals(h.name, 'cookie')) out.cookie = h.value;
  }
  return out;
}

const DONE_KEEP_MS = 5000;
const doneQueue: Array<{ id: string; at: number }> = [];
let doneTimer: ReturnType<typeof setTimeout> | undefined;

function sweepDone(): void {
  doneTimer = undefined;
  const now = Date.now();
  let i = 0;
  while (i < doneQueue.length && now - doneQueue[i]!.at >= DONE_KEEP_MS) {
    byId.delete(doneQueue[i]!.id);
    i++;
  }
  if (i > 0) doneQueue.splice(0, i);
  if (doneQueue.length) {
    const wait = Math.max(0, DONE_KEEP_MS - (now - doneQueue[0]!.at));
    doneTimer = setTimeout(sweepDone, wait);
  }
}

function markDone(requestId: string): void {
  // Keep briefly: onDeterminingFilename can fire after onCompleted for tiny files.
  doneQueue.push({ id: requestId, at: Date.now() });
  if (doneTimer === undefined) doneTimer = setTimeout(sweepDone, DONE_KEEP_MS);
}

export function initRequestTracking(): void {
  const filter: chrome.webRequest.RequestFilter = { urls: ['<all_urls>'], types: TRACKED_TYPES };
  const spec: string[] = ['requestHeaders'];
  const extra = (api.webRequest as unknown as { OnSendHeadersOptions?: { EXTRA_HEADERS?: string } }).OnSendHeadersOptions?.EXTRA_HEADERS;
  if (!IS_FIREFOX && extra) spec.push(extra);

  api.webRequest.onSendHeaders.addListener(
    (d) => {
      const prev = byId.get(d.requestId);
      const picked = pickHeaders(d.requestHeaders);
      const info: RequestInfo = {
        requestId: d.requestId,
        url: d.url,
        method: d.method,
        tabId: d.tabId,
        frameId: d.frameId,
        type: d.type,
        referer: picked.referer,
        origin: picked.origin,
        cookie: picked.cookie,
        ts: Date.now(),
        ...(prev ? { originalUrl: prev.originalUrl ?? prev.url } : {}),
      };
      byId.set(d.requestId, info);
      remember(info);
    },
    filter,
    spec as chrome.webRequest.OnSendHeadersOptions[],
  );

  const done = (d: { requestId: string }) => markDone(d.requestId);
  api.webRequest.onCompleted.addListener(done, filter);
  api.webRequest.onErrorOccurred.addListener(done, filter);
}

export function requestById(id: string): RequestInfo | undefined {
  return byId.get(id);
}

/** Most recent request for `url` within the TTL. */
export function requestByUrl(url: string | undefined): RequestInfo | undefined {
  if (!url) return undefined;
  const r = byUrl.get(url);
  return r && Date.now() - r.ts <= TTL_MS ? r : undefined;
}
