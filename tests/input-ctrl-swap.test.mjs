import test from 'node:test';
import assert from 'node:assert/strict';
import {
  ctrlSwapModBits,
  modifierBits,
  wireKeyCode,
} from '../web/input-soft-keyboard.js';
import { installInput } from '../web/input.js';

const SHIFT = modifierBits.ShiftLeft;
const CTRL = modifierBits.ControlLeft;
const ALT = modifierBits.AltLeft;
const META = modifierBits.MetaLeft;

// ---- pure helpers -------------------------------------------------------

test('wireKeyCode keeps both Ctrl keys when the swap is off and renames the Windows logo key', () => {
  const codes = ['ControlLeft', 'ControlRight', 'OSLeft', 'OSRight', 'MetaLeft', 'MetaRight', 'KeyC'];
  assert.deepEqual(codes.map((c) => wireKeyCode(c, false)), [
    'ControlLeft', 'ControlRight', 'MetaLeft', 'MetaRight', 'MetaLeft', 'MetaRight', 'KeyC',
  ]);
});

test('wireKeyCode with the swap on: LCtrl -> Cmd, Cmd -> LCtrl, Win -> Ctrl, RCtrl untouched', () => {
  assert.equal(wireKeyCode('ControlLeft', true), 'MetaLeft');
  assert.equal(wireKeyCode('ControlRight', true), 'ControlRight');
  assert.equal(wireKeyCode('OSLeft', true), 'ControlLeft');
  assert.equal(wireKeyCode('OSRight', true), 'ControlRight');
  assert.equal(wireKeyCode('MetaLeft', true), 'ControlLeft');
  assert.equal(wireKeyCode('MetaRight', true), 'ControlRight');
  assert.equal(wireKeyCode('KeyC', true), 'KeyC');
});

test('ctrlSwapModBits hands the Ctrl bit to Cmd only for the left Ctrl', () => {
  assert.equal(ctrlSwapModBits(CTRL, false), META);
  assert.equal(ctrlSwapModBits(CTRL, true), CTRL);
  assert.equal(ctrlSwapModBits(META, false), CTRL);
  assert.equal(ctrlSwapModBits(META, true), CTRL);
  const others = SHIFT | ALT | 16;
  assert.equal(ctrlSwapModBits(others | CTRL, false), others | META);
  assert.equal(ctrlSwapModBits(others | CTRL, true), others | CTRL);
  assert.equal(ctrlSwapModBits(others | META, false), others | CTRL);
  assert.equal(ctrlSwapModBits(others, false), others);
});

// ---- end to end through installInput ------------------------------------

function makeSink() {
  const listeners = new Map();
  const add = (type, fn) => {
    if (!listeners.has(type)) listeners.set(type, []);
    listeners.get(type).push(fn);
  };
  const makeEl = (name) => ({
    name,
    hidden: false,
    tabIndex: 0,
    contentEditable: 'false',
    textContent: '',
    style: { cssText: '', setProperty() {} },
    children: [],
    classList: { add() {}, remove() {}, toggle() {}, contains: () => false },
    append(...nodes) { this.children.push(...nodes); },
    appendChild(node) { this.children.push(node); },
    remove() {},
    setAttribute() {},
    getAttribute() { return null; },
    removeAttribute() {},
    addEventListener: add,
    removeEventListener() {},
    focus() { sink.document.activeElement = this; },
    blur() {},
    contains(node) { return node === this; },
    closest() { return null; },
    matches() { return false; },
    querySelector() { return null; },
    querySelectorAll() { return []; },
    getBoundingClientRect() {
      return { left: 0, top: 0, right: 1280, bottom: 720, width: 1280, height: 720 };
    },
    getClientRects() { return []; },
    dispatchEvent(event) {
      event.target = event.target || this;
      event.currentTarget = this;
      for (const fn of listeners.get(event.type) || []) fn(event);
      return !event.defaultPrevented;
    },
  });
  const stage = makeEl('stage');
  const sink = {
    stage,
    document: {
      activeElement: stage,
      hidden: false,
      body: makeEl('body'),
      documentElement: makeEl('html'),
      getElementById: () => null,
      querySelector: () => null,
      querySelectorAll: () => [],
      createElement: (tag) => makeEl(tag),
      addEventListener: (type, fn) => add(type, fn),
      removeEventListener() {},
    },
    window: {
      addEventListener: (type, fn) => add(type, fn),
      removeEventListener() {},
      matchMedia: () => ({ matches: false, addEventListener() {}, addListener() {} }),
      visualViewport: null,
      devicePixelRatio: 2,
    },
    fire(type, init) {
      const event = {
        type,
        bubbles: true,
        cancelable: true,
        defaultPrevented: false,
        repeat: false,
        location: 1,
        shiftKey: false,
        ctrlKey: false,
        altKey: false,
        metaKey: false,
        getModifierState: () => false,
        preventDefault() { this.defaultPrevented = true; },
        stopPropagation() {},
        ...init,
      };
      stage.dispatchEvent(event);
      return event;
    },
  };
  sink.makeEl = makeEl;
  return sink;
}

const MOD_KEYS = {
  ControlLeft: { code: 'ControlLeft', key: 'Control', keyCode: 17, location: 1, ctrlKey: true },
  ControlRight: { code: 'ControlRight', key: 'Control', keyCode: 17, location: 2, ctrlKey: true },
  OSLeft: { code: 'OSLeft', key: 'Meta', keyCode: 91, location: 1, metaKey: true },
  OSRight: { code: 'OSRight', key: 'Meta', keyCode: 92, location: 2, metaKey: true },
};

function pressKey(sink, modInit) {
  sink.fire('keydown', modInit);
  sink.fire('keyup', { ...modInit, ctrlKey: false, metaKey: false });
}

