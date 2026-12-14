import { describe, expect, it } from 'vitest';
import { FOLDER_HOSTS, isFolderUrl } from '../src/shared/folders';

describe('folder resolver URLs', () => {
  it('recognizes only supported hosts and supported provider paths', () => {
    expect(FOLDER_HOSTS).toContain('mediafire.com');
    expect(isFolderUrl('https://www.mediafire.com/folder/abc123')).toBe(true);
    expect(isFolderUrl('https://mediafire.com/folder/abc123/sub')).toBe(true);
    expect(isFolderUrl('https://www.mediafire.com/?abc1234567890')).toBe(true);
    expect(isFolderUrl('https://www.mediafire.com/file/abc123/file.zip')).toBe(false);
    expect(isFolderUrl('https://www.mediafire.com/')).toBe(false);

    expect(isFolderUrl('https://pixeldrain.com/l/abc123')).toBe(true);
    expect(isFolderUrl('https://pixeldrain.com/u/abc123')).toBe(true);
    expect(isFolderUrl('https://pixeldrain.com/file/abc123')).toBe(false);
    expect(isFolderUrl('https://pixeldrain.com/')).toBe(false);

    expect(isFolderUrl('https://gofile.io/d/abc123')).toBe(true);
    expect(isFolderUrl('https://gofile.io/')).toBe(false);
    expect(isFolderUrl('https://gofile.io/d')).toBe(false);

    expect(isFolderUrl('https://github.com/owner/repo/releases')).toBe(true);
    expect(isFolderUrl('https://github.com/owner/repo/releases/tag/v1.0')).toBe(true);
    expect(isFolderUrl('https://github.com/owner/repo/releases/download/v1/a.zip')).toBe(true);
    expect(isFolderUrl('https://github.com/owner/repo')).toBe(false);
    expect(isFolderUrl('https://github.com/owner/repo/archive/refs/heads/main.zip')).toBe(false);

    expect(isFolderUrl('https://archive.org/details/item')).toBe(true);
    expect(isFolderUrl('https://www.archive.org/download/item/file.txt')).toBe(true);
    expect(isFolderUrl('https://archive.org/search?q=x')).toBe(false);

    expect(isFolderUrl('https://huggingface.co/owner/repo/tree/main')).toBe(true);
    expect(isFolderUrl('https://huggingface.co/datasets/owner/repo/tree/main')).toBe(true);
    expect(isFolderUrl('https://huggingface.co/spaces/owner/repo/tree/main')).toBe(true);
    expect(isFolderUrl('https://huggingface.co/owner/repo')).toBe(false);

    expect(isFolderUrl('https://x.com/user/status/123')).toBe(true);
    expect(isFolderUrl('https://twitter.com/user/status/123/photo/1')).toBe(true);
    expect(isFolderUrl('https://x.com/user')).toBe(false);
    expect(isFolderUrl('https://x.com/home')).toBe(false);
    expect(isFolderUrl('https://x.com/user/status/not-a-number')).toBe(false);
  });

  it('rejects other hosts, bad URLs and non-http schemes', () => {
    expect(isFolderUrl('https://example.com/folder')).toBe(false);
    expect(isFolderUrl('https://notmediafire.com/folder')).toBe(false);
    expect(isFolderUrl('ftp://mediafire.com/folder')).toBe(false);
    expect(isFolderUrl('not a url')).toBe(false);
    expect(isFolderUrl(undefined)).toBe(false);
  });
});
