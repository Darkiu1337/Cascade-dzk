import { t } from '../shared/i18n';
import { api } from '../shared/api';
import type { ConnectionInfo } from '../shared/messages';

const action = api.action;

/** Keep the toolbar icon clean (no per-tab media counter badge). */
export function setTabCount(tabId: number, _count: number): void {
  if (tabId < 0) return;
  action.setBadgeText({ tabId, text: '' }).catch(() => {});
}

/** Global badge: "!" while the app/host is unreachable after a failed hand-off. */
export function showUnreachable(on: boolean, title?: string): void {
  action.setBadgeText({ text: on ? '!' : '' }).catch(() => {});
  if (on) action.setBadgeBackgroundColor({ color: '#e5484d' }).catch(() => {});
  action.setTitle({ title: on ? `Cascade — ${title ?? t('badgeUnreachable')}` : 'Cascade' }).catch(() => {});
}

export function reflectConnection(c: ConnectionInfo): void {
  if (c.state === 'connected') showUnreachable(false);
  else if (c.state === 'host_missing') showUnreachable(true, t('badgeMissing'));
}