function pressChord(sink, modInit, heldFlag) {
  sink.fire('keydown', modInit);
  sink.fire('keydown', {
    code: 'KeyC', key: 'c', keyCode: 67, location: 1, [heldFlag]: true,
  });
  sink.fire('keyup', { code: 'KeyC', key: 'c', keyCode: 67, location: 1 });
  sink.fire('keyup', { ...modInit, ctrlKey: false, metaKey: false });
}

function setupSession() {
  const sink = makeSink();
  globalThis.document = sink.document;
  globalThis.window = sink.window;
  Object.defineProperty(globalThis, 'navigator', {
    configurable: true,
    value: {
      platform: 'Win32',
      userAgent: 'Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 Chrome/120 Safari/537.36',
    },
  });
  const frames = [];
  const copyActions = [];
  const swap = { on: false };
  const zoom = {
    frame: null,
    viewport: { width: 1280, height: 720 },
    scale: 1,
    keyboardInset: 0,
    isZoomed: false,
    panBy() {},
    zoomAt() {},
    settle() {},
    stopSettle() {},
    reset() {},
  };
  installInput({
    stage: sink.stage,
    zoom,
    touchViewer: false,
    touchCursor: null,
    softKeyboard: sink.makeEl('softKeyboard'),
    send: (event) => {
      if (event?.type === 'key') frames.push([event.action, event.code, event.modifiers]);
      return true;
    },
    cancelPending: () => {},
    mode: 'view',
    getHost: () => ({ platform: 'macos', codecs: [] }),
    getSwapCtrlCmd: () => swap.on,
    onRemoteClipboardAction: () => copyActions.push('copy'),
  });
  return { sink, frames, copyActions, swap, reset: () => { frames.length = 0; copyActions.length = 0; } };
}

test('swap off: LCtrl, RCtrl and the Windows logo key each reach the host as themselves', () => {
  const s = setupSession();
  const cases = [
    ['ControlLeft', [
      ['down', 'ControlLeft', 2], ['down', 'KeyC', 2], ['up', 'KeyC', 2], ['up', 'ControlLeft', 0]]],
    ['ControlRight', [
      ['down', 'ControlRight', 2], ['down', 'KeyC', 2], ['up', 'KeyC', 2], ['up', 'ControlRight', 0]]],
    ['OSLeft', [
      ['down', 'MetaLeft', 8], ['down', 'KeyC', 8], ['up', 'KeyC', 8], ['up', 'MetaLeft', 0]]],
    ['OSRight', [
      ['down', 'MetaRight', 8], ['down', 'KeyC', 8], ['up', 'KeyC', 8], ['up', 'MetaRight', 0]]],
  ];
  for (const [code, expected] of cases) {
    s.reset();
    pressChord(s.sink, MOD_KEYS[code], code.startsWith('Control') ? 'ctrlKey' : 'metaKey');
    assert.deepEqual(s.frames, expected, `swap off, ${code}`);
  }
});

test('swap on: LCtrl sends Cmd, the Windows key sends Ctrl, RCtrl stays Ctrl', () => {
  const s = setupSession();
  s.swap.on = true;
  const cases = [
    ['ControlLeft', [
      ['down', 'MetaLeft', 8], ['down', 'KeyC', 8], ['up', 'KeyC', 8], ['up', 'MetaLeft', 0]]],
    ['ControlRight', [
      ['down', 'ControlRight', 2], ['down', 'KeyC', 2], ['up', 'KeyC', 2], ['up', 'ControlRight', 0]]],
    ['OSLeft', [
      ['down', 'ControlLeft', 2], ['down', 'KeyC', 2], ['up', 'KeyC', 2], ['up', 'ControlLeft', 0]]],
    ['OSRight', [
      ['down', 'ControlRight', 2], ['down', 'KeyC', 2], ['up', 'KeyC', 2], ['up', 'ControlRight', 0]]],
  ];
  for (const [code, expected] of cases) {
    s.reset();
    pressChord(s.sink, MOD_KEYS[code], code.startsWith('Control') ? 'ctrlKey' : 'metaKey');
    assert.deepEqual(s.frames, expected, `swap on, ${code}`);
  }
});

test('swap on: a lone right Ctrl held with the Windows key still reports the Ctrl bit', () => {
  const s = setupSession();
  s.swap.on = true;
  pressKey(s.sink, MOD_KEYS.OSLeft);
  s.reset();
  s.sink.fire('keydown', MOD_KEYS.ControlRight);
  s.sink.fire('keydown', { code: 'KeyC', key: 'c', keyCode: 67, location: 1, ctrlKey: true });
  assert.deepEqual(s.frames, [
    ['down', 'ControlRight', 2], ['down', 'KeyC', 2],
  ]);
});

test('swap on: left Ctrl wins when both Ctrl keys are held', () => {
  const s = setupSession();
  s.swap.on = true;
  s.sink.fire('keydown', MOD_KEYS.ControlRight);
  s.sink.fire('keydown', MOD_KEYS.ControlLeft);
  s.reset();
  s.sink.fire('keydown', { code: 'KeyC', key: 'c', keyCode: 67, location: 1, ctrlKey: true });
  assert.deepEqual(s.frames, [['down', 'KeyC', 8 | 2]]);
});

test('Ctrl+C copies through the remote clipboard hook in both switch states', () => {
  for (const swap of [false, true]) {
    const s = setupSession();
    s.swap.on = swap;
    pressChord(s.sink, MOD_KEYS.ControlLeft, 'ctrlKey');
    assert.deepEqual(s.copyActions, ['copy'], `swap ${swap}`);
  }
});
