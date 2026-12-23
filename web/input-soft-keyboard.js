export const modifierBits = {
  ShiftLeft: 1,
  ShiftRight: 1,
  ControlLeft: 2,
  ControlRight: 2,
  AltLeft: 4,
  AltRight: 4,
  MetaLeft: 8,
  MetaRight: 8,
};
export const swapCodes = {
  ControlLeft: 'MetaLeft',
  ControlRight: 'MetaRight',
  MetaLeft: 'ControlLeft',
  MetaRight: 'ControlRight',
};
export const isMetaCode = (code) => code === 'MetaLeft' || code === 'MetaRight';
export const swapModBits = (flags) => (flags & ~10) | ((flags & 2) << 2) | ((flags & 8) >> 2);

// A Windows keyboard reports its logo key as OSLeft/OSRight, which the host key
// tables have no entry for, so rename it to the Command key it already acts as.
export const logoCodes = { OSLeft: 'MetaLeft', OSRight: 'MetaRight' };

// The Fn / Windows swap works on those role names: the fn key takes over the
// Command role and the logo key becomes a host fn key.
export const fnWinCodes = {
  Fn: 'MetaLeft',
  FnLeft: 'MetaLeft',
  FnRight: 'MetaRight',
  MetaLeft: 'Fn',
  MetaRight: 'Fn',
};

// Order matters: logo name -> Command role, then the Fn / Windows swap, then the
// Ctrl / Cmd swap. Composing them keeps the two toggles independent, so a Windows
// client pressing Fn, Win or Ctrl reaches exactly one host key for each toggle set.
export function wireKeyCode(code, { fnWin = false, swap = false } = {}) {
  let wire = logoCodes[code] || code;
  if (fnWin) wire = fnWinCodes[wire] || wire;
  if (swap) wire = swapCodes[wire] || wire;
  return wire;
}

// The physical logo key sets the Command bit; in this mode it means fn, which has
// no wire modifier bit of its own (the host learns fn from the fn key event).
export const clearLogoModBits = (flags) => flags & ~8;

// Composes the physical modifier bits with both swaps in the same order as the codes.
export const wireModFlags = (rawFlags, { swap = false, fnWin = false } = {}) => {
  const flags = fnWin ? clearLogoModBits(rawFlags) : rawFlags;
  return swap ? swapModBits(flags) : flags;
};

export function canSwapFnWin(hostPlatform, touchViewer = false) {
  if (touchViewer || hostPlatform !== 'macos') return false;
  const ua = typeof navigator !== 'undefined' ? (navigator.userAgent || '') : '';
  const plat = typeof navigator !== 'undefined' ? (navigator.platform || ua) : '';
  if (/iPhone|iPad|iPod|Android/i.test(ua)) return false;
  return /Windows|Win32|Win64/i.test(plat + ' ' + ua);
}

// A user-designated key becomes the fn/Command source whatever the browser calls it.
export function matchesKeySource(event, source) {
  if (!event || !source) return false;
  const code = event.code && event.code !== 'Unidentified' ? event.code : '';
  const key = event.key || '';
  const keyCode = event.keyCode || 0;
  if (source.code) {
    if (!code || code !== source.code) return false;
  } else if (source.key) {
    if (!key || key !== source.key) return false;
  } else if (source.keyCode) {
    if (!keyCode || keyCode !== source.keyCode) return false;
  } else {
    return false;
  }
  // Left/right only matters when the captured key had no code to tell them apart.
  if (source.location != null && (event.location || 0) !== source.location) return false;
  return true;
}

export function describeKeySource(source) {
  if (!source) return '';
  return source.code || source.key || (source.keyCode ? 'keyCode ' + source.keyCode : '');
}

export function canSwapCtrlCmd(hostPlatform, touchViewer = false) {
  if (touchViewer || !hostPlatform) return false;
  const ua = typeof navigator !== 'undefined' ? (navigator.userAgent || '') : '';
  const plat = typeof navigator !== 'undefined' ? (navigator.platform || ua) : '';
  if (/iPhone|iPad|iPod|Android/i.test(ua)) return false;
  return /Mac/i.test(plat) ? (hostPlatform === 'windows' || hostPlatform === 'linux') : hostPlatform === 'macos';
}

