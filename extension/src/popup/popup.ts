import { isSupportedAddLinkUrl } from '../shared/add-link';
import { setDocumentLanguage, t } from '../shared/i18n';
import { api, sendInternal } from '../shared/api';
import { capabilityAllowed, capabilityDenied, markCapabilityDenied } from '../shared/capabilities';
import { isTransportErrorCode } from '../shared/correlator';
import { icons, cascadeMark } from '../shared/icons';
import { isFolderUrl } from '../shared/folders';
import { type MediaItem, type StreamFamily, groupStreams, humanSize, variantLabel } from '../shared/media';
import type { ActionResult, ConnectionInfo, PopupState, QueueResult, ResolveFolderResult } from '../shared/messages';
import type { BatchKind, ControlAction, QueueItem, QueueSummary } from '../shared/protocol';
import { classifyQueueReply, nextQueueRetryDelay, QUEUE_POLL_MS, type QueueStatus as PollStatus, shouldPollQueue } from '../shared/queue-poll';
import { STATE_KEY, normalizeState } from '../shared/settings';
import { applyTheme } from '../shared/theme';

setDocumentLanguage();
// Apply cached live theme immediately so the popup never flashes a stale palette.
api.storage.local
  .get(STATE_KEY)
  .then((r) => applyTheme(document.documentElement, normalizeState(r[STATE_KEY]).theme))
  .catch(() => {});
api.storage.onChanged.addListener((changes, area) => {
  if (area === 'local' && changes[STATE_KEY]) {
    applyTheme(document.documentElement, normalizeState(changes[STATE_KEY].newValue).theme);
  }
});

const app = document.getElementById('app')!;
let tabId = -1;
let state: PopupState | null = null;
let busy = false;
/** The rendition picked in each stream's row (by family key); the best one otherwise. */
const chosen = new Map<string, string>();

type QueueStatus = PollStatus;
let queue: QueueSummary | null = null;
let queueStatus: QueueStatus = 'unknown';
let queueTimer: ReturnType<typeof setTimeout> | undefined;
let queueInFlight = false;
let queueRetryDelay = QUEUE_POLL_MS;
let popupClosed = false;
let addLinkDraft = '';
let addLinkSending = false;

function esc(s: string): string {
  return s.replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' })[c]!);
}

function toast(text: string, bad = false): void {
  let t = document.querySelector<HTMLDivElement>('.toast');
  if (!t) {
    t = document.createElement('div');
    t.className = 'toast glass';
    t.setAttribute('role', 'status');
    document.body.append(t);
  }
  t.textContent = text;
  t.classList.toggle('bad', bad);
  t.classList.add('show');
  clearTimeout(Number(t.dataset.timer));
  t.dataset.timer = String(setTimeout(() => t!.classList.remove('show'), 2200));
}

function chip(c: ConnectionInfo): string {
  if (c.state === 'connected') return `<span class="chip ok" id="conn" data-state="connected"><span class="dot"></span>${t('connected')}${c.appVersion ? ` · v${esc(c.appVersion)}` : ''}</span>`;
  if (c.state === 'unknown') return `<span class="chip unknown" id="conn" data-state="unknown"><span class="dot"></span>${t('checking')}</span>`;
  return `<span class="chip bad" id="conn" data-state="${c.state}"><span class="dot"></span>${t('notConnected')}</span>`;
}

function alertCard(c: ConnectionInfo): string {
  if (c.state === 'connected' || c.state === 'unknown') return '';
  const missing = c.state === 'host_missing';
  const title = missing ? t('integrationMissing') : t('cascadeUnreachable');
  const hint = missing
    ? t('repairHint')
    : t('startOrRepairHint');
  return `<section class="alert glass" id="fix">
    <span class="ic">${icons.alert(18)}</span><b>${title}</b>
    <p>${hint}${c.error ? `<br><span class="small">${esc(t('details', c.error))}</span>` : ''}</p>
    <div class="actions">
      ${missing
        ? `<button class="btn primary" data-act="repair">${icons.external(14)}${t('openCascade')}</button>`
        : `<button class="btn primary" data-act="launch">${icons.external(14)}${t('startCascade')}</button>
           <button class="btn" data-act="repair">${icons.external(14)}${t('openCascade')}</button>`}
      <button class="btn" data-act="retry">${icons.refresh(14)}${t('retry')}</button>
    </div>
  </section>`;
}

