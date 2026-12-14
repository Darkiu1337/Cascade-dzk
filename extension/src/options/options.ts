import { localizeDocument, t } from '../shared/i18n';
import { api, sendInternal } from '../shared/api';
import { capabilityDenied, markCapabilityDenied } from '../shared/capabilities';
import { cascadeMark } from '../shared/icons';
import type { ActionResult, DiagnosticsResult } from '../shared/messages';
import type { CaptureSettings } from '../shared/protocol';
import { DEFAULT_SETTINGS, STATE_KEY, type StoredState, normalizeState } from '../shared/settings';
import { applyTheme } from '../shared/theme';

localizeDocument();
api.storage.onChanged.addListener((changes, area) => {
  if (area === 'local' && changes[STATE_KEY]) {
    applyTheme(document.documentElement, normalizeState(changes[STATE_KEY].newValue).theme);
  }
});

const $ = <T extends HTMLElement>(id: string) => document.getElementById(id) as T;
const form = $<HTMLFormElement>('form');
const status = $<HTMLSpanElement>('status');
let lastState: StoredState | null = null;

$('mark').innerHTML = cascadeMark(40);
$('diag-ext').textContent = api.runtime.getManifest().version;

function setStatus(text: string, kind: '' | 'ok' | 'bad' = ''): void {
  status.textContent = text;
  status.className = `muted small ${kind}`;
}

function fill(s: CaptureSettings, st?: StoredState): void {
  $<HTMLInputElement>('captureEnabled').checked = s.captureEnabled;
  $<HTMLInputElement>('showVideoButton').checked = s.showVideoButton;
  $<HTMLInputElement>('compactVideoButton').checked = s.videoButtonStyle === 'compact';
  $<HTMLSelectElement>('bypassKey').value = s.bypassKey;
  $<HTMLTextAreaElement>('extensions').value = s.extensions.join(' ');
  $<HTMLTextAreaElement>('mimeTypes').value = s.mimeTypes.join('\n');
  $<HTMLInputElement>('minSize').value = String(Math.round(s.minSize / 1024));
  $<HTMLTextAreaElement>('excludedSites').value = s.excludedSites.join('\n');
  $<HTMLTextAreaElement>('videoSites').value = s.videoSites.join('\n');
  if (st) {
    lastState = st;
    $('source-line').textContent =
      st.settingsSource === 'app'
        ? t('localOverridesApp', st.appVersion ? ` (v${st.appVersion})` : '')
        : t('usingLocalSettings');
  }
}

function read(): Partial<CaptureSettings> {
  const lines = (id: string) => $<HTMLTextAreaElement>(id).value.split(/\n+/).map((s) => s.trim()).filter(Boolean);
  return {
    captureEnabled: $<HTMLInputElement>('captureEnabled').checked,
    showVideoButton: $<HTMLInputElement>('showVideoButton').checked,
    videoButtonStyle: $<HTMLInputElement>('compactVideoButton').checked ? 'compact' : 'full',
    bypassKey: $<HTMLSelectElement>('bypassKey').value as CaptureSettings['bypassKey'],
    extensions: $<HTMLTextAreaElement>('extensions').value.split(/[\s,;]+/).filter(Boolean),
    mimeTypes: lines('mimeTypes'),
    minSize: Math.max(0, Number($<HTMLInputElement>('minSize').value) || 0) * 1024,
    excludedSites: lines('excludedSites'),
    videoSites: lines('videoSites'),
  };
}

type DiagChip = 'checking' | 'connected' | 'disconnected' | 'unavailable';

function setDiagnosticsConnection(kind: DiagChip): void {
  const chip = $('diag-connection');
  const label = $('diag-connection-text');
  if (kind === 'connected') {
    chip.className = 'chip ok';
    label.textContent = t('connected');
  } else if (kind === 'checking') {
    chip.className = 'chip unknown';
    label.textContent = t('checking');
  } else if (kind === 'disconnected') {
    chip.className = 'chip bad';
    label.textContent = t('notConnected');
  } else {
    chip.className = 'chip bad';
    label.textContent = t('unavailable');
  }
}

