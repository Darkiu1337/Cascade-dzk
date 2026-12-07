/** Styles for Cascade's in-page floating video button (Shadow DOM isolated).
 *  Dynamically inherits Cascade's live theme tokens (--surface, --accent, etc.)
 *  with Cascade Midnight fallbacks when disconnected. */
export const VIDEO_BUTTON_CSS = `
:host { all: initial; }
* { box-sizing: border-box; }
.wrap {
  position: fixed; top: 0; left: 0;
  font: 500 12px/1.25 "Adwaita Sans", "Inter", ui-sans-serif, system-ui, -apple-system, sans-serif;
  color: var(--text, #eef2ff);
  opacity: 0; transform: translate3d(var(--x, 0px), var(--y, 0px), 0) scale(.96);
  transform-origin: top right;
  transition: opacity .12s ease, transform .12s cubic-bezier(.2, .8, .2, 1);
  pointer-events: none;
  -webkit-font-smoothing: antialiased;
}
.wrap.show { opacity: 1; transform: translate3d(var(--x, 0px), var(--y, 0px), 0) scale(1); }
.wrap.show .pill, .wrap.show .dismiss, .wrap.show .menu { pointer-events: auto; }
.controls { display: flex; align-items: center; gap: 4px; }
.glass {
  background: var(--surface, #151927);
  border: 1px solid var(--border, #28304a);
  box-shadow: 0 8px 24px rgba(5, 7, 14, .48);
}
.pill {
  display: inline-flex; align-items: center; gap: 7px;
  height: 30px; padding: 0 9px 0 8px; border-radius: 6px;
  cursor: pointer; color: inherit; font: inherit;
  outline: none; user-select: none; white-space: nowrap;
  transition: background .09s ease, border-color .09s ease;
}
.dismiss {
  display: inline-grid; place-items: center;
  width: 30px; height: 30px; padding: 0; border-radius: 6px;
  color: var(--text-2, #8f98b8); cursor: pointer;
  transition: background .09s ease, border-color .09s ease, color .09s ease;
}
.pill:hover, .pill[aria-expanded="true"], .dismiss:hover {
  border-color: var(--border-strong, #394466);
  background: var(--surface-raised, #1c2133);
  color: var(--text, #eef2ff);
}
.pill[aria-expanded="true"] { border-color: var(--accent, #38bdf8); }
.pill:focus-visible, .dismiss:focus-visible { outline: 2px solid var(--accent, #38bdf8); outline-offset: 2px; }
.pill .label { font-weight: 600; }
.pill .chev { color: var(--text-2, #8f98b8); display: inline-flex; transition: transform .12s ease; }
.pill[aria-expanded="true"] .chev { transform: rotate(180deg); color: var(--accent, #38bdf8); }
.pill.done { border-color: var(--ok, #34d399); color: var(--ok, #34d399); }
.pill.err { border-color: var(--bad, #f43f5e); color: var(--bad, #f43f5e); }
.cascade-mark { display: block; }
.menu {
  position: absolute; left: var(--menu-x); top: calc(100% + 5px);
  width: var(--menu-width); max-height: var(--menu-height); overflow: auto;
  border-radius: 8px; padding: 5px;
  border-color: var(--border-strong, #394466);
  display: none;
  scrollbar-width: thin; scrollbar-color: var(--border-strong, #394466) transparent;
}
.menu::before {
  content: "";
  display: block;
  height: 2px;
  margin: -5px 6px 5px;
  border-radius: 1px;
  background: linear-gradient(90deg, transparent, var(--accent, #38bdf8) 20%, var(--accent-2, #a78bfa) 80%, transparent);
}
.menu.open { display: block; animation: pop .1s ease-out; }
.menu.up { top: auto; bottom: calc(100% + 5px); }
@keyframes pop { from { opacity: 0; transform: translateY(-3px); } to { opacity: 1; transform: none; } }
.head {
  display: flex; align-items: center; gap: 8px;
  padding: 5px 8px 8px;
  border-bottom: 1px solid var(--border, #28304a);
  margin-bottom: 4px;
}
.head .t { flex: 1; min-width: 0; font-weight: 600; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
.head .src { font-size: 10px; text-transform: uppercase; letter-spacing: .08em; color: var(--text-2, #8f98b8); }
.group { padding: 7px 8px 3px; font-size: 10px; font-weight: 600; text-transform: uppercase; letter-spacing: .08em; color: var(--text-2, #8f98b8); }
.item {
  display: flex; align-items: center; gap: 9px; width: 100%;
  padding: 7px 8px; border: 0; border-radius: 6px; background: transparent;
  color: inherit; font: inherit; text-align: left; cursor: pointer;
  transition: background .08s ease;
}
.item:hover, .item:focus-visible { background: var(--surface-hover, #252c42); outline: none; }
.item .ic { flex: none; display: inline-flex; color: var(--accent, #38bdf8); }
.item .tx { flex: 1; min-width: 0; }
.item .l { display: block; font-weight: 500; white-space: nowrap; overflow: hidden; text-overflow: ellipsis; }
.item .d { display: block; margin-top: 1px; font-size: 10.5px; color: var(--text-2, #8f98b8); white-space: nowrap; overflow: hidden; text-overflow: ellipsis; }
.item .go { opacity: 0; color: var(--accent, #38bdf8); display: inline-flex; transition: opacity .09s; }
.item:hover .go { opacity: 1; }
.note { margin: 4px; padding: 7px 9px; border-radius: 6px; font-size: 11px; line-height: 1.4; color: var(--warn, #fbbf24); background: color-mix(in srgb, var(--warn, #fbbf24) 12%, transparent); border: 1px solid color-mix(in srgb, var(--warn, #fbbf24) 32%, transparent); }
.empty, .loading { padding: 12px 10px; color: var(--text-2, #8f98b8); display: flex; align-items: center; gap: 9px; }
.spin { width: 15px; height: 15px; border-radius: 50%; border: 2px solid var(--border, #28304a); border-top-color: var(--accent, #38bdf8); animation: r .65s linear infinite; }
@keyframes r { to { transform: rotate(360deg); } }
/* Compact mode: small Cascade icon button; dismiss badge appears on hover. */
.wrap.compact .controls { position: relative; }
.wrap.compact .pill { width: 32px; height: 32px; padding: 0; gap: 0; justify-content: center; border-radius: 8px; }
.wrap.compact .pill .label, .wrap.compact .pill .chev { display: none; }
.wrap.compact .cascade-mark { width: 18px; height: 18px; }
.wrap.compact .dismiss {
  position: absolute; top: -6px; left: -6px; width: 18px; height: 18px; border-radius: 50%;
  opacity: 0; transform: scale(.7); transition: opacity .1s ease, transform .1s ease;
}
.wrap.compact .dismiss svg { width: 10px; height: 10px; }
.wrap.compact .controls:hover .dismiss, .wrap.compact .dismiss:focus-visible { opacity: 1; transform: none; }
.wrap.compact .pill.done { border-color: var(--ok, #34d399); }
.wrap.compact .pill.err { border-color: var(--bad, #f43f5e); }
@media (prefers-reduced-motion: reduce) { .wrap, .menu.open { transition: none; animation: none; } }
`;
