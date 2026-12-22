// Landscape control for phone/tablet viewers (top toolbar button).
//
// Browsers that implement the Screen Orientation API (Android Chrome / Edge /
// Samsung Internet) can pin the viewer to landscape, but only while the page is
// fullscreen, so the button asks for fullscreen first. Where the API is missing
// (iOS Safari) the button still enters fullscreen so the device's own
// auto-rotate can take over, and explains that once.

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

export function shouldRequestFullscreen(doc, viewer) {
  return Boolean(viewer?.requestFullscreen) && Boolean(doc) && !doc.fullscreenElement && doc.fullscreenEnabled !== false;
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
    const next = !landscape;
    if (next && shouldRequestFullscreen(doc, viewer)) await viewer.requestFullscreen()?.catch?.(() => {});
    if (!supportsOrientationLock(screenObj)) {
      landscape = false;
      if (shouldShowRotateHint(screenObj, hintShown)) {
        hintShown = true;
        notify(t('toolbar.rotateHint'), 6000);
      }
      sync();
      return landscape;
    }
    try {
      await screenObj.orientation.lock(lockModeFor(next));
      landscape = next;
    } catch {
      landscape = next && current() === LANDSCAPE;
    }
    if (landscape) sawLandscape = true;
    sync();
    return landscape;
  };

  const refresh = () => {
    if (current() === LANDSCAPE) sawLandscape = true;
    if (landscape && sawLandscape && current() === PORTRAIT) landscape = false;
    sync();
  };

  if (button) button.onclick = () => toggle();
  screenObj?.orientation?.addEventListener?.('change', refresh, { signal: controller.signal });
  doc?.addEventListener?.('fullscreenchange', refresh, { signal: controller.signal });
  sync();

  return {
    sync,
    refresh,
    toggle,
    isLandscape: () => landscape,
    dispose: () => controller.abort(),
  };
}
