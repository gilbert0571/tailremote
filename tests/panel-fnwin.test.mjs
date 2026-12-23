import test from 'node:test';
import assert from 'node:assert/strict';

// The point of this harness is which rows the Stream panel renders and how the
// capture button behaves, so elements are plain objects with a clickable handler.
class E {
  constructor(tag) {
    this.tagName = String(tag).toUpperCase();
    this.children = [];
    this.attrs = new Map();
    this.className = '';
    this.textContent = '';
    this.hidden = false;
    this.style = {};
    this.dataset = {};
  }
  append(...nodes) {
    for (const node of nodes) {
      node.parent = this;
      this.children.push(node);
    }
  }
  add(node) { this.append(node); }
  setAttribute(name, value) { this.attrs.set(name, String(value)); }
  getAttribute(name) { return this.attrs.has(name) ? this.attrs.get(name) : null; }
  get childElementCount() { return this.children.length; }
  all() { return this.children.flatMap((child) => (typeof child.all === 'function' ? [child, ...child.all()] : [child])); }
  matches(selector) {
    const [tag, css] = selector.includes('.') ? [selector.split('.')[0], selector.split('.')[1]] : [selector, ''];
    if (css && !this.className.split(/\s+/).includes(css)) return false;
    if (tag && this.tagName !== tag.toUpperCase()) return false;
    return Boolean(css) || Boolean(tag);
  }
  querySelectorAll(selector) {
    const parts = selector.trim().split(/\s+/);
    const target = parts[parts.length - 1];
    const ancestor = parts.length > 1 ? parts[0] : null;
    return this.all().filter((node) => {
      if (typeof node.matches !== 'function' || !node.matches(target)) return false;
      if (!ancestor) return true;
      for (let parent = node.parent; parent; parent = parent.parent) {
        if (typeof parent.matches === 'function' && parent.matches(ancestor)) return true;
      }
      return false;
    });
  }
  querySelector(selector) { return this.querySelectorAll(selector)[0] ?? null; }
  click(event = {}) { return this.onclick?.(event); }
}

const WINDOWS_UA =
  'Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0 Safari/537.36';
const MAC_UA =
  'Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0 Safari/537.36';

function setNavigator(ua, platform) {
  Object.defineProperty(globalThis, 'navigator', {
    configurable: true,
    writable: true,
    value: { userAgent: ua, platform, maxTouchPoints: 0 },
  });
}

setNavigator(WINDOWS_UA, 'Win32');
globalThis.window = {
  listeners: new Map(),
  addEventListener(type, handler) {
    if (!this.listeners.has(type)) this.listeners.set(type, []);
    this.listeners.get(type).push(handler);
  },
  removeEventListener(type, handler) {
    const list = this.listeners.get(type) || [];
    const at = list.indexOf(handler);
    if (at >= 0) list.splice(at, 1);
  },
  emit(type, event = {}) {
    for (const handler of [...(this.listeners.get(type) || [])]) handler({ type, ...event });
  },
  keyListenerCount: function () { return (this.listeners.get('keydown') || []).length; },
};
globalThis.document = {
  createElement: (tag) => new E(tag),
  visibilityState: 'visible',
};
globalThis.localStorage = { getItem: () => null, setItem() {}, removeItem() {} };
globalThis.Option = class Option {
  constructor(text, value) { this.text = text; this.value = value; }
};

const { t } = await import('../web/i18n.js');
const { renderStreamPanel } = await import('../web/panel-stream.js');

function harness({ swapCtrlCmd = false, swapFnWin = false, fnWinSource = null } = {}) {
  const state = { swapCtrlCmd, swapFnWin, fnWinSource };
  const toasts = [];
  const captured = [];
  const content = new E('div');
  const panel = { open: true };
  const api = {
    getHost: () => ({ platform: 'macos', codecs: [], name: 'studio' }),
    getDisplay: () => ({ hdr: false }),
    getPrefs: () => ({ fps: 60, codec: 'auto', hdr: false, hud: false, dataSaver: false, touch: 'mouse' }),
    getSwapCtrlCmd: () => state.swapCtrlCmd,
    setSwapCtrlCmd: (value) => { state.swapCtrlCmd = Boolean(value); },
    getSwapFnWin: () => state.swapFnWin,
    setSwapFnWin: (value) => { state.swapFnWin = Boolean(value); },
    getFnWinSource: () => state.fnWinSource,
    setFnWinSource: (source) => { state.fnWinSource = source; captured.push(source); },
    getCurrent: () => null,
    save() {},
    codecName: (mimeType) => String(mimeType || '').split('/').pop(),
    preference() {},
    setDataSaver() {},
    refreshHud() {},
    subscribeRtcStats: () => () => {},
    getLatestRtcStats: () => null,
    closePanel() {},
    showToast: (message) => toasts.push(message),
  };
  const handle = renderStreamPanel({ panel, content, touchViewer: false, input: {}, ...api });
  return { content, state, toasts, captured, handle };
}

