import { t } from '../shared/i18n';
import { api } from '../shared/api';
import type { ConnectionInfo } from '../shared/messages';

const action = api.action;

let unreachableTitle: string | null = null;
let activeCount = 0;
let appliedKey: string | null = null;

/** Applies the global badge: the error `!` wins over the active-download counter. */
function applyBadge(): void {
  const key =
    unreachableTitle !== null
      ? `error:${unreachableTitle}`
      : activeCount > 0
        ? `active:${activeCount > 99 ? '99+' : activeCount}`
        : 'idle';
  if (key === appliedKey) return;
  appliedKey = key;
  const fail = () => {
    // Do not cache a failed application: the next update retries it.
    if (appliedKey === key) appliedKey = null;
  };
  const run = (call: () => unknown) => {
    try {
      const result = call();
      if (result && typeof (result as PromiseLike<unknown>).then === 'function') {
        Promise.resolve(result as PromiseLike<unknown>).catch(fail);
      }
    } catch {
      fail();
    }
  };
  if (unreachableTitle !== null) {
    run(() => action.setBadgeText({ text: '!' }));
    run(() => action.setBadgeBackgroundColor({ color: '#e5484d' }));
    run(() => action.setTitle({ title: `Cascade — ${unreachableTitle}` }));
    return;
  }
  if (activeCount > 0) {
    const text = activeCount > 99 ? '99+' : String(activeCount);
    run(() => action.setBadgeText({ text }));
    run(() => action.setBadgeBackgroundColor({ color: '#0284c7' }));
    run(() => action.setTitle({ title: 'Cascade' }));
    return;
  }
  run(() => action.setBadgeText({ text: '' }));
  run(() => action.setTitle({ title: 'Cascade' }));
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
