import test from 'node:test';
import assert from 'node:assert/strict';
import {
  LANDSCAPE,
  PORTRAIT,
  installOrientationControl,
  lockModeFor,
  readOrientation,
  shouldRequestFullscreen,
  shouldShowRotateHint,
  supportsOrientationLock,
} from '../web/orientation.js';

function fakeScreen(opts = {}) {
  const listeners = [];
  const type = opts.type ?? 'portrait-primary';
  const orientation = {
    type,
    addEventListener: (_event, fn) => listeners.push(fn),
  };
  if ('lock' in opts) orientation.lock = opts.lock;
  else orientation.lock = async () => {};
  return { orientation, listeners, setOrientations: (next) => (orientation.type = next) };
}

function fakeButton() {
  const attrs = new Map();
  const label = { textContent: '' };
  return {
    attrs,
    label,
    dataset: {},
    title: '',
    onclick: null,
    querySelector: (sel) => (sel === '.btnLabel' ? label : null),
    setAttribute: (name, value) => attrs.set(name, String(value)),
    getAttribute: (name) => (attrs.has(name) ? attrs.get(name) : null),
  };
}

test('supportsOrientationLock only reports true when lock() exists', () => {
  assert.equal(supportsOrientationLock(fakeScreen()), true);
  assert.equal(supportsOrientationLock(fakeScreen({ lock: undefined })), false);
  assert.equal(supportsOrientationLock({ orientation: null }), false);
  assert.equal(supportsOrientationLock(null), false);
});

test('readOrientation prefers the orientation type and falls back to viewport size', () => {
  assert.equal(readOrientation(fakeScreen({ type: 'landscape-primary' }), 300, 700), LANDSCAPE);
  assert.equal(readOrientation(fakeScreen({ type: 'portrait-secondary' }), 900, 400), PORTRAIT);
  assert.equal(readOrientation(fakeScreen({ type: '' }), 900, 400), LANDSCAPE);
  assert.equal(readOrientation(fakeScreen({ type: '' }), 400, 900), PORTRAIT);
  assert.equal(readOrientation(null, 0, 0), null);
});

test('lockModeFor locks landscape or releases back to any', () => {
  assert.equal(lockModeFor(true), 'landscape');
  assert.equal(lockModeFor(false), 'any');
});

test('shouldRequestFullscreen only asks when the viewer can go fullscreen', () => {
  const viewer = { requestFullscreen: async () => {} };
  assert.equal(shouldRequestFullscreen({ fullscreenElement: null, fullscreenEnabled: true }, viewer), true);
  assert.equal(shouldRequestFullscreen({ fullscreenElement: viewer, fullscreenEnabled: true }, viewer), false);
  assert.equal(shouldRequestFullscreen({ fullscreenElement: null, fullscreenEnabled: false }, viewer), false);
  assert.equal(shouldRequestFullscreen({ fullscreenElement: null }, {}), false);
});

test('the rotate hint only appears once on browsers without an orientation lock', () => {
  assert.equal(shouldShowRotateHint(fakeScreen({ lock: undefined }), false), true);
  assert.equal(shouldShowRotateHint(fakeScreen({ lock: undefined }), true), false);
  assert.equal(shouldShowRotateHint(fakeScreen(), false), false);
});

test('the rotate button enters fullscreen, locks landscape, and unlocks on the second press', async () => {
  const locks = [];
  const screenObj = fakeScreen({ type: 'portrait-primary', lock: async (mode) => locks.push(mode) });
  const fullscreen = [];
  const viewer = { requestFullscreen: async () => fullscreen.push(true) };
  const button = fakeButton();
  const control = installOrientationControl({
    button,
    viewer,
    doc: { fullscreenElement: null, fullscreenEnabled: true, addEventListener: () => {} },
    screenObj,
    win: { innerWidth: 390, innerHeight: 844 },
    t: (key) => key,
  });

  assert.equal(control.isLandscape(), false);
  assert.equal(button.getAttribute('aria-pressed'), 'false');
  assert.equal(button.label.textContent, 'toolbar.rotate');

  await button.onclick();
  assert.deepEqual(fullscreen, [true]);
  assert.deepEqual(locks, ['landscape']);
  assert.equal(control.isLandscape(), true);
  assert.equal(button.getAttribute('aria-pressed'), 'true');
  assert.equal(button.getAttribute('aria-label'), 'toolbar.rotateExitAria');
  assert.equal(button.label.textContent, 'toolbar.exitLandscape');

  await button.onclick();
  assert.deepEqual(locks, ['landscape', 'any']);
  assert.equal(fullscreen.length, 1, 'unlocking does not ask for fullscreen again');
  assert.equal(control.isLandscape(), false);
  assert.equal(button.getAttribute('aria-pressed'), 'false');
});

test('unsupported browsers get fullscreen plus a single hint instead of a lock', async () => {
  const notes = [];
  const screenObj = fakeScreen({ lock: undefined });
  const fullscreen = [];
  const doc = { fullscreenElement: null, fullscreenEnabled: true, addEventListener: () => {} };
  const viewer = {
    requestFullscreen: async () => {
      fullscreen.push(true);
      doc.fullscreenElement = viewer;
    },
  };
  const button = fakeButton();
  const control = installOrientationControl({
    button,
    viewer,
    doc,
    screenObj,
    win: { innerWidth: 390, innerHeight: 844 },
    notify: (text) => notes.push(text),
    t: (key) => key,
  });

  await button.onclick();
  await button.onclick();
  assert.deepEqual(fullscreen, [true]);
  assert.deepEqual(notes, ['toolbar.rotateHint']);
  assert.equal(control.isLandscape(), false);
  assert.equal(button.getAttribute('aria-pressed'), 'false');
});

test('a failed lock keeps the button unpressed when the viewport stays portrait', async () => {
  const button = fakeButton();
  const screenObj = fakeScreen({
    type: 'portrait-primary',
    lock: async () => {
      throw new Error('not allowed');
    },
  });
  const control = installOrientationControl({
    button,
    viewer: { requestFullscreen: async () => {} },
    doc: { fullscreenElement: null, fullscreenEnabled: true, addEventListener: () => {} },
    screenObj,
    win: { innerWidth: 390, innerHeight: 844 },
    t: (key) => key,
  });
  await control.toggle();
  assert.equal(control.isLandscape(), false);
  assert.equal(button.getAttribute('aria-pressed'), 'false');
});

test('rotating back to portrait clears the pressed state after a successful lock', async () => {
  const screenObj = fakeScreen({ type: 'portrait-primary', lock: async (mode) => void mode });
  const listeners = screenObj.listeners;
  const button = fakeButton();
  const control = installOrientationControl({
    button,
    viewer: { requestFullscreen: async () => {} },
    doc: { fullscreenElement: null, fullscreenEnabled: true, addEventListener: () => {} },
    screenObj,
    win: { innerWidth: 390, innerHeight: 844 },
    t: (key) => key,
  });
  await control.toggle();
  assert.equal(control.isLandscape(), true);
  screenObj.orientation.type = 'landscape-primary';
  for (const fn of listeners) fn();
  assert.equal(control.isLandscape(), true);
  screenObj.orientation.type = 'portrait-primary';
  for (const fn of listeners) fn();
  assert.equal(control.isLandscape(), false);
  assert.equal(button.getAttribute('aria-pressed'), 'false');
});
