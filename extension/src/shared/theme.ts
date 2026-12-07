/** Live theme tokens synced from the Cascade desktop app (Omarchy or Cascade Midnight). */
export interface ThemePalette {
  light: boolean;
  bg: string;
  sidebar: string;
  surface: string;
  surfaceRaised: string;
  surfaceHover: string;
  border: string;
  borderStrong: string;
  text: string;
  muted: string;
  accent: string;
  accentHover: string;
  accentText: string;
  accentSecondary: string;
  ok: string;
  warn: string;
  bad: string;
}

const HEX = /^#[0-9a-fA-F]{6}$/;

function hex(v: unknown): string | undefined {
  return typeof v === 'string' && HEX.test(v) ? v : undefined;
}

export function normalizeTheme(raw: unknown): ThemePalette | undefined {
  if (!raw || typeof raw !== 'object') return undefined;
  const r = raw as Record<string, unknown>;
  const bg = hex(r.bg);
  const surface = hex(r.surface);
  const text = hex(r.text);
  const accent = hex(r.accent);
  if (!bg || !surface || !text || !accent) return undefined;
  return {
    light: Boolean(r.light),
    bg,
    sidebar: hex(r.sidebar) ?? bg,
    surface,
    surfaceRaised: hex(r.surfaceRaised) ?? surface,
    surfaceHover: hex(r.surfaceHover) ?? hex(r.surfaceRaised) ?? surface,
    border: hex(r.border) ?? '#38383c',
    borderStrong: hex(r.borderStrong) ?? hex(r.border) ?? '#525256',
    text,
    muted: hex(r.muted) ?? text,
    accent,
    accentHover: hex(r.accentHover) ?? accent,
    accentText: hex(r.accentText) ?? '#000000',
    accentSecondary: hex(r.accentSecondary) ?? accent,
    ok: hex(r.ok) ?? accent,
    warn: hex(r.warn) ?? accent,
    bad: hex(r.bad) ?? '#f43f5e',
  };
}

export function themesEqual(a: ThemePalette | undefined, b: ThemePalette | undefined): boolean {
  if (a === b) return true;
  if (!a || !b) return false;
  return (
    a.light === b.light &&
    a.bg === b.bg &&
    a.sidebar === b.sidebar &&
    a.surface === b.surface &&
    a.surfaceRaised === b.surfaceRaised &&
    a.surfaceHover === b.surfaceHover &&
    a.border === b.border &&
    a.borderStrong === b.borderStrong &&
    a.text === b.text &&
    a.muted === b.muted &&
    a.accent === b.accent &&
    a.accentHover === b.accentHover &&
    a.accentText === b.accentText &&
    a.accentSecondary === b.accentSecondary &&
    a.ok === b.ok &&
    a.warn === b.warn &&
    a.bad === b.bad
  );
}

const TOKEN_VARS: Array<[string, keyof ThemePalette]> = [
  ['--bg', 'bg'],
  ['--sidebar', 'sidebar'],
  ['--surface', 'surface'],
  ['--surface-raised', 'surfaceRaised'],
  ['--surface-hover', 'surfaceHover'],
  ['--border', 'border'],
  ['--border-strong', 'borderStrong'],
  ['--text', 'text'],
  ['--text-2', 'muted'],
  ['--text-3', 'muted'],
  ['--accent', 'accent'],
  ['--accent-hover', 'accentHover'],
  ['--accent-2', 'accentSecondary'],
  ['--accent-text', 'accentText'],
  ['--ok', 'ok'],
  ['--warn', 'warn'],
  ['--bad', 'bad'],
];

/** Applies live Cascade theme tokens as CSS custom properties on `el`. */
export function applyTheme(el: HTMLElement | null | undefined, theme: ThemePalette | undefined): void {
  if (!el) return;
  if (!theme) {
    for (const [cssVar] of TOKEN_VARS) el.style.removeProperty(cssVar);
    el.style.removeProperty('color-scheme');
    return;
  }
  el.style.setProperty('color-scheme', theme.light ? 'light' : 'dark');
  for (const [cssVar, key] of TOKEN_VARS) {
    el.style.setProperty(cssVar, String(theme[key]));
  }
}
