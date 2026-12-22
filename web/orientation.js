// Landscape control for phone/tablet viewers (top toolbar button).
//
// Browsers that implement the Screen Orientation API (Android Chrome / Edge /
// Samsung Internet) can pin the viewer to landscape, but only while the page is
// fullscreen, so the button asks for fullscreen first. Where the API is missing
// (iOS Safari) the button becomes the fullscreen toggle instead: on touch layouts
// #full is hidden, so without this the viewer could enter fullscreen but never
// leave it, and the device's own auto-rotate is the only way to turn sideways.

export const PORTRAIT = 'portrait';
export const LANDSCAPE = 'landscape';

export function supportsOrientationLock(screenObj) {
  return typeof screenObj?.orientation?.lock === 'function';
}

export function readOrientation(screenObj, width, height) {
  const type = screenObj?.orientation?.type;
  if (typeof type === 'string' && type) {
    if (type.startsWith('landscape')) return LANDSCAPE;
    if (type.startsWith('portrait')) return PORTRAIT;
  }
  const w = Number(width);
  const h = Number(height);
  if (Number.isFinite(w) && Number.isFinite(h) && w > 0 && h > 0) return w >= h ? LANDSCAPE : PORTRAIT;
  return null;
}

export function lockModeFor(landscape) {
  return landscape ? LANDSCAPE : 'any';
}

// Older WebKit only ships the prefixed fullscreen API, so every fullscreen read
// and write goes through these helpers.
export function fullscreenElement(doc = globalThis.document ?? null) {
  return doc?.fullscreenElement ?? doc?.webkitFullscreenElement ?? null;
}

export function shouldRequestFullscreen(doc, viewer) {
  const request = viewer?.requestFullscreen ?? viewer?.webkitRequestFullscreen;
  const enabled = doc?.fullscreenEnabled ?? doc?.webkitFullscreenEnabled;
  return Boolean(doc) && typeof request === 'function' && !fullscreenElement(doc) && enabled !== false;
}

function fullscreen(viewer) {
  const request = viewer?.requestFullscreen ?? viewer?.webkitRequestFullscreen;
  if (typeof request !== 'function') return Promise.resolve();
  try {
    return Promise.resolve(request.call(viewer)).catch(() => {});
  } catch {
    return Promise.resolve();
  }
}

function unfullscreen(doc) {
  if (!fullscreenElement(doc)) return Promise.resolve();
  const exit = doc?.exitFullscreen ?? doc?.webkitExitFullscreen;
  if (typeof exit !== 'function') return Promise.resolve();
  try {
    return Promise.resolve(exit.call(doc)).catch(() => {});
  } catch {
    return Promise.resolve();
  }
}

export function shouldShowRotateHint(screenObj, hintShown) {
  return !supportsOrientationLock(screenObj) && !hintShown;
}

export function installOrientationControl({
  button,
  viewer,
  doc = globalThis.document ?? null,
  screenObj = globalThis.screen ?? null,
  win = globalThis,
  notify = () => {},
  t = (key) => key,
} = {}) {
  const controller = new AbortController();
  const label = button?.querySelector?.('.btnLabel') ?? null;
  let landscape = false;
  let hintShown = false;
  let sawLandscape = false;
  let sawFullscreen = Boolean(fullscreenElement(doc));

  const sync = () => {
    if (!button) return;
    const text = t(landscape ? 'toolbar.exitLandscape' : 'toolbar.rotate');
    if (label) label.textContent = text;
    else button.textContent = text;
    button.title = t(landscape ? 'toolbar.rotateExitTitle' : 'toolbar.rotateTitle');
    button.setAttribute('aria-label', t(landscape ? 'toolbar.rotateExitAria' : 'toolbar.rotateAria'));
    button.setAttribute('aria-pressed', String(landscape));
    if (button.dataset) button.dataset.landscape = String(landscape);
  };

  const current = () => readOrientation(screenObj, win?.innerWidth, win?.innerHeight);

  const toggle = async () => {
    if (supportsOrientationLock(screenObj)) {
      const next = !landscape;
      if (next && shouldRequestFullscreen(doc, viewer)) await fullscreen(viewer);
      try {
        await screenObj.orientation.lock(lockModeFor(next));
        landscape = next;
      } catch {
        landscape = next && current() === LANDSCAPE;
      }
      if (landscape) sawLandscape = true;
      sync();
      return landscape;
    }
    // No lock() available: toggle fullscreen so system auto-rotate can take over.
    if (fullscreenElement(doc)) await unfullscreen(doc);
    else if (shouldRequestFullscreen(doc, viewer)) await fullscreen(viewer);
    landscape = Boolean(fullscreenElement(doc));
    if (shouldShowRotateHint(screenObj, hintShown)) {
      hintShown = true;
      notify(t('toolbar.rotateHint'), 6000);
    }
    sync();
    return landscape;
  };

  const refresh = () => {
    const inFullscreen = Boolean(fullscreenElement(doc));
    if (current() === LANDSCAPE) sawLandscape = true;
    if (inFullscreen) sawFullscreen = true;
    if (supportsOrientationLock(screenObj)) {
      // Leaving fullscreen drops the orientation lock, so the button has to unpress.
      // Browsers that never expose fullscreenElement keep the rotation rule alone.
      const lockGone = sawFullscreen && !inFullscreen;
      if (landscape && (lockGone || (sawLandscape && current() === PORTRAIT))) landscape = false;
    } else {
      landscape = inFullscreen;
    }
    sync();
  };

  if (button) button.onclick = () => toggle();
  const signal = { signal: controller.signal };
  screenObj?.orientation?.addEventListener?.('change', refresh, signal);
  for (const event of ['fullscreenchange', 'webkitfullscreenchange']) {
    doc?.addEventListener?.(event, refresh, signal);
  }
  sync();

  return {
    sync,
    refresh,
    toggle,
    isLandscape: () => landscape,
    dispose: () => controller.abort(),
  };
}
