import { beforeEach, describe, expect, it } from 'vitest';
import {
  capabilityAllowed,
  capabilityDenied,
  isUnsupportedError,
  markCapabilityDenied,
  normalizeCapabilities,
} from '../src/shared/capabilities';
import { normalizeState } from '../src/shared/settings';

describe('capability semantics', () => {
  it('keeps absent capabilities unknown/legacy instead of an empty denial', () => {
    expect(normalizeCapabilities(undefined)).toBeUndefined();
    expect(normalizeCapabilities('queue')).toBeUndefined();
    expect(normalizeCapabilities([])).toEqual([]);
    expect(normalizeCapabilities(['queue', 1, 'control'])).toEqual(['queue', 'control']);

    expect(capabilityAllowed(undefined, 'queue')).toBe(true);
    expect(capabilityDenied(undefined, 'queue')).toBe(false);
    expect(capabilityAllowed([], 'queue')).toBe(false);
    expect(capabilityDenied([], 'queue')).toBe(true);
    expect(capabilityAllowed(['queue'], 'queue')).toBe(true);
    expect(capabilityDenied(['queue'], 'control')).toBe(true);

    // Per-feature degradation applies even while legacy capabilities stay undefined.
    expect(capabilityAllowed(undefined, 'queue', ['resolveFolder'])).toBe(true);
    expect(capabilityDenied(undefined, 'queue', ['resolveFolder'])).toBe(false);
    expect(capabilityAllowed(undefined, 'resolveFolder', ['resolveFolder'])).toBe(false);
    expect(capabilityDenied(undefined, 'resolveFolder', ['resolveFolder'])).toBe(true);
    expect(capabilityDenied(['queue'], 'queue', ['queue'])).toBe(true);
  });

  it('preserves undefined vs explicit empty capabilities in persisted state', () => {
    expect(normalizeState({}).capabilities).toBeUndefined();
    expect(normalizeState({ capabilities: [] }).capabilities).toEqual([]);
    expect(normalizeState({ capabilities: ['queue'] }).capabilities).toEqual(['queue']);
    expect(normalizeState({ unsupportedFeatures: ['queue', 'queue', 1] }).unsupportedFeatures).toEqual(['queue']);
  });

  it('degrades a single feature without collapsing legacy capabilities', () => {
    expect(markCapabilityDenied(undefined, undefined, 'resolveFolder')).toEqual({
      capabilities: undefined,
      unsupportedFeatures: ['resolveFolder'],
    });
    expect(markCapabilityDenied(['queue', 'control'], undefined, 'resolveFolder')).toEqual({
      capabilities: ['queue', 'control'],
      unsupportedFeatures: ['resolveFolder'],
    });
    expect(markCapabilityDenied(['queue', 'control'], ['queue'], 'queue')).toEqual({
      capabilities: ['control'],
      unsupportedFeatures: ['queue'],
    });
  });

  it('recognizes only the unsupported error code', () => {
    expect(isUnsupportedError({ code: 'unsupported' })).toBe(true);
    expect(isUnsupportedError({ code: 'bad_request' })).toBe(false);
    expect(isUnsupportedError(undefined)).toBe(false);
  });
});

type Store = Record<string, unknown>;
let store: Store = {};
(globalThis as unknown as { chrome: unknown }).chrome = {
  runtime: { getManifest: () => ({ version: '1.0.0' }) },
  storage: {
    local: {
      get: async (key: string) => (key in store ? { [key]: store[key] } : {}),
      set: async (patch: Store) => {
        store = { ...store, ...patch };
      },
    },
    onChanged: { addListener: () => {} },
  },
};

const { applyAppSettings, getState, markCapabilityUnsupported, updateState } = await import('../src/background/state');

beforeEach(async () => {
  store = {};
  await updateState({ capabilities: undefined, unsupportedFeatures: undefined });
});

describe('app capability state updates', () => {
  it('keeps unknown state when hello has no capability list, and stores explicit lists including []', async () => {
    expect((await getState()).capabilities).toBeUndefined();
    await applyAppSettings(undefined, '1.0.0', false, undefined, undefined);
    expect((await getState()).capabilities).toBeUndefined();

    await applyAppSettings(undefined, '1.0.0', false, undefined, []);
    expect((await getState()).capabilities).toEqual([]);

    await applyAppSettings(undefined, '1.0.0', false, undefined, ['queue']);
    expect((await getState()).capabilities).toEqual(['queue']);

    // A legacy hello without capabilities must not erase an already-degraded explicit state.
    await applyAppSettings(undefined, '1.0.0', false, undefined, undefined);
    expect((await getState()).capabilities).toEqual(['queue']);
  });

  it('degrades an unsupported capability cleanly without collapsing legacy capabilities', async () => {
    await updateState({});
    await markCapabilityUnsupported('resolveFolder');
    let st = await getState();
    expect(st.capabilities).toBeUndefined();
    expect(st.unsupportedFeatures).toEqual(['resolveFolder']);
    expect(capabilityDenied(st.capabilities, 'resolveFolder', st.unsupportedFeatures)).toBe(true);
    expect(capabilityDenied(st.capabilities, 'queue', st.unsupportedFeatures)).toBe(false);

    // A repeated unsupported reply for the same feature is idempotent.
    await markCapabilityUnsupported('resolveFolder');
    expect((await getState()).unsupportedFeatures).toEqual(['resolveFolder']);

    await updateState({ capabilities: ['queue', 'control'], unsupportedFeatures: undefined });
    await markCapabilityUnsupported('queue');
    st = await getState();
    expect(st.capabilities).toEqual(['control']);
    expect(st.unsupportedFeatures).toEqual(['queue']);
    expect(capabilityDenied(st.capabilities, 'control', st.unsupportedFeatures)).toBe(false);

    // A legacy hello keeps both the explicit list/degradation; an explicit list that advertises a
    // feature again supersedes the stale degradation marker.
    await applyAppSettings(undefined, '1.0.0', false, undefined, undefined);
    expect((await getState()).capabilities).toEqual(['control']);
    await applyAppSettings(undefined, '1.0.0', false, undefined, ['queue', 'control']);
    st = await getState();
    expect(st.capabilities).toEqual(['queue', 'control']);
    expect(st.unsupportedFeatures).toBeUndefined();
  });
});
