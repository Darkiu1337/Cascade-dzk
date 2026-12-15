import { beforeEach, describe, expect, it, vi } from 'vitest';

const action = {
  setBadgeText: vi.fn(async (_details: { text: string }) => {}),
  setBadgeBackgroundColor: vi.fn(async (_details: { color: string }) => {}),
  setTitle: vi.fn(async (_details: { title: string }) => {}),
};

(globalThis as unknown as { chrome: unknown }).chrome = {
  action,
  runtime: { getManifest: () => ({ version: '1.0.0' }) },
};

const { reflectConnection, setActiveCount, showUnreachable } = await import('../src/background/badge');

beforeEach(() => {
  setActiveCount(0);
  showUnreachable(false);
  vi.clearAllMocks();
});

describe('toolbar badge', () => {
  it('shows the active download count and clears it at zero', () => {
    setActiveCount(2);
    expect(action.setBadgeText).toHaveBeenLastCalledWith({ text: '2' });
    setActiveCount(0);
    expect(action.setBadgeText).toHaveBeenLastCalledWith({ text: '' });
  });

  it('keeps the unreachable ! badge until the connection recovers', () => {
    setActiveCount(3);
    showUnreachable(true, 'not reachable');
    expect(action.setBadgeText).toHaveBeenLastCalledWith({ text: '!' });
    setActiveCount(0);
    expect(action.setBadgeText).toHaveBeenLastCalledWith({ text: '!' });
    reflectConnection({ state: 'connected' });
    expect(action.setBadgeText).toHaveBeenLastCalledWith({ text: '' });

    setActiveCount(4);
    showUnreachable(true, 'missing');
    reflectConnection({ state: 'connected' });
    expect(action.setBadgeText).toHaveBeenLastCalledWith({ text: '4' });
  });

  it('shows ! when the native host is missing', () => {
    reflectConnection({ state: 'host_missing' });
    expect(action.setBadgeText).toHaveBeenLastCalledWith({ text: '!' });
  });

  it('clears the active count badge on disconnect/app_down/error', () => {
    setActiveCount(5);
    expect(action.setBadgeText).toHaveBeenLastCalledWith({ text: '5' });

    reflectConnection({ state: 'app_down' });
    expect(action.setBadgeText).toHaveBeenLastCalledWith({ text: '' });

    reflectConnection({ state: 'connected' });
    expect(action.setBadgeText).toHaveBeenLastCalledWith({ text: '' });

    setActiveCount(3);
    reflectConnection({ state: 'error' });
    expect(action.setBadgeText).toHaveBeenLastCalledWith({ text: '' });
    reflectConnection({ state: 'connected' });
    expect(action.setBadgeText).toHaveBeenLastCalledWith({ text: '' });
  });

  it('clears a previous ! badge when connection recovers even with active downloads', () => {
    setActiveCount(2);
    showUnreachable(true, 'menu failed');
    expect(action.setBadgeText).toHaveBeenLastCalledWith({ text: '!' });
    reflectConnection({ state: 'connected' });
    expect(action.setBadgeText).toHaveBeenLastCalledWith({ text: '2' });
  });

  it('retries the badge update after an API failure instead of caching it as applied', async () => {
    action.setBadgeText.mockRejectedValueOnce(new Error('api unavailable'));
    setActiveCount(2);
    await new Promise((resolve) => setTimeout(resolve, 0));
    setActiveCount(2);
    expect(action.setBadgeText).toHaveBeenCalledTimes(2);
  });
});