function kindIcon(m: MediaItem): string {
  if (m.kind === 'audio') return icons.audio(16);
  if (m.kind === 'hls' || m.kind === 'dash') return icons.stream(16);
  return icons.film(16);
}

function mediaMeta(m: MediaItem, picker = false): string {
  const kind = m.kind === 'hls' ? 'HLS' : m.kind === 'dash' ? 'DASH' : m.mime || (m.kind === 'audio' ? t('audio') : t('video'));
  // With a quality picker next to it, the picker says the quality and size.
  return picker ? kind : [kind, m.quality, humanSize(m.size)].filter(Boolean).join(' · ');
}

function chosenOf(g: StreamFamily): MediaItem {
  return g.ordered.find((m) => m.key === chosen.get(g.key)) ?? g.primary;
}

/** One row per stream (#230); a stream seen in several qualities gets a picker. */
function mediaRow(g: StreamFamily): string {
  const m = chosenOf(g);
  const picker =
    g.ordered.length > 1
      ? `<select class="variant" data-fam="${esc(g.key)}" aria-label="${esc(t('quality'))}" title="${esc(t('quality'))}">${g.ordered
          .map((v) => `<option value="${esc(v.key)}"${v === m ? ' selected' : ''}>${esc([variantLabel(v), humanSize(v.size)].filter(Boolean).join(' · '))}</option>`)
          .join('')}</select>`
      : '';
  return `<div class="media" data-key="${esc(m.key)}">
    <span class="kind">${kindIcon(m)}</span>
    <span class="tx"><span class="name" title="${esc(m.url)}">${esc(m.name)}</span><span class="meta${picker ? ' has-variant' : ''}"><span>${esc(mediaMeta(m, !!picker))}</span>${picker}</span></span>
    <button class="btn" data-act="media" data-key="${esc(m.key)}">${icons.download(14)}${t('download')}</button>
  </div>`;
}

function mediaSection(media: MediaItem[]): string {
  const groups = groupStreams(media);
  return `<h2>${t('mediaOnPage')} <span class="count" id="media-count">${groups.length}</span>${
    groups.length ? `<span class="spacer"></span><button class="btn ghost small" data-act="clear" title="${esc(t('clearMediaHint'))}">${t('clearMedia')}</button>` : ''
  }</h2>
      <div class="list" id="media">${
        groups.length ? groups.map(mediaRow).join('') : `<div class="empty"><b>${t('noMedia')}</b>${t('playMediaHint')}</div>`
      }</div>`;
}

// ---- queue UI -----------------------------------------------------------------

function queueStatusLabel(status: string): string {
  switch (String(status ?? '').toLowerCase()) {
    case 'downloading':
    case 'active':
    case 'running':
      return t('queueStatusDownloading');
    case 'probing':
      return t('queueStatusProbing');
    case 'queued':
    case 'waiting':
      return t('queueStatusQueued');
    case 'paused':
      return t('queueStatusPaused');
    case 'completed':
    case 'complete':
    case 'done':
      return t('queueStatusCompleted');
    case 'failed':
    case 'error':
      return t('queueStatusFailed');
    default:
      return status;
  }
}

function queueKindIcon(kind: string): string {
  switch (String(kind ?? '').toLowerCase()) {
    case 'audio':
      return icons.audio(16);
    case 'video':
    case 'stream':
    case 'hls':
    case 'dash':
      return icons.film(16);
    case 'image':
      return icons.image(16);
    case 'archive':
    case 'package':
    case 'folder':
      return icons.folder(16);
    default:
      return icons.download(16);
  }
}

