import { describe, expect, it } from 'vitest';
import { VIDEO_BUTTON_CSS } from '../src/content/styles';
import {
  PROTOCOL_VERSION,
  type ControlRequest,
  type DiagnosticsReply,
  type DiagnosticsRequest,
  type HelloReply,
  type QueueReply,
  type QueueRequest,
  type RefreshCookiesRequest,
  type ResolveFolderReply,
  type ResolveFolderRequest,
} from '../src/shared/protocol';

describe('protocol additions', () => {
  it('models the optional hello capabilities and app version', () => {
    const hello: HelloReply = {
      ok: true,
      app: { name: 'Cascade', version: '1.2.3' },
      capabilities: ['queue', 'control', 'resolveFolder', 'diagnostics', 'refreshCookies'],
    };
    expect(PROTOCOL_VERSION).toBe(1);
    expect(hello.app.version).toBe('1.2.3');
    expect(hello.capabilities).toContain('resolveFolder');
  });

  it('models queue, control, resolver, diagnostics and cookie refresh messages', () => {
    const queueRequest: QueueRequest = { type: 'queue' };
    const queueReply: QueueReply = {
      ok: true,
      queue: {
        active: 1,
        queued: 2,
        completed: 3,
        failed: 1,
        totalSpeed: 1024,
        items: [
          {
            id: 'dl-1',
            name: 'archive.zip',
            status: 'downloading',
            received: 512,
            size: 1024,
            speed: 256,
            kind: 'archive',
          },
          {
            id: 'dl-2',
            name: 'private.zip',
            status: 'failed',
            received: 0,
            size: 0,
            speed: 0,
            kind: 'file',
            error: 'login required',
            errorCode: 'auth_expired',
            url: 'https://example.com/private.zip',
            finalUrl: 'https://cdn.example.com/private.zip',
            pageUrl: 'https://example.com/account',
            incognito: true,
          },
        ],
      },
    };
    const control: ControlRequest = { type: 'control', action: 'pause', id: 'dl-1' };
    const resolve: ResolveFolderRequest = {
      type: 'resolveFolder',
      url: 'https://www.mediafire.com/folder/abc',
      cookies: 'session=1',
      userAgent: 'Mozilla/5.0',
    };
    const resolveReply: ResolveFolderReply = { ok: true, accepted: true, message: 'queued' };
    const diagnosticsRequest: DiagnosticsRequest = { type: 'diagnostics' };
    const diagnosticsReply: DiagnosticsReply = {
      ok: true,
      app: { name: 'Cascade', version: '1.2.3' },
      protocol: 1,
      host: { name: 'cascade-native-host', version: '1.0.0' },
      browserHostInstalled: true,
      extensionVersion: '1.0.0',
      browser: 'chrome',
    };
    const refresh: RefreshCookiesRequest = {
      type: 'refreshCookies',
      id: 'dl-2',
      cookies: 'session=2',
      finalUrlCookies: 'cdn=3',
    };
    expect(queueRequest.type).toBe('queue');
    expect(queueReply.queue.items[1]?.errorCode).toBe('auth_expired');
    expect(queueReply.queue.items[1]?.url).toContain('private.zip');
    expect(queueReply.queue.items[1]?.finalUrl).toContain('cdn.example.com');
    expect(queueReply.queue.items[1]?.pageUrl).toContain('account');
    expect(queueReply.queue.items[1]?.incognito).toBe(true);
    expect(control.action).toBe('pause');
    expect(resolve.url).toContain('mediafire.com');
    expect(resolveReply.accepted).toBe(true);
    expect(diagnosticsRequest.type).toBe('diagnostics');
    expect(diagnosticsReply.browserHostInstalled).toBe(true);
    expect(refresh.finalUrlCookies).toBe('cdn=3');
  });
});

describe('visual theme strips', () => {
  it('uses a flat accent strip for the in-page video menu (no gradient)', () => {
    expect(VIDEO_BUTTON_CSS).toContain('background: var(--accent, #38bdf8);');
    expect(VIDEO_BUTTON_CSS).not.toContain('linear-gradient');
  });
});
