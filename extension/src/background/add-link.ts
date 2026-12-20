import { isSupportedAddLinkUrl } from '../shared/add-link';
import { capabilityDenied, isUnsupportedError } from '../shared/capabilities';
import type { NativeError } from '../shared/correlator';
import { t } from '../shared/i18n';
import type { ActionResult } from '../shared/messages';
import type { AddLinkRequest } from '../shared/protocol';
import { cookieHeaderFor, detectBrowser, tabInfo, userAgent } from './context';
import { native } from './native';
import { getState, markCapabilityUnsupported } from './state';

/** The app may resolve remote metadata (HEAD probe, short timeout) before replying. */
export const ADD_LINK_TIMEOUT_MS = 20_000;

/**
 * Adds a user-entered link (URL/magnet) to Cascade. The app resolves its metadata and opens the
 * standalone download popup; the main window is never opened.
 */
export async function handleAddLink(url: string, tabId?: number): Promise<ActionResult> {
  const st = await getState();
  if (capabilityDenied(st.capabilities, 'addLink', st.unsupportedFeatures)) {
    return { ok: false, error: t('addLinkUnsupported'), code: 'unsupported' };
  }
  const link = typeof url === 'string' ? url.trim() : '';
  if (!isSupportedAddLinkUrl(link)) {
    return { ok: false, error: t('addLinkInvalid'), code: 'invalid_link' };
  }
  const tab = await tabInfo(tabId);
  const incognito = !!tab?.incognito;
  const pageUrl = tab?.url;
  const magnet = /^magnet:/i.test(link);
  const cookies = magnet ? '' : await cookieHeaderFor(link, incognito);
  const request: AddLinkRequest = {
    type: 'addLink',
    url: link,
    ...(pageUrl ? { pageUrl, referrer: pageUrl } : {}),
    cookies,
    userAgent: userAgent(),
    incognito,
    browser: detectBrowser(),
  };
  try {
    const reply = await native.request(request, { timeoutMs: ADD_LINK_TIMEOUT_MS });
    if (reply?.accepted === false) {
      const code = reply.error?.code;
      // A magnet on a build without libtorrent reports `unsupported` for torrents, not for the
      // Add link feature itself: keep the field (HTTP links still work) and show the app's message.
      const torrentsMissing = magnet && capabilityDenied(st.capabilities, 'torrents', st.unsupportedFeatures);
      if (code === 'unsupported') {
        if (torrentsMissing) {
          return {
            ok: false,
            error: reply.error?.message || t('torrentsUnsupported'),
            code: 'torrents_unsupported',
          };
        }
        await markCapabilityUnsupported('addLink');
      }
      return {
        ok: false,
        error: reply.error?.message || t('somethingWentWrong'),
        ...(code ? { code } : {}),
      };
    }
    return { ok: true };
  } catch (e) {
    const err = e as NativeError;
    if (isUnsupportedError(err)) {
      if (magnet && capabilityDenied(st.capabilities, 'torrents', st.unsupportedFeatures)) {
        return { ok: false, error: err?.message || t('torrentsUnsupported'), code: 'torrents_unsupported' };
      }
      await markCapabilityUnsupported('addLink');
      return { ok: false, error: err?.message || t('addLinkUnsupported'), code: 'unsupported' };
    }
    return { ok: false, error: err?.message || t('somethingWentWrong'), code: err?.code ?? 'error' };
  }
}