function queueButtons(item: QueueItem, controlAllowed: boolean): string {
  if (!controlAllowed) return '';
  const status = String(item.status ?? '').toLowerCase();
  const active = status === 'downloading' || status === 'probing' || status === 'active' || status === 'running';
  const resumable = status === 'paused' || status === 'queued' || status === 'waiting';
  const failed = status === 'failed' || status === 'error';
  const completed = status === 'completed' || status === 'complete' || status === 'done';
  const btn = (action: ControlAction, icon: string, label: string) =>
    `<button class="btn ghost icon" data-act="queue" data-action="${action}" data-id="${esc(item.id)}" title="${esc(label)}" aria-label="${esc(label)}">${icon}</button>`;
  let out = '';
  if (active) out += btn('pause', icons.pause(14), t('queuePause'));
  else if (failed) out += btn('resume', icons.play(14), t('queueRetry'));
  else if (resumable) out += btn('resume', icons.play(14), t('queueResume'));
  if (!completed) out += btn('remove', icons.close(14), t('queueCancel'));
  if (completed) out += btn('open', icons.external(14), t('queueOpen'));
  if (completed || failed) out += btn('reveal', icons.folder(14), t('queueReveal'));
  return out;
}

function queueRow(item: QueueItem, controlAllowed: boolean): string {
  const status = String(item.status ?? '').toLowerCase();
  const progress: string[] = [];
  if (item.size > 0) progress.push(`${humanSize(item.received)} / ${humanSize(item.size)}`);
  else if (item.received > 0) progress.push(humanSize(item.received));
  if (item.speed > 0) progress.push(`${humanSize(item.speed)}/s`);
  const pct = item.size > 0 ? Math.max(0, Math.min(100, Math.round((item.received / item.size) * 100))) : 0;
  const showBar = item.size > 0 && pct > 0 && (status === 'downloading' || status === 'probing' || status === 'active' || status === 'paused');
  const meta = [queueStatusLabel(item.status), progress.join(' · ')].filter(Boolean).join(' · ');
  const name = item.name ?? '';
  return `<div class="queue-item" data-id="${esc(item.id ?? '')}">
    <span class="kind">${queueKindIcon(item.kind)}</span>
    <span class="tx">
      <span class="name" title="${esc(name)}">${esc(name)}</span>
      <span class="meta">${esc(meta)}</span>
      ${item.error ? `<span class="q-error" title="${esc(item.error)}">${esc(item.error)}</span>` : ''}
      ${showBar ? `<span class="q-bar" aria-hidden="true"><span style="width:${pct}%"></span></span>` : ''}
    </span>
    <span class="q-actions">${queueButtons(item, controlAllowed)}</span>
  </div>`;
}

function queueSection(): string {
  if (queueStatus === 'unsupported') return '';
  if (queueStatus === 'unavailable') {
    return `<section class="section glass" id="queue-section" data-queue="unavailable">
      <h2>${t('queueTitle')}</h2>
      <div class="empty"><b>${t('queueUnavailable')}</b></div>
    </section>`;
  }
  if (queueStatus !== 'ok' || !queue) return '';
  const items = Array.isArray(queue.items) ? queue.items : [];
  const controlAllowed = capabilityAllowed(state?.state.capabilities, 'control', state?.state.unsupportedFeatures);
  const totalSpeed = queue.totalSpeed > 0 ? `${humanSize(queue.totalSpeed)}/s` : '';
  return `<section class="section glass" id="queue-section">
    <h2>${t('queueTitle')} <span class="count">${items.length}</span>${
      totalSpeed ? `<span class="spacer"></span><span class="queue-total">${esc(totalSpeed)}</span>` : ''
    }</h2>
    <div class="list queue-list">${
      items.length ? items.map((item) => queueRow(item, controlAllowed)).join('') : `<div class="empty"><b>${t('queueEmpty')}</b></div>`
    }</div>
  </section>`;
}

function addLinkSection(): string {
  return `<section class="section glass add-link" id="add-link-section">
    <label class="add-link-label" for="add-link-input">${t('addLinkLabel')}</label>
    <form class="add-link-form" id="add-link-form" novalidate>
      <input id="add-link-input" class="add-link-input" type="text" inputmode="url" spellcheck="false" autocomplete="off"
        placeholder="${esc(t('addLinkPlaceholder'))}" value="${esc(addLinkDraft)}" ${addLinkSending ? 'disabled' : ''}>
      <button id="add-link-submit" class="btn primary" type="submit" ${addLinkSending || !addLinkDraft.trim() ? 'disabled' : ''}>${
        addLinkSending ? t('addLinkSending') : t('addLinkButton')
      }</button>
    </form>
  </section>`;
}

