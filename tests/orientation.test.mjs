import test from 'node:test';
import assert from 'node:assert/strict';
import {
  LANDSCAPE,
  PORTRAIT,
  fullscreenElement,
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

function fakeDoc() {
  const doc = {
    fullscreenElement: null,
    fullscreenEnabled: true,
    events: [],
    listeners: {},
    addEventListener: (event, fn) => {
      doc.events.push(event);
      (doc.listeners[event] ??= []).push(fn);
    },
  };
  return doc;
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

test('unsupported browsers toggle fullscreen and explain auto-rotate once', async () => {
  const notes = [];
  const screenObj = fakeScreen({ lock: undefined });
  const calls = [];
  const doc = fakeDoc();
  const viewer = { requestFullscreen: async () => {
    calls.push('enter');
    doc.fullscreenElement = viewer;
  } };
  doc.exitFullscreen = async () => {
    calls.push('exit');
    doc.fullscreenElement = null;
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
  assert.deepEqual(calls, ['enter']);
  assert.deepEqual(notes, ['toolbar.rotateHint']);
  assert.equal(control.isLandscape(), true, 'fullscreen is the pressed state without a lock');
  assert.equal(button.getAttribute('aria-pressed'), 'true');
  assert.equal(button.label.textContent, 'toolbar.exitLandscape');
  assert.deepEqual(doc.events, ['fullscreenchange', 'webkitfullscreenchange']);

  // #full is hidden on touch layouts, so the same button has to leave fullscreen.
  await button.onclick();
  assert.deepEqual(calls, ['enter', 'exit']);
  assert.deepEqual(notes, ['toolbar.rotateHint'], 'the hint is only shown once');
  assert.equal(control.isLandscape(), false);
  assert.equal(button.getAttribute('aria-pressed'), 'false');
  assert.equal(button.label.textContent, 'toolbar.rotate');
});

test('leaving fullscreen unpresses the button because the lock goes with it', async () => {
  const screenObj = fakeScreen({ type: 'landscape-primary', lock: async (mode) => void mode });
  const doc = fakeDoc();
  doc.fullscreenElement = { id: 'viewer' };
  const button = fakeButton();
  const control = installOrientationControl({
    button,
    viewer: { requestFullscreen: async () => {} },
    doc,
    screenObj,
    win: { innerWidth: 844, innerHeight: 390 },
    t: (key) => key,
  });
  await control.toggle();
  assert.equal(control.isLandscape(), true);
  doc.fullscreenElement = null;
  for (const fn of doc.listeners.fullscreenchange) fn();
  assert.equal(control.isLandscape(), false);
  assert.equal(button.getAttribute('aria-pressed'), 'false');
});

test('the webkit-prefixed fullscreen API is used when the standard one is missing', async () => {
  const calls = [];
  const doc = { webkitFullscreenElement: null, webkitFullscreenEnabled: true, addEventListener: () => {} };
  const viewer = { webkitRequestFullscreen: () => {
    calls.push('enter');
    doc.webkitFullscreenElement = viewer;
  } };
  doc.webkitExitFullscreen = () => {
    calls.push('exit');
    doc.webkitFullscreenElement = null;
  };
  assert.equal(fullscreenElement(doc), null);
  assert.equal(shouldRequestFullscreen(doc, viewer), true, 'the prefixed request counts too');

  const disabled = { webkitFullscreenElement: null, webkitFullscreenEnabled: false };
  assert.equal(shouldRequestFullscreen(disabled, viewer), false);

  const screenObj = fakeScreen({ lock: undefined });
  const button = fakeButton();
  const control = installOrientationControl({
    button,
    viewer,
    doc,
    screenObj,
    win: { innerWidth: 390, innerHeight: 844 },
    notify: () => {},
    t: (key) => key,
  });
  await button.onclick();
  assert.deepEqual(calls, ['enter']);
  assert.equal(fullscreenElement(doc), viewer);
  assert.equal(control.isLandscape(), true);
  await button.onclick();
  assert.deepEqual(calls, ['enter', 'exit']);
  assert.equal(control.isLandscape(), false);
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
