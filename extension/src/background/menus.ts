import { t } from '../shared/i18n';
/** Context menu items. Created on install/startup, handled at top level. */
import { api } from '../shared/api';
import { capabilityDenied, isUnsupportedError } from '../shared/capabilities';
import { isTransportErrorCode } from '../shared/correlator';
import { isFolderUrl } from '../shared/folders';
import type { DownloadRequest, VideoRequest } from '../shared/protocol';
import { filenameFromUrl, isExplicitTorrentHandoff, isHandoffUrl } from '../shared/rules';
import { showUnreachable } from './badge';
import { collectAndSend } from './collect';
import { actionTimeout, cookieHeaderFor, userAgent } from './context';
import { sendResolveFolder } from './folder';
import { native } from './native';
import { getState, markCapabilityUnsupported } from './state';

type Ctx = chrome.contextMenus.ContextType;

const ITEMS: Array<{ id: string; title: string; contexts: Ctx[] }> = [
  { id: 'cascade-link', title: t('downloadWithCascade'), contexts: ['link', 'image', 'video', 'audio'] as Ctx[] },
  { id: 'cascade-resolve-folder', title: t('resolveFolderWithCascade'), contexts: ['link'] as Ctx[] },
  { id: 'cascade-selection', title: t('downloadSelectionWithCascade'), contexts: ['selection'] as Ctx[] },
  { id: 'cascade-all-links', title: t('downloadAllLinksWithCascade'), contexts: ['page', 'selection'] as Ctx[] },
  { id: 'cascade-all-images', title: t('downloadAllImagesWithCascade'), contexts: ['page', 'image'] as Ctx[] },
  { id: 'cascade-all-videos', title: t('downloadAllVideosWithCascade'), contexts: ['page', 'video', 'audio'] as Ctx[] },
];

let lastFolderMenuVisible: boolean | undefined;
let menuOpSeq = 0;

export async function createMenus(): Promise<void> {
  const menus = api.contextMenus;
  if (!menus) return;
  const token = ++menuOpSeq;
  lastFolderMenuVisible = undefined;
  await menus.removeAll();
  if (token === menuOpSeq) lastFolderMenuVisible = undefined;
  for (const it of ITEMS) {
    menus.create({ id: it.id, title: it.title, contexts: it.contexts as [Ctx, ...Ctx[]] }, () => void api.runtime.lastError);
  }
}

/** Shows/hides "Resolve folder with Cascade" according to the app's capabilities. */
export async function syncFolderMenu(capabilities?: string[], unsupportedFeatures?: string[]): Promise<void> {
  const menus = api.contextMenus;
  if (!menus) return;
  const token = ++menuOpSeq;
  let caps = capabilities;
  let unsupported = unsupportedFeatures;
  if (caps === undefined || unsupported === undefined) {
    const st = await getState();
    caps ??= st.capabilities;
    unsupported ??= st.unsupportedFeatures;
  }
  // A newer menu operation superseded this call while it awaited state.
  if (token !== menuOpSeq) return;
  const visible = !capabilityDenied(caps, 'resolveFolder', unsupported);
  if (visible === lastFolderMenuVisible) return;
  let failed = false;
  const markFailed = () => {
    failed = true;
    if (token === menuOpSeq) lastFolderMenuVisible = undefined;
  };
  const markSucceeded = () => {
    if (!failed && token === menuOpSeq) lastFolderMenuVisible = visible;
  };
  try {
    const updated: unknown = menus.update('cascade-resolve-folder', { visible }, () => {
      if (api.runtime.lastError) markFailed();
      else markSucceeded();
    });
    // Chromium reports update completion through the callback + runtime.lastError; Firefox also
    // returns a Promise. Only trust the cached visibility after one of those succeeds.
    if (updated && typeof (updated as PromiseLike<unknown>).then === 'function') {
      await Promise.resolve(updated).then(markSucceeded, markFailed);
    }
  } catch {
    markFailed();
    /* menu may not exist yet or browser lacks update */
  }
}

/** Shows a short toast inside the page (the context menu has no popup of its own). */
async function showPageToast(tab: chrome.tabs.Tab | undefined, frameId: number | undefined, text: string): Promise<void> {
  const tabId = tab?.id;
  if (tabId === undefined) return;
  try {
    await api.tabs.sendMessage(tabId, { kind: 'toast', text }, { frameId: frameId ?? 0 });
  } catch {
    try {
      await api.tabs.sendMessage(tabId, { kind: 'toast', text });
    } catch {
      /* page has no content script */
    }
  }
}