function renderDiagnostics(result: DiagnosticsResult | undefined, unsupported = false): void {
  const isUnsupported = unsupported || result?.code === 'unsupported';
  const connection = result?.connection;
  const d = !isUnsupported && result?.ok ? result.diagnostics : undefined;
  if (d) {
    setDiagnosticsConnection('connected');
    $('diag-app').textContent = d.app?.version ? `v${d.app.version}` : '—';
    $('diag-ext').textContent = d.extensionVersion || api.runtime.getManifest().version;
    $('diag-protocol').textContent = d.protocol !== undefined ? String(d.protocol) : '—';
    const hostParts = [t('installed'), d.host?.name, d.host?.version ? `v${d.host.version}` : ''].filter(Boolean);
    $('diag-host').textContent = d.browserHostInstalled ? hostParts.join(' · ') : t('notInstalled');
    $('diag-note').textContent = '';
    return;
  }
  if (!result || result.ok) {
    setDiagnosticsConnection('unavailable');
  } else if (connection && connection.state !== 'connected' && connection.state !== 'unknown') {
    setDiagnosticsConnection('disconnected');
  } else {
    setDiagnosticsConnection('unavailable');
  }
  $('diag-app').textContent = lastState?.appVersion ? `v${lastState.appVersion}` : '—';
  $('diag-ext').textContent = api.runtime.getManifest().version;
  $('diag-protocol').textContent = '—';
  const hostMissing = connection?.state === 'host_missing';
  $('diag-host').textContent = hostMissing ? t('notInstalled') : t('unavailable');
  $('diag-note').textContent = isUnsupported
    ? t('diagnosticsUnsupported')
    : result?.error
      ? t('details', result.error)
      : t('diagnosticsUnavailable');
}

async function refreshDiagnostics(): Promise<void> {
  if (lastState && capabilityDenied(lastState.capabilities, 'diagnostics', lastState.unsupportedFeatures)) {
    renderDiagnostics({ ok: false, error: t('diagnosticsUnsupported'), code: 'unsupported' });
    return;
  }
  setDiagnosticsConnection('checking');
  $('diag-note').textContent = t('checking');
  const result = await sendInternal<DiagnosticsResult>({ kind: 'diagnostics' });
  if (result?.code === 'unsupported' && lastState) {
    const next = markCapabilityDenied(lastState.capabilities, lastState.unsupportedFeatures, 'diagnostics');
    const updated: StoredState = { ...lastState, unsupportedFeatures: next.unsupportedFeatures };
    if (next.capabilities === undefined) delete updated.capabilities;
    else updated.capabilities = next.capabilities;
    lastState = updated;
  }
  renderDiagnostics(result);
}

async function load(): Promise<void> {
  const r = await api.storage.local.get(STATE_KEY);
  const st = normalizeState(r[STATE_KEY]);
  applyTheme(document.documentElement, st.theme);
  fill(st.settings, st);
}

form.addEventListener('submit', async (e) => {
  e.preventDefault();
  const r = await sendInternal<{ ok: boolean; state?: StoredState; error?: string }>({ kind: 'saveSettings', settings: read() });
  if (r?.ok && r.state) {
    fill(r.state.settings, r.state);
    setStatus(t('saved'), 'ok');
  } else setStatus(r?.error ?? t('couldNotSave'), 'bad');
});

$('reset').addEventListener('click', () => {
  fill(DEFAULT_SETTINGS);
  setStatus(t('defaultsRestored'));
});

$('sync').addEventListener('click', async () => {
  setStatus(t('askingCascade'));
  const r = await sendInternal<{ ok: boolean; state?: StoredState; error?: string }>({ kind: 'syncSettings' });
  if (r?.ok && r.state) {
    fill(r.state.settings, r.state);
    setStatus(t('settingsSynced'), 'ok');
  } else setStatus(t('syncFailed', r?.error ?? t('noAnswer')), 'bad');
  await refreshDiagnostics();
});

$('open-integration').addEventListener('click', async () => {
  const r = await sendInternal<ActionResult>({ kind: 'openApp', page: 'browserIntegration' });
  if (!r?.ok) setStatus(r?.error ?? t('couldNotReachCascade'), 'bad');
});

void load().then(() => refreshDiagnostics());
