import test from 'node:test';
import assert from 'node:assert/strict';

// Minimal DOM stubs: the point of this harness is the wire frames the viewer emits,
// not rendering, so every element is an event sink.
class Sink {
  constructor(tag = 'div') {
    this.tagName = tag;
    this.style = {};
    this.dataset = {};
    this.children = [];
    this.listeners = new Map();
    this.clientHeight = 800;
    this.clientWidth = 1200;
    this.classList = { toggle() {}, add() {}, remove() {}, contains: () => false };
  }
  addEventListener(type, handler) {
    if (!this.listeners.has(type)) this.listeners.set(type, []);
    this.listeners.get(type).push(handler);
  }
  removeEventListener(type, handler) {
    const list = this.listeners.get(type) || [];
    const at = list.indexOf(handler);
    if (at >= 0) list.splice(at, 1);
  }
  emit(type, event = {}) {
    const payload = {
      type,
      target: this,
      currentTarget: this,
      preventDefault() {},
      stopPropagation() {},
      stopImmediatePropagation() {},
      getModifierState: () => false,
      ...event,
    };
    for (const handler of [...(this.listeners.get(type) || [])]) handler(payload);
  }
  append(...nodes) { this.children.push(...nodes); }
  contains(node) { return node === this; }
  focus() {}
  blur() {}
  setAttribute() {}
  getAttribute() { return null; }
  querySelector() { return null; }
  querySelectorAll() { return []; }
  getBoundingClientRect() { return { left: 0, top: 0, width: 1200, height: 800, right: 1200, bottom: 800 }; }
}

const windowStub = new Sink('window');
globalThis.window = windowStub;
globalThis.document = {
  createElement: (tag) => new Sink(tag),
  addEventListener() {},
  removeEventListener() {},
  getElementById: () => null,
  activeElement: null,
  body: null,
  documentElement: null,
  hidden: false,
};
Object.defineProperty(globalThis, 'navigator', {
  configurable: true,
  writable: true,
  value: {
    userAgent: 'Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0 Safari/537.36',
    platform: 'Win32',
    maxTouchPoints: 0,
    clipboard: { write: async () => {}, writeText: async () => {}, read: async () => '', readText: async () => '' },
  },
});

const { installInput } = await import('../web/input.js');

function harness({ swapCtrlCmd = false, swapFnWin = false, fnWinSource = null, hostPlatform = 'macos' } = {}) {
  const stage = new Sink('div');
  const softKeyboard = new Sink('input');
  const frames = [];
  const copyActions = [];
  const state = { swapCtrlCmd, swapFnWin, fnWinSource };
  const input = installInput({
    stage,
    zoom: { frame: { left: 0, top: 0, width: 1200, height: 800 }, viewport: { left: 0, top: 0, width: 1200, height: 800 } },
    touchViewer: false,
    touchCursor: new Sink('div'),
    softKeyboard,
    mode: () => 'mouse',
    getHost: () => ({ platform: hostPlatform, name: 'mac' }),
    getSwapCtrlCmd: () => state.swapCtrlCmd,
    getSwapFnWin: () => state.swapFnWin,
    getFnWinSource: () => state.fnWinSource,
    send: (frame) => { frames.push(frame); return true; },
    cancelPending: () => {},
    onBeforePaste: null,
    onRemoteClipboardAction: () => copyActions.push(true),
  });
  const press = (event, action = 'down') => stage.emit('key' + action, { repeat: false, ...event });
  return { input, frames, copyActions, state, stage, press };
}

const CTRL = { code: 'ControlLeft', key: 'Control', keyCode: 17, ctrlKey: true };
const WIN = { code: 'OSLeft', key: 'Meta', keyCode: 91, metaKey: true };
const FN = { code: 'Fn', key: 'Fn', keyCode: 0 };
const FN_NO_CODE = { code: '', key: 'Fn', keyCode: 0 };
const C = (mods = {}) => ({ code: 'KeyC', key: 'c', keyCode: 67, ...mods });

// What a Windows client reaches the macOS host with, for every toggle combination.
const MATRIX = [
  // swapCtrlCmd, swapFnWin, Ctrl, Fn, Win
  [false, false, ['ControlLeft', 2], ['Fn', 0], ['MetaLeft', 8]],
  [true, false, ['MetaLeft', 8], ['Fn', 0], ['ControlLeft', 2]],
  [false, true, ['ControlLeft', 2], ['MetaLeft', 8], ['Fn', 0]],
  [true, true, ['MetaLeft', 8], ['ControlLeft', 2], ['Fn', 0]],
];

