/**
 * Background entry (Chromium service worker / Firefox event page).
 * All listeners are registered synchronously at top level.
 */
import { IS_FIREFOX, api } from '../shared/api';
import { capabilityDenied, isUnsupportedError, normalizeCapabilities } from '../shared/capabilities';
import type { NativeError } from '../shared/correlator';
import type {
  ActionResult,
  DiagnosticsResult,
  InternalMessage,
  PopupState,
  QueueResult,
  ResolveFolderResult,
} from '../shared/messages';
import { streamRowCount, visibleMedia } from '../shared/media';
import { PROTOCOL_VERSION } from '../shared/protocol';
import { normalizeSettings } from '../shared/settings';
import { handleAddLink } from './add-link';
import { reflectConnection, setActiveCount, setTabCount, showUnreachable } from './badge';
import { bypass, initChromiumCapture, initFirefoxCapture, lastCapture } from './capture';
import { collectAndSend } from './collect';
import { EXTENSION_VERSION, actionTimeout, detectBrowser, tabInfo, userAgent } from './context';
import { refreshExpiredCookies } from './cookie-refresh';
import { sendResolveFolder } from './folder';
import { createMenus, handleMenuClick, initMenus, sendSingleLink, syncFolderMenu } from './menus';
import { native } from './native';
import { initRequestTracking } from './requests';
import { clearTab, getTabMedia, initSniffer, onTabMediaChanged } from './sniffer';
import { applyAppSettings, applyAppTheme, getConnection, getState, markCapabilityUnsupported, markConnected, markFailure, onConnectionChange, updateState } from './state';
import { isAllowedSender } from './sender';
import { downloadMedia, sendVideo, videoOptions } from './video';

export { isAllowedSender };

// ---- wiring -------------------------------------------------------------------

native.onResult((ok, err, reply) => {
  if (ok) {
    const app = reply?.app as { version?: string } | undefined;
    markConnected(app?.version);
    // A successful app exchange clears any previous action/capture/menu `!` badge, even when the
    // connection was already reported connected.
    showUnreachable(false);
    if (reply?.theme) void applyAppTheme(reply.theme);
  } else if (err) {
    markFailure(err);
  }
});
onConnectionChange(reflectConnection);

initRequestTracking();
initSniffer();
// An open popup follows the page: streams arriving while it's open, a navigation clearing the list.
onTabMediaChanged((tabId) => {
  api.runtime.sendMessage({ kind: 'mediaChanged', tabId }).catch(() => {});
});
if (IS_FIREFOX) initFirefoxCapture();
else initChromiumCapture();
initMenus();

// ---- hello / watchdog -----------------------------------------------------------

let installTypeOnce: Promise<string | undefined> | undefined;
/** `management.getSelf()` needs no permission (Chromium and Firefox). */
function installType(): Promise<string | undefined> {
  installTypeOnce ??= Promise.resolve()
    .then(() => api.management?.getSelf?.())
    .then((self) => self?.installType, () => undefined);
  return installTypeOnce;
}

async function hello(noLaunch = true, forceSettings = false): Promise<void> {
  const kind = await installType();
  const reply = await native.request(
    { type: 'hello', protocol: PROTOCOL_VERSION, version: EXTENSION_VERSION, browser: detectBrowser(), userAgent: userAgent(), ...(kind ? { installType: kind } : {}) },
    { noLaunch, timeoutMs: noLaunch ? 4000 : 12000 },
  );
  await applyAppSettings(
    reply.settings,
    reply.app?.version,
    forceSettings,
    (reply as { theme?: unknown }).theme,
    normalizeCapabilities(reply.capabilities),
  );
  void syncFolderMenu();
  // After worker restart/reconnect fetch the queue promptly so the active-count badge is not
  // blank until the one-minute watchdog alarm.
  if (getConnection().state === 'connected') void pollQueueForBadge();
}

let helloQuietRun: Promise<void> | null = null;

function helloQuietly(): Promise<void> {
  if (helloQuietRun) return helloQuietRun;
  const run = (async () => {
    try {
      await hello();
    } catch (e) {
      const err = e as NativeError;
      console.debug('[cascade] hello failed:', err.code, err.message);
    }
  })().finally(() => {
    if (helloQuietRun === run) helloQuietRun = null;
  });
  helloQuietRun = run;
  return run;
}

api.runtime.onInstalled.addListener(() => {
  void createMenus().then(() => syncFolderMenu());
  void helloQuietly();
});
api.runtime.onStartup.addListener(() => {
  void createMenus().then(() => syncFolderMenu());
  void helloQuietly();
});
api.alarms?.create('cascade-watchdog', { periodInMinutes: 1 });
api.alarms?.onAlarm.addListener((a) => {
  if (a.name === 'cascade-watchdog') void watchdogTick();
});
// Worker (re)start: open the port right away so the first capture is warm.
void helloQuietly();

