/** Feature names the app may list in its `hello` reply. */
export type Capability = 'queue' | 'control' | 'resolveFolder' | 'diagnostics' | 'refreshCookies' | 'torrents' | 'addLink';

/**
 * Normalizes the optional `capabilities` field from an app reply. `undefined` means the app is
 * older/legacy and did not report capabilities: keep it unknown (rather than an empty denial) so
 * new calls may be tried once and degrade cleanly on `unsupported`. An explicit array (even an
 * empty one) is authoritative and gates features.
 */
export function normalizeCapabilities(raw: unknown): string[] | undefined {
  if (!Array.isArray(raw)) return undefined;
  return raw.filter((c): c is string => typeof c === 'string');
}

/** Normalizes the persisted per-feature degradation list. */
export function normalizeUnsupportedFeatures(raw: unknown): string[] | undefined {
  if (!Array.isArray(raw)) return undefined;
  const out: string[] = [];
  for (const value of raw) {
    if (typeof value === 'string' && value && !out.includes(value)) out.push(value);
  }
  return out.length ? out : undefined;
}

/**
 * Whether the feature may be attempted. Unknown/legacy capabilities allow one attempt, unless
 * that feature was already degraded after an explicit `unsupported` reply.
 */
export function capabilityAllowed(
  capabilities: string[] | undefined,
  capability: string,
  unsupportedFeatures?: readonly string[],
): boolean {
  if (unsupportedFeatures?.includes(capability)) return false;
  return capabilities === undefined || capabilities.includes(capability);
}

/**
 * Whether the feature is denied. An explicit capability list denies unlisted features; a
 * legacy/unknown list denies only features previously marked unsupported.
 */
export function capabilityDenied(
  capabilities: string[] | undefined,
  capability: string,
  unsupportedFeatures?: readonly string[],
): boolean {
  if (unsupportedFeatures?.includes(capability)) return true;
  return Array.isArray(capabilities) && !capabilities.includes(capability);
}

/** The app answered that it does not implement the request/feature. */
export function isUnsupportedError(err: unknown): boolean {
  return (err as { code?: unknown } | null | undefined)?.code === 'unsupported';
}

/** Returns updated capability fields after a feature answered `unsupported`. */
export function markCapabilityDenied(
  capabilities: string[] | undefined,
  unsupportedFeatures: readonly string[] | undefined,
  capability: string,
): { capabilities: string[] | undefined; unsupportedFeatures: string[] } {
  const unsupported = unsupportedFeatures ? [...unsupportedFeatures] : [];
  if (!unsupported.includes(capability)) unsupported.push(capability);
  const caps =
    Array.isArray(capabilities) && capabilities.includes(capability)
      ? capabilities.filter((c) => c !== capability)
      : capabilities;
  return { capabilities: caps, unsupportedFeatures: unsupported };
}
