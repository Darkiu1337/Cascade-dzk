import { t } from '../shared/i18n';
import { isFolderUrl } from '../shared/folders';
import type { ResolveFolderReply, ResolveFolderRequest } from '../shared/protocol';
import { actionTimeout, cookieHeaderFor, userAgent } from './context';
import { native } from './native';

/** Sends a link/page to the app's folder/package resolver (cookies are for the user's click). */
export async function sendResolveFolder(url: string, tab?: chrome.tabs.Tab): Promise<ResolveFolderReply> {
  if (!isFolderUrl(url)) {
    return { ok: true, accepted: false, message: t('folderUnsupported') };
  }
  const incognito = !!tab?.incognito;
  const msg: ResolveFolderRequest = {
    type: 'resolveFolder',
    url,
    cookies: await cookieHeaderFor(url, incognito),
    userAgent: userAgent(),
  };
  return native.request(msg, { timeoutMs: actionTimeout() });
}