// ---- queue polling / auth-expired cookies -----------------------------------------

let queueBadgePoll: Promise<void> | null = null;

async function runQueueBadgePoll(): Promise<void> {
  try {
    if (getConnection().state !== 'connected') return;
    const st = await getState();
    if (capabilityDenied(st.capabilities, 'queue', st.unsupportedFeatures)) {
      setActiveCount(0);
      return;
    }
    const reply = await native.request({ type: 'queue' }, { noLaunch: true, timeoutMs: 2500 });
    const queue = reply?.queue;
    if (!queue) {
      setActiveCount(0);
      return;
    }
    setActiveCount(typeof queue.active === 'number' ? queue.active : 0);
    await refreshExpiredCookies(queue.items, st.capabilities, async () => { await markCapabilityUnsupported('refreshCookies'); }, st.unsupportedFeatures);
  } catch (e) {
    const err = e as NativeError;
    if (isUnsupportedError(err)) {
      await markCapabilityUnsupported('queue');
      void syncFolderMenu();
    }
    setActiveCount(0);
    console.debug('[cascade] queue poll failed:', err?.code ?? 'error', err?.message ?? String(e));
  }
}

/** Lightweight watchdog poll: active count badge + auth-expired cookie refresh. */
function pollQueueForBadge(): Promise<void> {
  if (queueBadgePoll) return queueBadgePoll;
  const poll = runQueueBadgePoll().finally(() => {
    if (queueBadgePoll === poll) queueBadgePoll = null;
  });
  queueBadgePoll = poll;
  return poll;
}

async function watchdogTick(): Promise<void> {
  await helloQuietly();
  await pollQueueForBadge();
}

// ---- internal messages ------------------------------------------------------------

