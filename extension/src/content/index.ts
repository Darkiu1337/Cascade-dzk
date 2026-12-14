/** Content script (all frames, document_start): bypass modifier + video button. */
import { api, isContextValid } from '../shared/api';
import { isExcluded } from '../shared/rules';
import { STATE_KEY, normalizeState } from '../shared/settings';
import { initBypass, setBypassKey } from './bypass';
import { VideoButton } from './video-button';

declare global {
  interface Window {
    __cascadeContentLoaded?: boolean;
  }
}

let toastTimer: ReturnType<typeof setTimeout> | undefined;
/** Small transient message for background actions (e.g. context menu on an unsupported folder link). */
function showPageToast(message: string): void {
  let el = document.getElementById('cascade-page-toast') as HTMLDivElement | null;
  if (!el) {
    el = document.createElement('div');
    el.id = 'cascade-page-toast';
    el.setAttribute('role', 'status');
    el.style.cssText =
      'position:fixed;left:50%;top:16px;transform:translateX(-50%);z-index:2147483647;padding:8px 12px;' +
      'border-radius:8px;background:rgba(20,22,28,.94);color:#fff;font:13px/1.35 system-ui,sans-serif;' +
      'box-shadow:0 4px 16px rgba(0,0,0,.35);pointer-events:none;max-width:80vw;text-align:center;' +
      'transition:opacity .2s ease;opacity:1;';
    (document.documentElement ?? document.body ?? document).append(el);
  }
  el.textContent = message;
  el.style.opacity = '1';
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => {
    el?.remove();
  }, 2400);
}

if (!window.__cascadeContentLoaded && isContextValid()) {
  window.__cascadeContentLoaded = true;
  initBypass();
  const button = new VideoButton();

  const apply = (raw: unknown) => {
    if (!isContextValid()) {
      button.setEnabled(false);
      return;
    }
    const st = normalizeState(raw);
    setBypassKey(st.settings.bypassKey);
    button.setVideoSites(st.settings.videoSites);
    button.setStyle(st.settings.videoButtonStyle);
    button.setTheme(st.theme);
    const enable = () => {
      if (!isContextValid()) return;
      button.setEnabled(st.settings.showVideoButton && !isExcluded([location.href], st.settings.excludedSites));
    };
    if (document.documentElement) enable();
    else document.addEventListener('DOMContentLoaded', enable, { once: true });
  };

  try {
    api.storage.local
      .get(STATE_KEY)
      .then((r) => apply(r[STATE_KEY]))
      .catch(() => apply(undefined));
    api.storage.onChanged.addListener((changes, area) => {
      if (area === 'local' && changes[STATE_KEY]) apply(changes[STATE_KEY].newValue);
    });
    // Context menu "Download with Cascade" on a video that has no downloadable URL (blob:).
    api.runtime.onMessage.addListener((msg: { kind?: string; text?: string } | undefined, _sender, sendResponse) => {
      if (msg?.kind === 'toast' && typeof msg.text === 'string') {
        showPageToast(msg.text);
        sendResponse({ ok: true });
        return false;
      }
      if (msg?.kind !== 'showVideoMenu') return false;
      sendResponse({ ok: button.openForContextMenu() });
      return false;
    });
  } catch {
    button.setEnabled(false);
  }
}