function swapGroup(content, label) {
  return content.all().find((node) => node.getAttribute?.('aria-label') === label) ?? null;
}

function sourceRow(content) {
  return content.querySelectorAll('.field').find(
    (row) => row.children[0]?.textContent === t('panel.fnWinSource'),
  ) ?? null;
}

test('the Fn / Win row appears for a Windows client on a macOS host', () => {
  const { content } = harness();
  const group = swapGroup(content, t('panel.swapFnWin'));
  assert.ok(group, 'the advanced section should offer the Fn / Win swap');
  assert.deepEqual(group.children.map((button) => button.textContent), [t('panel.off'), t('panel.on')]);
  const row = sourceRow(content);
  assert.ok(row, 'the source key row is rendered next to it');
  assert.equal(row.querySelectorAll('button')[0].textContent, t('panel.fnWinCapture'));
  assert.equal(row.children[1].textContent, t('panel.fnWinSourceAuto'));
  // Both extra rows stay hidden until the swap is on.
  assert.equal(row.hidden, true);
});

test('the row disappears for a macOS client', () => {
  setNavigator(MAC_UA, 'MacIntel');
  try {
    const { content } = harness();
    assert.equal(swapGroup(content, t('panel.swapFnWin')), null);
    assert.equal(sourceRow(content), null);
    // Neither swap is offered for a mac client on a mac host.
    assert.equal(swapGroup(content, t('panel.swapCtrlCmd')), null);
  } finally {
    setNavigator(WINDOWS_UA, 'Win32');
  }
});

test('turning the swap on reveals the hint and the source row', () => {
  const { content, state } = harness();
  const group = swapGroup(content, t('panel.swapFnWin'));
  group.children[1].click();
  assert.equal(state.swapFnWin, true);
  // The two toggles stay independent: this one does not touch the other.
  assert.equal(state.swapCtrlCmd, false);
  assert.equal(sourceRow(content).hidden, false);
  const hint = content.all().find((node) => node.className === 'fieldHint');
  assert.equal(hint.hidden, false);
  group.children[0].click();
  assert.equal(state.swapFnWin, false);
  assert.equal(sourceRow(content).hidden, true);
  assert.equal(hint.hidden, true);
});

test('detecting the Fn key stores what the browser reported', () => {
  const { content, state, captured } = harness();
  swapGroup(content, t('panel.swapFnWin')).children[1].click();
  const row = sourceRow(content);
  const button = row.querySelectorAll('button')[0];
  button.click();
  assert.equal(button.textContent, t('panel.fnWinCaptureArmed'));
  // Plain modifiers are never the source key.
  globalThis.window.emit('keydown', { code: 'ShiftLeft', key: 'Shift', keyCode: 16, location: 1 });
  assert.equal(captured.length, 0);
  assert.equal(button.textContent, t('panel.fnWinCaptureArmed'));
  // Laptops that report no code are matched by their legacy keyCode.
  globalThis.window.emit('keydown', { code: '', key: 'Undefined', keyCode: 255, location: 0 });
  assert.equal(captured.length, 1);
  assert.deepEqual(captured[0], { code: '', key: 'Undefined', keyCode: 255, location: null });
  assert.equal(state.fnWinSource.keyCode, 255);
  assert.equal(button.textContent, t('panel.fnWinCapture'));
  assert.equal(row.children[1].textContent, t('panel.fnWinSourceDetected', { key: 'Undefined' }));
  assert.equal(globalThis.window.keyListenerCount(), 0);
});

test('a second click cancels the capture and a miss explains itself', (t2) => {
  t2.mock.timers.enable({ apis: ['setTimeout'] });
  const { content, toasts } = harness();
  swapGroup(content, t('panel.swapFnWin')).children[1].click();
  const button = sourceRow(content).querySelectorAll('button')[0];
  button.click();
  button.click();
  assert.equal(button.textContent, t('panel.fnWinCapture'));
  assert.equal(globalThis.window.keyListenerCount(), 0);
  button.click();
  assert.equal(globalThis.window.keyListenerCount(), 1);
  t2.mock.timers.tick(6000);
  assert.deepEqual(toasts, [t('panel.fnWinCaptureMiss')]);
  assert.equal(button.textContent, t('panel.fnWinCapture'));
  assert.equal(globalThis.window.keyListenerCount(), 0);
});