for (const [swapCtrlCmd, swapFnWin, ctrl, fn, win] of MATRIX) {
  const label = `swapCtrlCmd=${swapCtrlCmd} swapFnWin=${swapFnWin}`;

  test(`Ctrl+C on a Windows client (${label})`, () => {
    const { frames, press } = harness({ swapCtrlCmd, swapFnWin });
    press(CTRL);
    press(C({ ctrlKey: true }));
    assert.deepEqual(frames.map((f) => [f.action, f.code, f.modifiers]), [
      ['down', ctrl[0], ctrl[1]],
      ['down', 'KeyC', ctrl[1]],
    ]);
  });

  test(`Fn+C on a Windows client (${label})`, () => {
    const { frames, press, copyActions } = harness({ swapCtrlCmd, swapFnWin });
    press(FN);
    press(C());
    assert.deepEqual(frames.map((f) => [f.action, f.code, f.modifiers]), [
      ['down', fn[0], fn[1]],
      ['down', 'KeyC', fn[1]],
    ]);
    // The host sees a copy shortcut, so the remote clipboard hook follows it.
    assert.equal(copyActions.length, swapFnWin ? 1 : 0);
  });

  test(`Windows key+C on a Windows client (${label})`, () => {
    const { frames, press } = harness({ swapCtrlCmd, swapFnWin });
    press(WIN);
    press(C({ metaKey: true }));
    assert.deepEqual(frames.map((f) => [f.action, f.code, f.modifiers]), [
      ['down', win[0], win[1]],
      ['down', 'KeyC', win[1]],
    ]);
    const up = harness({ swapCtrlCmd, swapFnWin });
    up.press(WIN);
    up.press(WIN, 'up');
    assert.deepEqual(up.frames.map((f) => [f.action, f.code, f.modifiers]), [
      ['down', win[0], win[1]],
      ['up', win[0], 0],
    ]);
  });
}

test('a laptop that reports fn without a code still reaches the swapped key', () => {
  const { frames, press } = harness({ swapFnWin: true });
  press(FN_NO_CODE);
  press(C());
  assert.deepEqual(frames.map((f) => [f.action, f.code, f.modifiers]), [
    ['down', 'MetaLeft', 8],
    ['down', 'KeyC', 8],
  ]);
  // Without the swap there is nothing to send: the browser gave no code away.
  const plain = harness();
  plain.press(FN_NO_CODE);
  assert.deepEqual(plain.frames, []);
});

test('a captured source key becomes the Command source even without a code', () => {
  const { frames, press, state } = harness({ swapFnWin: true });
  state.fnWinSource = { code: '', key: 'Undefined', keyCode: 255, location: 0 };
  press({ code: '', key: 'Undefined', keyCode: 255 });
  press(C());
  assert.deepEqual(frames.map((f) => [f.action, f.code, f.modifiers]), [
    ['down', 'MetaLeft', 8],
    ['down', 'KeyC', 8],
  ]);
  // With the Ctrl / Cmd swap on top it becomes Ctrl instead.
  const both = harness({ swapCtrlCmd: true, swapFnWin: true });
  both.state.fnWinSource = { code: 'ContextMenu', key: 'ContextMenu', keyCode: 93, location: 1 };
  both.press({ code: 'ContextMenu', key: 'ContextMenu', keyCode: 93, location: 1 });
  both.press(C());
  assert.deepEqual(both.frames.map((f) => [f.action, f.code, f.modifiers]), [
    ['down', 'ControlLeft', 2],
    ['down', 'KeyC', 2],
  ]);
});

test('releaseAll lifts every swapped modifier it opened', () => {
  for (const [swapCtrlCmd, swapFnWin, , , win] of MATRIX) {
    const { frames, press, input } = harness({ swapCtrlCmd, swapFnWin });
    press(WIN);
    frames.length = 0;
    input.releaseAll();
    assert.deepEqual(frames.map((f) => [f.action, f.code]), [['up', win[0]]], `swapCtrlCmd=${swapCtrlCmd} swapFnWin=${swapFnWin}`);
  }
});