function updateAddLinkButton(): void {
  const input = document.getElementById('add-link-input') as HTMLInputElement | null;
  const button = document.getElementById('add-link-submit') as HTMLButtonElement | null;
  if (!button) return;
  button.disabled = addLinkSending || !(input?.value ?? addLinkDraft).trim();
  button.textContent = addLinkSending ? t('addLinkSending') : t('addLinkButton');
}

function setAddLinkSendingUi(sending: boolean): void {
  const input = document.getElementById('add-link-input') as HTMLInputElement | null;
  if (input) input.disabled = sending;
  updateAddLinkButton();
}

function render(): void {
  if (!state) return;
  const { connection, media, state: st } = state;
  const capturing = st.settings.captureEnabled && !st.paused;
  const folderUrl =
    state.tabUrl && isFolderUrl(state.tabUrl) && capabilityAllowed(st.capabilities, 'resolveFolder', st.unsupportedFeatures) ? state.tabUrl : '';
  const addLinkAllowed = capabilityAllowed(st.capabilities, 'addLink', st.unsupportedFeatures);
  const existingInput = document.getElementById('add-link-input') as HTMLInputElement | null;
  if (existingInput) addLinkDraft = existingInput.value;
  const active = document.activeElement;
  const focusId = active instanceof HTMLElement && active.id && app.contains(active) ? active.id : undefined;
  const selection =
    active instanceof HTMLInputElement && active.type === 'text' && active.selectionStart !== null && active.selectionEnd !== null
      ? ([active.selectionStart, active.selectionEnd] as const)
      : undefined;
  app.innerHTML = `
    <header class="top">
      <span class="tile">${cascadeMark(24)}</span>
      <div class="brand"><b>Cascade</b><span class="muted">${t('downloadManager')}</span></div>
      ${chip(connection)}
    </header>
    ${alertCard(connection)}
    <section class="row glass">
      <div class="tx"><b>${t('captureDownloads')}</b><span>${
        !st.settings.captureEnabled ? t('disabledInSettings') : st.paused ? t('capturePaused') : t('matchingOpenInCascade')
      }</span></div>
      <label class="switch" title="${t('pauseCapture')}"><input type="checkbox" id="capture" ${capturing ? 'checked' : ''} ${
        st.settings.captureEnabled ? '' : 'disabled'
      } aria-label="${t('captureDownloads')}"><span></span></label>
    </section>
    ${addLinkAllowed ? addLinkSection() : ''}
    <div id="queue-host">${queueSection()}</div>
    <section class="section glass" id="media-section">${mediaSection(media)}</section>
    <section class="grab">
      <button class="btn" data-act="collect" data-mode="links">${icons.link(18)}${t('allLinks')}</button>
      <button class="btn" data-act="collect" data-mode="images">${icons.image(18)}${t('allImages')}</button>
      <button class="btn" data-act="collect" data-mode="videos">${icons.film(18)}${t('allVideos')}</button>
      ${folderUrl ? `<button class="btn resolve-folder" data-act="resolveFolder">${icons.folder(16)}${t('resolvePageFolder')}</button>` : ''}
    </section>
    <footer class="foot">
      <button class="btn ghost" data-act="open">${cascadeMark(16)}${t('openCascade')}</button>
      <span class="spacer"></span>
      <button class="btn ghost icon" data-act="options" title="${t('options')}" aria-label="${t('options')}">${icons.gear(16)}</button>
    </footer>`;
  if (focusId) {
    const focused = document.getElementById(focusId);
    if (focused instanceof HTMLElement) {
      focused.focus({ preventScroll: true });
      if (focused instanceof HTMLInputElement && selection) {
        try {
          focused.setSelectionRange(selection[0], selection[1]);
        } catch {
          /* input type without selection support */
        }
      }
    }
  }
  flushFollowIfPending();
}

function renderQueue(): void {
  const host = document.getElementById('queue-host');
  if (!host) {
    render();
    return;
  }
  host.innerHTML = queueSection();
}