async function handle(msg: InternalMessage, sender: chrome.runtime.MessageSender): Promise<unknown> {
  switch (msg.kind) {
    case 'bypass':
      bypass.record(msg.url, Date.now());
      return { ok: true };
    case 'videoOptions':
      return videoOptions(msg, sender.tab);
    case 'videoDownload':
      await sendVideo(msg.pageUrl, msg.title, msg.option, sender.tab);
      return { ok: true } satisfies ActionResult;
    case 'popupState': {
      const [state, media, tab] = await Promise.all([getState(), getTabMedia(msg.tabId), tabInfo(msg.tabId)]);
      const visible = visibleMedia(media);
      setTabCount(msg.tabId, streamRowCount(media));
      return { connection: getConnection(), media: visible, state, ...(tab?.url ? { tabUrl: tab.url } : {}) } satisfies PopupState;
    }
    case 'refreshStatus':
      native.resetBackoff();
      try {
        const r = await native.request({ type: 'status' }, { noLaunch: true, timeoutMs: 2500 });
        markConnected(r.app?.version);
        // Also refresh settings in the background.
        void helloQuietly();
      } catch {
        /* state already updated by onResult */
      }
      return getConnection();
    case 'downloadMedia':
      await downloadMedia(msg.tabId, msg.key);
      return { ok: true } satisfies ActionResult;
    case 'clearMedia':
      clearTab(msg.tabId);
      return { ok: true } satisfies ActionResult;
    case 'collect': {
      const count = await collectAndSend(msg.tabId, msg.mode, msg.frameId);
      return { ok: true, count } satisfies ActionResult;
    }
    case 'setPaused':
      await updateState({ paused: msg.paused });
      return { ok: true };
    case 'openApp':
      await native.request({ type: 'open', page: msg.page ?? 'main' }, { timeoutMs: 12000 });
      return { ok: true };
    case 'syncSettings':
      await hello(false, true);
      return { ok: true, state: await getState() };
    case 'saveSettings':
      await updateState({ settings: normalizeSettings(msg.settings), settingsSource: 'local' });
      return { ok: true, state: await getState() };
    case 'queue': {
      const st = await getState();
      if (capabilityDenied(st.capabilities, 'queue', st.unsupportedFeatures)) {
        setActiveCount(0);
        return { ok: false, error: 'queue unsupported', code: 'unsupported' } satisfies QueueResult;
      }
      try {
        const reply = await native.request({ type: 'queue' }, { noLaunch: true, timeoutMs: 2000 });
        if (!reply?.queue) {
          setActiveCount(0);
          return { ok: false, error: 'empty queue reply', code: 'invalid_reply' } satisfies QueueResult;
        }
        setActiveCount(typeof reply.queue.active === 'number' ? reply.queue.active : 0);
        void refreshExpiredCookies(reply.queue.items, st.capabilities, async () => { await markCapabilityUnsupported('refreshCookies'); }, st.unsupportedFeatures);
        return { ok: true, queue: reply.queue } satisfies QueueResult;
      } catch (e) {
        const err = e as NativeError;
        if (isUnsupportedError(err)) {
          await markCapabilityUnsupported('queue');
          void syncFolderMenu();
        }
        setActiveCount(0);
        return { ok: false, error: err?.message ?? 'queue failed', code: err?.code ?? 'error' } satisfies QueueResult;
      }
    }
    case 'control': {
      const st = await getState();
      if (capabilityDenied(st.capabilities, 'control', st.unsupportedFeatures)) {
        return { ok: false, error: 'control unsupported', code: 'unsupported' } satisfies ActionResult;
      }
      try {
        await native.request({ type: 'control', action: msg.action, downloadId: msg.id }, { timeoutMs: actionTimeout() });
        return { ok: true } satisfies ActionResult;
      } catch (e) {
        const err = e as NativeError;
        if (isUnsupportedError(err)) {
          await markCapabilityUnsupported('control');
          void syncFolderMenu();
          return { ok: false, error: 'control unsupported', code: 'unsupported' } satisfies ActionResult;
        }
        throw err;
      }
    }
    case 'addLink':
      return handleAddLink(msg.url, msg.tabId);
    case 'resolveFolder': {
      const st = await getState();
      if (capabilityDenied(st.capabilities, 'resolveFolder', st.unsupportedFeatures)) {
        return { ok: false, error: 'resolveFolder unsupported', code: 'unsupported' } satisfies ResolveFolderResult;
      }
      const tab = msg.tabId !== undefined ? await tabInfo(msg.tabId) : undefined;
      const url = msg.url || tab?.url;
      if (!url) return { ok: false, error: 'missing URL' } satisfies ResolveFolderResult;
      try {
        const reply = await sendResolveFolder(url, tab);
        return {
          ok: true,
          accepted: reply.accepted === true,
          ...(reply.message ? { message: reply.message } : {}),
        } satisfies ResolveFolderResult;
      } catch (e) {
        const err = e as NativeError;
        if (isUnsupportedError(err)) {
          await markCapabilityUnsupported('resolveFolder');
          void syncFolderMenu();
          return { ok: false, error: 'resolveFolder unsupported', code: 'unsupported' } satisfies ResolveFolderResult;
        }
        throw err;
      }
    }
    case 'diagnostics': {
      const st = await getState();
      if (capabilityDenied(st.capabilities, 'diagnostics', st.unsupportedFeatures)) {
        return {
          ok: false,
          error: 'diagnostics unsupported',
          code: 'unsupported',
          connection: getConnection(),
        } satisfies DiagnosticsResult;
      }
      try {
        const reply = await native.request({ type: 'diagnostics' }, { noLaunch: true, timeoutMs: 2500 });
        return { ok: true, diagnostics: reply, connection: getConnection() } satisfies DiagnosticsResult;
      } catch (e) {
        const err = e as NativeError;
        if (isUnsupportedError(err)) {
          await markCapabilityUnsupported('diagnostics');
          void syncFolderMenu();
        }
        return {
          ok: false,
          error: err?.message ?? 'diagnostics failed',
          code: err?.code ?? 'error',
          connection: getConnection(),
        } satisfies DiagnosticsResult;
      }
    }
    default:
      return { ok: false, error: 'unknown message' };
  }
}

api.runtime.onMessage.addListener((msg: InternalMessage, sender, sendResponse) => {
  if (!msg || typeof msg !== 'object' || !('kind' in msg)) return false;
  // Our own broadcast to the popup (Firefox delivers it to the background page too).
  if ((msg as { kind?: string }).kind === 'mediaChanged') return false;
  if (!isAllowedSender(msg.kind, sender, api.runtime.id, api.runtime.getURL(''))) {
    sendResponse({ ok: false, error: 'unauthorized sender' } satisfies ActionResult);
    return false;
  }
  handle(msg, sender).then(
    (r) => sendResponse(r),
    (e: Error & { code?: string }) => sendResponse({ ok: false, error: e.message, code: e.code } satisfies ActionResult & { code?: string }),
  );
  return true;
});

// ---- debugging / e2e hooks (service worker global) ------------------------------------
Object.assign(globalThis, {
  __cascade: {
    native,
    lastCapture,
    bypass,
    getConnection,
    getTabMedia,
    collectAndSend,
    sendSingleLink,
    handleMenuClick,
    hello,
    actionTimeout,
  },
});
