import { describe, expect, it } from 'vitest';
import {
  classifyQueueReply,
  nextQueueRetryDelay,
  QUEUE_POLL_MS,
  QUEUE_RETRY_MAX_MS,
  QUEUE_RETRY_MIN_MS,
  shouldPollQueue,
} from '../src/shared/queue-poll';

describe('popup queue poll recovery', () => {
  it('treats undefined and ordinary errors as transient, not unsupported', () => {
    expect(classifyQueueReply(undefined)).toBe('transient');
    expect(classifyQueueReply({ ok: false, code: 'timeout', error: 'timeout' })).toBe('transient');
    expect(classifyQueueReply({ ok: false, code: 'invalid_reply' })).toBe('transient');
    expect(classifyQueueReply({ ok: false, code: 'unsupported' })).toBe('unsupported');
  });

  it('returns ok only with a real queue payload', () => {
    expect(classifyQueueReply({ ok: true })).toBe('transient');
    expect(
      classifyQueueReply({
        ok: true,
        queue: { active: 0, queued: 0, completed: 0, failed: 0, totalSpeed: 0, items: [] },
      }),
    ).toBe('ok');
  });

  it('keeps retrying unavailable but hides unsupported queues', () => {
    expect(shouldPollQueue('unknown')).toBe(true);
    expect(shouldPollQueue('ok')).toBe(true);
    expect(shouldPollQueue('unavailable')).toBe(true);
    expect(shouldPollQueue('unsupported')).toBe(false);
  });

  it('backs off gradually and caps the retry delay', () => {
    let delay = QUEUE_POLL_MS;
    const seen: number[] = [];
    for (let i = 0; i < 10; i++) {
      delay = nextQueueRetryDelay(delay);
      seen.push(delay);
    }
    expect(seen[0]).toBeGreaterThanOrEqual(QUEUE_RETRY_MIN_MS);
    expect(seen[seen.length - 1]).toBe(QUEUE_RETRY_MAX_MS);
    expect(seen.every((d) => d >= QUEUE_RETRY_MIN_MS && d <= QUEUE_RETRY_MAX_MS)).toBe(true);
  });
});