function stopQueuePolling(): void {
  if (queueTimer !== undefined) {
    clearTimeout(queueTimer);
    queueTimer = undefined;
  }
}

function scheduleQueuePoll(delay?: number): void {
  if (queueTimer !== undefined || popupClosed || !state || document.hidden || !shouldPollQueue(queueStatus)) return;
  const wait = delay ?? (queueStatus === 'unavailable' ? queueRetryDelay : QUEUE_POLL_MS);
  queueTimer = setTimeout(() => {
    queueTimer = undefined;
    void pollQueue().finally(() => scheduleQueuePoll());
  }, wait);
}

async function pollQueue(): Promise<void> {
  if (queueInFlight || popupClosed || !state || document.hidden) return;
  if (capabilityDenied(state.state.capabilities, 'queue', state.state.unsupportedFeatures)) {
    queue = null;
    queueStatus = 'unsupported';
    stopQueuePolling();
    renderQueue();
    return;
  }
  queueInFlight = true;
  try {
    const r = await sendInternal<QueueResult>({ kind: 'queue' });
    if (popupClosed || !state) return;
    const kind = classifyQueueReply(r);
    if (kind === 'ok' && r?.queue) {
      queue = r.queue;
      queueStatus = 'ok';
      queueRetryDelay = QUEUE_POLL_MS;
      renderQueue();
      return;
    }
    if (kind === 'unsupported') {
      queue = null;
      queueStatus = 'unsupported';
      stopQueuePolling();
      renderQueue();
      return;
    }
    // Transient failure (including sendInternal returning undefined): show unavailable and keep
    // polling with backoff so we recover automatically when the app/worker comes back.
    queue = null;
    queueStatus = 'unavailable';
    queueRetryDelay = nextQueueRetryDelay(queueRetryDelay);
    renderQueue();
    if (r?.code && isTransportErrorCode(r.code)) void refreshStatus();
  } catch {
    if (!popupClosed && state) {
      queue = null;
      queueStatus = 'unavailable';
      queueRetryDelay = nextQueueRetryDelay(queueRetryDelay);
      renderQueue();
    }
  } finally {
    queueInFlight = false;
  }
}

async function load(): Promise<void> {
  const s = await sendInternal<PopupState>({ kind: 'popupState', tabId });
  if (s) {
    state = s;
    applyTheme(document.documentElement, s.state.theme);
    render();
  }
}

/** Only the media list again: the rest of the popup (and what has focus there) stays. */
function renderMedia(): void {
  const section = document.getElementById('media-section');
  if (!state || !section) return render();
  section.innerHTML = mediaSection(state.media);
  flushFollowIfPending();
}

/** The page found more media, or moved on: the list follows (several arrivals, one refresh). */
let followTimer: ReturnType<typeof setTimeout> | undefined;
let followPending = false;

function follow(): void {
  // Not while a quality list is open: it would close under the pointer. Remember the change and
  // refresh once focus leaves the select instead of polling every 700 ms.
  if (document.activeElement instanceof HTMLSelectElement) {
    followPending = true;
    return;
  }
  clearTimeout(followTimer);
  followTimer = setTimeout(async () => {
    followTimer = undefined;
    if (document.activeElement instanceof HTMLSelectElement) {
      followPending = true;
      return;
    }
    followPending = false;
    const s = await sendInternal<PopupState>({ kind: 'popupState', tabId });
    if (!s || !state) return;
    state.media = s.media;
    renderMedia();
  }, 700);
}

/**
 * Re-renders (or the quality picker's `change`) can remove the focused `<select>` from the DOM
 * before its `focusout` fires. If a refresh was deferred for that select and it is no longer
 * focused, run the pending follow now. Never polls: only schedules the debounced refresh once.
 */
function flushFollowIfPending(): void {
  if (!followPending || document.activeElement instanceof HTMLSelectElement) return;
  followPending = false;
  follow();
}

document.addEventListener('focusout', () => {
  if (!followPending) return;
  setTimeout(() => {
    flushFollowIfPending();
  }, 0);
});

