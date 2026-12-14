import { t } from '../shared/i18n';
import { api } from '../shared/api';
import type { ConnectionInfo } from '../shared/messages';

const action = api.action;

let unreachableTitle: string | null = null;
let activeCount = 0;

/** Applies the global badge: the error `!` wins over the active-download counter. */
function applyBadge(): void {
  if (unreachableTitle !== null) {
    action.setBadgeText({ text: '!' }).catch(() => {});
    action.setBadgeBackgroundColor({ color: '#e5484d' }).catch(() => {});
    action.setTitle({ title: `Cascade — ${unreachableTitle}` }).catch(() => {});
    return;
  }
  if (activeCount > 0) {
    const text = activeCount > 99 ? '99+' : String(activeCount);
    action.setBadgeText({ text }).catch(() => {});
    action.setBadgeBackgroundColor({ color: '#0284c7' }).catch(() => {});
    action.setTitle({ title: 'Cascade' }).catch(() => {});
    return;
  }
  action.setBadgeText({ text: '' }).catch(() => {});
  action.setTitle({ title: 'Cascade' }).catch(() => {});
}

/** Keep the toolbar icon clean (no per-tab media counter badge); global queue badge stays intact. */
export function setTabCount(_tabId: number, _count: number): void {
  // Per-tab badge overrides are intentionally not used: the global badge shows queue activity/errors.
}

/** Global error badge: "!" while the app/host is unreachable after a failed hand-off. */
export function showUnreachable(on: boolean, title?: string): void {
  unreachableTitle = on ? (title ?? t('badgeUnreachable')) : null;
  applyBadge();
}

/** Shows the number of active downloads in the toolbar badge when there is no error badge. */
export function setActiveCount(count: number): void {
  activeCount = Number.isFinite(count) && count > 0 ? Math.floor(count) : 0;
  applyBadge();
}

export function reflectConnection(c: ConnectionInfo): void {
  if (c.state === 'connected') {
    showUnreachable(false);
    return;
  }
  // Disconnected states must not leave a stale active-download count behind.
  setActiveCount(0);
  if (c.state === 'host_missing') showUnreachable(true, t('badgeMissing'));
}