export async function sendSingleLink(
  url: string,
  referrer: string | undefined,
  tab: chrome.tabs.Tab | undefined,
  source: DownloadRequest['source'],
  frameId?: number,
): Promise<void> {
  const incognito = !!tab?.incognito;
  const torrent = isExplicitTorrentHandoff(url);
  const filename = torrent ? undefined : filenameFromUrl(url);
  const msg: DownloadRequest = {
    type: 'download',
    url,
    ...(referrer ? { referrer } : {}),
    ...(tab?.url ? { pageUrl: tab.url } : {}),
    ...(filename ? { filename } : {}),
    method: 'GET',
    cookies: torrent ? '' : await cookieHeaderFor(url, incognito),
    userAgent: userAgent(),
    incognito,
    source,
  };
  try {
    const reply = await native.request(msg, { timeoutMs: actionTimeout() });
    if (reply.accepted === false) {
      const message = reply.error?.message || (torrent ? t('torrentsUnsupported') : t('somethingWentWrong'));
      await showPageToast(tab, frameId ?? 0, message);
      if (torrent && reply.error?.code === 'unsupported') {
        await markCapabilityUnsupported('torrents');
      }
    }
  } catch (e) {
    if (torrent && isUnsupportedError(e)) {
      await markCapabilityUnsupported('torrents');
      await showPageToast(tab, frameId ?? 0, t('torrentsUnsupported'));
      return;
    }
    throw e;
  }
}

/**
 * "Download with Cascade" on a video/audio element that plays a `blob:` (MSE) stream, which has
 * no URL to hand over: open the page's Cascade video menu for that element (it knows the post on
 * a feed and the streams it loaded); without the in-page button, let the app read the page.
 */
async function downloadElementVideo(info: chrome.contextMenus.OnClickData, tab: chrome.tabs.Tab | undefined): Promise<void> {
  const tabId = tab?.id;
  if (tabId === undefined) return;
  const shown = await api.tabs
    .sendMessage(tabId, { kind: 'showVideoMenu' }, { frameId: info.frameId ?? 0 })
    .then((r: { ok?: boolean } | undefined) => !!r?.ok)
    .catch(() => false);
  if (shown) return;
  const pageUrl = info.frameUrl ?? info.pageUrl ?? tab?.url;
  if (!pageUrl || !isHandoffUrl(pageUrl)) return;
  const incognito = !!tab?.incognito;
  const msg: VideoRequest = {
    type: 'video',
    pageUrl,
    title: tab?.title ?? '',
    streams: [],
    cookies: await cookieHeaderFor(pageUrl, incognito),
    userAgent: userAgent(),
    incognito,
  };
  await native.request(msg, { timeoutMs: actionTimeout() });
}

export async function handleMenuClick(info: chrome.contextMenus.OnClickData, tab: chrome.tabs.Tab | undefined): Promise<void> {
  const tabId = tab?.id;
  switch (info.menuItemId) {
    case 'cascade-link': {
      const url = info.linkUrl ?? info.srcUrl;
      const torrent = isExplicitTorrentHandoff(url);
      if (url && (torrent || isHandoffUrl(url))) {
        if (torrent) {
          const st = await getState();
          if (capabilityDenied(st.capabilities, 'torrents', st.unsupportedFeatures)) {
            await showPageToast(tab, info.frameId ?? 0, t('torrentsUnsupported'));
            break;
          }
        }
        await sendSingleLink(url, info.frameUrl ?? info.pageUrl, tab, 'contextMenu', info.frameId);
      } else if (info.mediaType === 'video' || info.mediaType === 'audio') await downloadElementVideo(info, tab);
      break;
    }
    case 'cascade-resolve-folder': {
      const url = info.linkUrl;
      if (!url || !isFolderUrl(url)) {
        await showPageToast(tab, info.frameId, t('folderUnsupported'));
        break;
      }
      const st = await getState();
      if (capabilityDenied(st.capabilities, 'resolveFolder', st.unsupportedFeatures)) {
        await showPageToast(tab, info.frameId, t('folderUnsupported'));
        break;
      }
      try {
        const reply = await sendResolveFolder(url, tab);
        if (!reply.accepted) {
          await showPageToast(tab, info.frameId, reply.message || t('folderUnsupported'));
        }
      } catch (e) {
        if (isUnsupportedError(e)) {
          await markCapabilityUnsupported('resolveFolder');
          void syncFolderMenu();
          await showPageToast(tab, info.frameId, t('folderUnsupported'));
          break;
        }
        throw e;
      }
      break;
    }
    case 'cascade-selection':
      if (tabId !== undefined) await collectAndSend(tabId, 'selection', info.frameId);
      break;
    case 'cascade-all-links':
      if (tabId !== undefined) await collectAndSend(tabId, 'links');
      break;
    case 'cascade-all-images':
      if (tabId !== undefined) await collectAndSend(tabId, 'images');
      break;
    case 'cascade-all-videos':
      if (tabId !== undefined) await collectAndSend(tabId, 'videos');
      break;
  }
}

export function initMenus(): void {
  api.contextMenus?.onClicked.addListener((info, tab) => {
    void (async () => {
      try {
        await handleMenuClick(info, tab);
      } catch (e) {
        const err = e as Error & { code?: string };
        console.warn('[cascade] context menu action failed', err);
        // App-level refusals (unsupported, not_found, …) mean the app is reachable: never leave a
        // stuck `!` badge. Only transport/host failures mark the badge unreachable.
        if (isTransportErrorCode(err.code)) showUnreachable(true, err.message || t('badgeUnreachable'));
      }
    })();
  });
}
