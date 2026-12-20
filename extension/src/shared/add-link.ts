/** Client-side validation for the popup's Add link field (mirrored by the background). */
export function isSupportedAddLinkUrl(value: string): boolean {
  const raw = value.trim();
  if (!raw) return false;
  if (/^magnet:/i.test(raw)) return raw.length > 'magnet:'.length;
  if (!/^(https?|ftps?):\/\/\S+/i.test(raw)) return false;
  try {
    const url = new URL(raw);
    return (
      (url.protocol === 'http:' || url.protocol === 'https:' || url.protocol === 'ftp:' || url.protocol === 'ftps:') &&
      !!url.hostname
    );
  } catch {
    return false;
  }
}
