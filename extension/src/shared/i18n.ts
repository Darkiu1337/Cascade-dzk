import english from '../../static/_locales/en/messages.json';
import { api } from './api';

type Message = keyof typeof english;

export function t(key: Message, substitutions?: string | string[]): string {
  try {
    const localized = api?.i18n?.getMessage(key, substitutions);
    if (localized) return localized;
  } catch {
    // Content scripts outlive an extension reload; fall back to bundled English strings cleanly.
  }
  const values = typeof substitutions === 'string' ? [substitutions] : substitutions ?? [];
  return english[key].message.replace(/\$value(\d+)\$/g, (_, index: string) => values[Number(index) - 1] ?? '');
}

export function setDocumentLanguage(): void {
  try {
    const lang = api?.i18n?.getUILanguage()?.toLowerCase() ?? 'en';
    document.documentElement.lang = lang.startsWith('pt') ? 'pt-BR' : lang.startsWith('ja') ? 'ja' : 'en';
  } catch {
    document.documentElement.lang = 'en';
  }
}

export function localizeDocument(): void {
  setDocumentLanguage();
  for (const element of document.querySelectorAll<HTMLElement>('[data-i18n]')) {
    const key = element.dataset.i18n as Message;
    const markup = Array.from(element.children);
    if (!markup.length) {
      element.textContent = t(key);
      continue;
    }
    // Reinsert the existing <code> examples in the order specified by the translation.
    const tokens = markup.map((_, index) => `{code${index}}`);
    const parts = t(key, tokens).split(/(\{code\d+\})/);
    element.replaceChildren(...parts.map((part) => {
      const index = tokens.indexOf(part);
      return index === -1 ? part : markup[index]!.cloneNode(true);
    }));
  }
}
