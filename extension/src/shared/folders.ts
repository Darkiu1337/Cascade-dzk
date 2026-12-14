/** Hosts whose folder/package pages Cascade can resolve (MediaFire, Gofile, GitHub, …). */
export const FOLDER_HOSTS = [
  'mediafire.com',
  'pixeldrain.com',
  'gofile.io',
  'github.com',
  'archive.org',
  'huggingface.co',
  'x.com',
  'twitter.com',
] as const;

function hostMatches(host: string, base: string): boolean {
  return host === base || host.endsWith(`.${base}`);
}

/**
 * Whether `raw` is an http(s) URL whose host *and path* are actually supported by the app's
 * folder resolver. Generic host pages (e.g. github.com/owner/repo, x.com/home) return false so the
 * popup button and context menu never read/send cookies for pages the app cannot resolve.
 */
export function isFolderUrl(raw: string | undefined | null): boolean {
  if (!raw) return false;
  try {
    const url = new URL(raw);
    if (url.protocol !== 'http:' && url.protocol !== 'https:') return false;
    const host = url.hostname.toLowerCase().replace(/\.$/, '');
    const path = url.pathname;

    // MediaFire folder (/folder/<key>) and legacy /<13-char folderkey>.
    if (hostMatches(host, 'mediafire.com')) {
      if (/^\/folder\/[A-Za-z0-9]+(?:\/|$)/.test(path)) return true;
      return path === '/' && /^[A-Za-z0-9]{13}$/.test(url.search.replace(/^\?/, ''));
    }
    // Pixeldrain list (/l/<id>) and single-file resolver path (/u/<id>).
    if (hostMatches(host, 'pixeldrain.com')) return /^\/(?:l|u)\/[^/]+(?:\/|$)/.test(path);
    // Gofile folder.
    if (hostMatches(host, 'gofile.io')) return /^\/d\/[^/]+(?:\/|$)/.test(path);
    // GitHub releases (tag/download listings).
    if (host === 'github.com') return /^\/[^/]+\/[^/]+\/releases(?:\/|$)/.test(path);
    // Archive.org item details/download.
    if (host === 'archive.org' || host === 'www.archive.org') return /^\/(?:details|download)\/[^/]+(?:\/|$)/.test(path);
    // Hugging Face model/dataset/space tree pages.
    if (host === 'huggingface.co' || host === 'www.huggingface.co') {
      return /^(?:datasets\/|spaces\/)?[^/]+\/[^/]+\/tree\/[^/]+(?:\/|$)/.test(path.slice(1));
    }
    // X / Twitter status and photo posts.
    if (hostMatches(host, 'x.com') || hostMatches(host, 'twitter.com')) {
      return /^\/[^/]+\/status\/\d+(?:\/photo\/\d+)?(?:\/|$)/.test(path);
    }
    return false;
  } catch {
    return false;
  }
}