async function refreshStatus(forceQueueRetry = false): Promise<void> {
  const c = await sendInternal<ConnectionInfo>({ kind: 'refreshStatus' });
  if (c && state) {
    const wasConnected = state.connection.state === 'connected';
    state.connection = c;
    if (c.state === 'connected') {
      if (forceQueueRetry) {
        queueStatus = capabilityDenied(state.state.capabilities, 'queue', state.state.unsupportedFeatures) ? 'unsupported' : 'unknown';
        queueRetryDelay = QUEUE_POLL_MS;
        stopQueuePolling();
        scheduleQueuePoll(0);
      } else if (!wasConnected) {
        queueStatus = 'unknown';
        queueRetryDelay = QUEUE_POLL_MS;
        stopQueuePolling();
        scheduleQueuePoll(0);
      } else if (queueStatus === 'unavailable' && queueTimer === undefined && !queueInFlight) {
        scheduleQueuePoll();
      }
    }
    render();
  }
}

async function submitAddLink(): Promise<void> {
  if (addLinkSending) return;
  const input = document.getElementById('add-link-input') as HTMLInputElement | null;
  const draft = input?.value ?? addLinkDraft;
  const value = draft.trim();
  if (!value) return;
  if (!isSupportedAddLinkUrl(value)) {
    toast(t('addLinkInvalid'), true);
    input?.focus();
    return;
  }
  addLinkDraft = draft;
  const hadFocus = document.activeElement === input;
  let restoreFocus = false;
  addLinkSending = true;
  setAddLinkSendingUi(true);
  try {
    const r = await sendInternal<ActionResult>({ kind: 'addLink', url: value, tabId });
    if (r?.ok) {
      addLinkDraft = '';
      const currentInput = document.getElementById('add-link-input') as HTMLInputElement | null;
      if (currentInput) currentInput.value = '';
      toast(t('addLinkOpened'));
    } else if (r?.code === 'unsupported') {
      if (state) {
        const next = markCapabilityDenied(state.state.capabilities, state.state.unsupportedFeatures, 'addLink');
        if (next.capabilities === undefined) delete state.state.capabilities;
        else state.state.capabilities = next.capabilities;
        state.state.unsupportedFeatures = next.unsupportedFeatures;
      }
      addLinkDraft = draft;
      addLinkSending = false;
      render();
      toast(t('addLinkUnsupported'), true);
      return;
    } else {
      addLinkDraft = draft;
      restoreFocus = hadFocus;
      toast(r ? r.error || t('somethingWentWrong') : t('extensionRestarting'), true);
    }
  } finally {
    addLinkSending = false;
    setAddLinkSendingUi(false);
    if (restoreFocus) (document.getElementById('add-link-input') as HTMLInputElement | null)?.focus();
  }
}

