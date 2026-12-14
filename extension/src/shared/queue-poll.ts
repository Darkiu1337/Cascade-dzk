import type { QueueResult } from './messages';

export const QUEUE_POLL_MS = 1500;
export const QUEUE_RETRY_MIN_MS = 3000;
export const QUEUE_RETRY_MAX_MS = 15000;

export type QueueStatus = 'unknown' | 'ok' | 'unavailable' | 'unsupported';

/**
 * Classifies a queue poll reply:
 * - `ok` only when a queue payload arrived;
 * - `unsupported` when the background says the capability is missing (hide the section);
 * - `transient` for everything else, including `undefined` (extension restarting / message lost),
 *   so polling keeps retrying with backoff instead of giving up forever.
 */
export function classifyQueueReply(reply: QueueResult | undefined): 'ok' | 'unsupported' | 'transient' {
  if (reply?.ok && reply.queue) return 'ok';
  if (reply?.code === 'unsupported') return 'unsupported';
  return 'transient';
}

export function nextQueueRetryDelay(currentMs: number): number {
  return Math.min(QUEUE_RETRY_MAX_MS, Math.max(QUEUE_RETRY_MIN_MS, Math.round(currentMs * 1.5)));
}

export function shouldPollQueue(status: QueueStatus): boolean {
  return status !== 'unsupported';
}
