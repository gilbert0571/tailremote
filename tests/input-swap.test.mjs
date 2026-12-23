import test from 'node:test';
import assert from 'node:assert/strict';
import {
  canSwapCtrlCmd,
  canSwapFnWin,
  clearLogoModBits,
  describeKeySource,
  fnWinCodes,
  logoCodes,
  matchesKeySource,
  swapCodes,
  swapModBits,
  wireKeyCode,
  wireModFlags,
} from '../web/input-soft-keyboard.js';

function withNavigator(ua, plat, fn) {
  const previous = Object.getOwnPropertyDescriptor(globalThis, 'navigator');
  Object.defineProperty(globalThis, 'navigator', {
    value: { userAgent: ua, platform: plat },
    configurable: true,
    writable: true,
  });
  try {
    return fn();
  } finally {
    if (previous) Object.defineProperty(globalThis, 'navigator', previous);
    else delete globalThis.navigator;
  }
}

const WINDOWS_UA =
  'Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0 Safari/537.36';
const MAC_UA =
  'Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0 Safari/537.36';
const IPHONE_UA =
  'Mozilla/5.0 (iPhone; CPU iPhone OS 18_1 like Mac OS X) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/18.1 Mobile/15E148 Safari/604.1';

test('Fn/Win swap is offered for Windows clients against a macOS host only', () => {
  assert.equal(withNavigator(WINDOWS_UA, 'Win32', () => canSwapFnWin('macos')), true);
  assert.equal(withNavigator(WINDOWS_UA, 'Win32', () => canSwapFnWin('windows')), false);
  assert.equal(withNavigator(WINDOWS_UA, 'Win32', () => canSwapFnWin('macos', true)), false);
  assert.equal(withNavigator(WINDOWS_UA, 'Win32', () => canSwapFnWin(undefined)), false);
  assert.equal(withNavigator(MAC_UA, 'MacIntel', () => canSwapFnWin('macos')), false);
  assert.equal(withNavigator(IPHONE_UA, 'iPhone', () => canSwapFnWin('macos')), false);
  // The existing Ctrl/Cmd swap keeps its own rules.
  assert.equal(withNavigator(WINDOWS_UA, 'Win32', () => canSwapCtrlCmd('macos')), true);
});

test('the logo key is renamed to the Command key the host already understands', () => {
  assert.deepEqual(logoCodes, { OSLeft: 'MetaLeft', OSRight: 'MetaRight' });
  // The Fn / Windows swap works on those role names, not on browser code names.
  assert.deepEqual(fnWinCodes, {
    Fn: 'MetaLeft',
    FnLeft: 'MetaLeft',
    FnRight: 'MetaRight',
    MetaLeft: 'Fn',
    MetaRight: 'Fn',
  });
  assert.equal(swapCodes.MetaLeft, 'ControlLeft');
});

test('the two swaps compose into the key matrix a Windows client expects', () => {
  const physical = ['ControlLeft', 'Fn', 'OSLeft'];
  const rows = [
    // swapCtrlCmd, swapFnWin, what Ctrl / Fn / Win reach the host as
    [false, false, ['ControlLeft', 'Fn', 'MetaLeft']],
    [true, false, ['MetaLeft', 'Fn', 'ControlLeft']],
    [false, true, ['ControlLeft', 'MetaLeft', 'Fn']],
    [true, true, ['MetaLeft', 'ControlLeft', 'Fn']],
  ];
  for (const [swap, fnWin, expected] of rows) {
    const got = physical.map((code) => wireKeyCode(code, { swap, fnWin }));
    assert.deepEqual(got, expected, `swap=${swap} fnWin=${fnWin}`);
  }
  assert.deepEqual(physical.map((code) => wireKeyCode(code)), ['ControlLeft', 'Fn', 'MetaLeft']);
});

test('the modifier bits follow the same matrix as the codes', () => {
  const physicalBits = { Ctrl: 2, Win: 8 };
  const rows = [
    // swapCtrlCmd, swapFnWin, Ctrl, Win  (fn has no wire modifier bit of its own)
    [false, false, 2, 8],
    [true, false, 8, 2],
    [false, true, 2, 0],
    [true, true, 8, 0],
  ];
  for (const [swap, fnWin, ctrl, win] of rows) {
    assert.equal(wireModFlags(physicalBits.Ctrl, { swap, fnWin }), ctrl, `Ctrl swap=${swap} fnWin=${fnWin}`);
    assert.equal(wireModFlags(physicalBits.Win, { swap, fnWin }), win, `Win swap=${swap} fnWin=${fnWin}`);
  }
  // fn never adds a bit: the host learns fn from the fn key event itself.
  assert.equal(wireModFlags(0, { swap: true, fnWin: true }), 0);
  assert.equal(clearLogoModBits(1 | 2 | 4 | 16), 1 | 2 | 4 | 16);
  assert.equal(wireModFlags(2 | 4 | 16, { swap: true, fnWin: true }), 8 | 4 | 16);
});

test('a captured source key matches whatever the browser reports', () => {
  const byCode = { code: 'Fn', key: '', keyCode: 0, location: 0 };
  assert.equal(matchesKeySource({ code: 'Fn', key: '', keyCode: 0, location: 0 }, byCode), true);
  assert.equal(matchesKeySource({ code: 'OSLeft', key: 'Meta', keyCode: 91, location: 1 }, byCode), false);

  // Some laptops report fn with no code at all, only a key or keyCode.
  const byKey = { code: '', key: 'Fn', keyCode: 0, location: 0 };
  assert.equal(matchesKeySource({ code: '', key: 'Fn', keyCode: 0, location: 0 }, byKey), true);
  assert.equal(matchesKeySource({ code: '', key: 'Undefined', keyCode: 0, location: 0 }, byKey), false);
  const byKeyCode = { code: '', key: '', keyCode: 63, location: 0 };
  assert.equal(matchesKeySource({ code: '', key: '', keyCode: 63, location: 0 }, byKeyCode), true);
  assert.equal(matchesKeySource({ code: '', key: '', keyCode: 0, location: 0 }, byKeyCode), false);
  assert.equal(matchesKeySource({ code: '', key: '', keyCode: 0, location: 0 }, null), false);
  assert.equal(matchesKeySource({ code: '', key: '', keyCode: 0, location: 0 }, {}), false);

  // A capture that could not tell the two sides apart still matches either one,
  // while a capture that recorded a side will not accept the other.
  const ambiguous = { code: '', key: 'F12', keyCode: 0, location: null };
  assert.equal(matchesKeySource({ code: '', key: 'F12', keyCode: 0, location: 1 }, ambiguous), true);
  assert.equal(matchesKeySource({ code: '', key: 'F12', keyCode: 0, location: 2 }, ambiguous), true);
  const left = { code: '', key: 'F12', keyCode: 0, location: 1 };
  assert.equal(matchesKeySource({ code: '', key: 'F12', keyCode: 0, location: 1 }, left), true);
  assert.equal(matchesKeySource({ code: '', key: 'F12', keyCode: 0, location: 2 }, left), false);
});

test('captured sources are described by their code, key or legacy keyCode', () => {
  assert.equal(describeKeySource({ code: 'Fn', key: '' }), 'Fn');
  assert.equal(describeKeySource({ code: '', key: 'Undefined', keyCode: 255 }), 'Undefined');
  assert.equal(describeKeySource({ code: '', key: '', keyCode: 63 }), 'keyCode 63');
  assert.equal(describeKeySource(null), '');
});