async function act(el: HTMLElement): Promise<void> {
  if (busy) return;
  const a = el.dataset.act;
  if (a === 'options') {
    await api.runtime.openOptionsPage();
    return;
  }
  busy = true;
  (el as HTMLButtonElement).disabled = true;
  try {
    let r: ActionResult | undefined;
    switch (a) {
      case 'media':
        r = await sendInternal<ActionResult>({ kind: 'downloadMedia', tabId, key: el.dataset.key! });
        if (r?.ok) toast(t('sentToCascade'));
        break;
      case 'clear':
        r = await sendInternal<ActionResult>({ kind: 'clearMedia', tabId });
        if (r?.ok && state) {
          state.media = [];
          chosen.clear();
          renderMedia();
        }
        break;
      case 'collect':
        r = await sendInternal<ActionResult>({ kind: 'collect', tabId, mode: el.dataset.mode as BatchKind });
        if (r?.ok) toast(r.count === 1 ? t('sentOne') : r.count ? t('sentMany', String(r.count)) : t('nothingFound'));
        break;
      case 'queue': {
        const id = el.dataset.id;
        const action = el.dataset.action as ControlAction | undefined;
        if (!id || !action) {
          r = { ok: false, error: t('somethingWentWrong') };
          break;
        }
        r = await sendInternal<ActionResult>({ kind: 'control', action, id });
        if (r?.code === 'unsupported') {
          if (state) {
            const next = markCapabilityDenied(state.state.capabilities, state.state.unsupportedFeatures, 'control');
            if (next.capabilities === undefined) delete state.state.capabilities;
            else state.state.capabilities = next.capabilities;
            state.state.unsupportedFeatures = next.unsupportedFeatures;
            render();
          }
          r = { ok: true };
          break;
        }
        if (r?.ok) await pollQueue();
        break;
      }
      case 'resolveFolder': {
        const url = state?.tabUrl;
        if (!url) {
          r = { ok: false, error: t('nothingFound') };
          break;
        }
        const res = await sendInternal<ResolveFolderResult>({ kind: 'resolveFolder', url, tabId });
        if (res?.code === 'unsupported') {
          toast(t('folderUnsupported'), true);
          if (state) {
            const next = markCapabilityDenied(state.state.capabilities, state.state.unsupportedFeatures, 'resolveFolder');
            if (next.capabilities === undefined) delete state.state.capabilities;
            else state.state.capabilities = next.capabilities;
            state.state.unsupportedFeatures = next.unsupportedFeatures;
            render();
          }
          r = { ok: true };
        } else if (res?.ok) {
          if (res.accepted) toast(t('folderAccepted'));
          else toast(res.message || t('folderUnsupported'), true);
          r = { ok: true };
        } else {
          r = { ok: false, error: res?.error ?? t('couldNotReachCascade') };
        }
        break;
      }
      case 'open':
        r = await sendInternal<ActionResult>({ kind: 'openApp', page: 'main' });
        if (r?.ok) window.close();
        break;
      case 'launch':
        r = await sendInternal<ActionResult>({ kind: 'openApp', page: 'main' });
        if (r?.ok) await refreshStatus();
        break;
      case 'repair':
        r = await sendInternal<ActionResult>({ kind: 'openApp', page: 'browserIntegration' });
        if (r?.ok) await refreshStatus();
        break;
      case 'retry':
        await refreshStatus(true);
        r = { ok: true };
        break;
    }
    if (r && !r.ok) toast(r.error ?? t('somethingWentWrong'), true);
    if (!r) toast(t('extensionRestarting'), true);
  } finally {
    busy = false;
    (el as HTMLButtonElement).disabled = false;
    if (a !== 'retry' && a !== 'launch' && a !== 'repair' && a !== 'queue') void refreshStatus();
  }
}

app.addEventListener('click', (e) => {
  const el = (e.target as HTMLElement).closest<HTMLElement>('[data-act]');
  if (el) void act(el);
});
app.addEventListener('input', (e) => {
  const target = e.target as HTMLElement;
  if (target.id === 'add-link-input') {
    addLinkDraft = (target as HTMLInputElement).value;
    updateAddLinkButton();
  }
});
app.addEventListener('submit', (e) => {
  const form = (e.target as HTMLElement).closest<HTMLFormElement>('form');
  if (form?.id === 'add-link-form') {
    e.preventDefault();
    void submitAddLink();
  }
});
app.addEventListener('change', async (e) => {
  const t = e.target as HTMLInputElement;
  if (t instanceof HTMLSelectElement && t.dataset.fam) {
    chosen.set(t.dataset.fam, t.value);
    renderMedia();
    flushFollowIfPending();
    return;
  }
  if (t.id === 'capture') {
    await sendInternal({ kind: 'setPaused', paused: !t.checked });
    await load();
  }
});

api.runtime.onMessage.addListener((msg: { kind?: string; tabId?: number }) => {
  if (msg?.kind === 'mediaChanged' && msg.tabId === tabId) follow();
  return false;
});

window.addEventListener('pagehide', () => {
  popupClosed = true;
  stopQueuePolling();
});
window.addEventListener('unload', () => {
  popupClosed = true;
  stopQueuePolling();
});
document.addEventListener('visibilitychange', () => {
  if (document.hidden) stopQueuePolling();
  else if (!popupClosed && state) scheduleQueuePoll(0);
});

(async () => {
  const q = new URLSearchParams(location.search).get('tabId');
  if (q) tabId = Number(q);
  else {
    const [tab] = await api.tabs.query({ active: true, currentWindow: true });
    tabId = tab?.id ?? -1;
  }
  await load();
  await refreshStatus();
  scheduleQueuePoll(0);
})();