export function isClipboardShortcut(code, mods) {
  if (!((((mods & 8) && !(mods & 1)) || (mods & 2)) && !(mods & 4))) return null;
  if (code === 'KeyV') return 'paste';
  if (code === 'KeyC' || code === 'KeyX') return 'copy';
  return null;
}

export function installSoftKeyboard({
  stage,
  softKeyboard,
  latched,
  modifiers,
  send,
  transmit,
  emitKey,
  enqueue,
  paste,
  keyTap,
  clearLatched,
  consumeLatched,
  releaseLatchedCodes,
  onBeforePaste,
  onRemoteClipboardAction,
}) {
  const spacer = '\u200b';
  let compositionTimer = 0;
  let compositionCancelled = false;

  function resetField() {
    softKeyboard.value = spacer;
    if (typeof softKeyboard.setSelectionRange === 'function') {
      softKeyboard.setSelectionRange(1, 1);
    }
  }

  function cancelSoftKeyboard() {
    compositionCancelled = true;
    if (compositionTimer) {
      clearTimeout(compositionTimer);
      compositionTimer = 0;
    }
    if (softKeyboard) resetField();
  }

  function flushText() {
    const value = softKeyboard.value.replace(/^\u200b/, '');
    if (value) {
      if (latched.size && /^[a-z\d]$/i.test(value)) {
        const code = /[a-z]/i.test(value) ? 'Key' + value.toUpperCase() : 'Digit' + value;
        const mods = modifiers();
        const clipAction = isClipboardShortcut(code, mods);
        if (clipAction === 'paste' && onBeforePaste) {
          const consumed = consumeLatched ? consumeLatched() : [];
          const emit = emitKey || ((action, kcode, flags) => transmit({ type: 'key', action, code: kcode, modifiers: flags, repeat: false }));
          paste(
            () => {
              emit('down', code, mods);
              emit('up', code, mods);
              if (consumed.length) releaseLatchedCodes?.(consumed, emit);
            },
            undefined,
            () => {
              if (consumed.length) releaseLatchedCodes?.(consumed, emit);
            },
          );
        } else {
          if (clipAction === 'copy' && onRemoteClipboardAction) {
            enqueue(() => onRemoteClipboardAction());
          }
          keyTap(code);
        }
      } else {
        let chunk = '';
        for (const character of value) {
          if (chunk.length + character.length > 1024) {
            send({ type: 'text', text: chunk });
            chunk = '';
          }
          chunk += character;
        }
        if (chunk) send({ type: 'text', text: chunk });
        if (latched.size) clearLatched?.();
      }
    }
    resetField();
  }

  softKeyboard.addEventListener('beforeinput', (event) => {
    if (event.isComposing) return;
    const special = {
      deleteContentBackward: 'Backspace',
      deleteContentForward: 'Delete',
      insertLineBreak: 'Enter',
      insertParagraph: 'Enter',
    }[event.inputType];
    if (special && event.cancelable) {
      event.preventDefault();
      keyTap(special);
    }
  });
  softKeyboard.addEventListener('focus', () => {
    compositionCancelled = false;
  });
  softKeyboard.addEventListener('compositionstart', () => {
    compositionCancelled = false;
  });
  softKeyboard.addEventListener('input', (event) => {
    if (event.isComposing) return;
    if (compositionCancelled) {
      if (event.inputType === 'insertFromComposition' || event.inputType === 'insertCompositionText') {
        resetField();
        return;
      }
      compositionCancelled = false;
    }
    flushText();
  });
  softKeyboard.addEventListener('compositionend', () => {
    if (compositionCancelled) {
      resetField();
      return;
    }
    if (compositionTimer) clearTimeout(compositionTimer);
    compositionTimer = setTimeout(() => {
      compositionTimer = 0;
      if (compositionCancelled) resetField();
      else flushText();
    }, 0);
  });
  softKeyboard.addEventListener('blur', cancelSoftKeyboard);

  return {
    cancelSoftKeyboard,
    openSoftKeyboard() {
      compositionCancelled = false;
      resetField();
      softKeyboard.focus({ preventScroll: true });
    },
    closeSoftKeyboard() {
      if (document.activeElement === softKeyboard) {
        softKeyboard.blur?.();
        stage.focus({ preventScroll: true });
      }
    },
    isSoftKeyboardOpen: () => document.activeElement === softKeyboard,
  };
}
