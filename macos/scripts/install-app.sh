#!/bin/bash
# Build the release host and install it as a second host next to the shipped
# /Applications/TailRemote.app, in a lane of its own so nothing collides:
#   app         ~/Applications/TailRemote Custom.app
#   bundle id   com.reddawn.tailremote.custom
#               -> LaunchDaemon label com.reddawn.tailremote.custom.daemon
#               -> socket /var/run/tailremote-custom/input.sock   (Remote Unlock works here)
#   login item  its own entry (SMAppService keys on the bundle id)
#   settings    ~/Library/Application Support/TailRemote Custom/settings.json
#               plus local.key / local.key.lock next to it
#   loopback    127.0.0.1:17592 (stored in settings.json, because release builds compile the
#               TAILREMOTE_LOCAL_PORT override out)
#   signing     the self-signed identity from ./scripts/dev-codesign.sh, so Screen Recording and
#               Accessibility grants survive a reinstall
# The updater never touches it: a non-canonical bundle id fails Updater.validate().
#
# Usage:
#   ./scripts/install-app.sh              build + install (does not launch)
#   ./scripts/install-app.sh --run        ... and launch it
#   ./scripts/install-app.sh --status     ask the installed instance for its status
#   ./scripts/install-app.sh --kill       quit the installed instance (no build)
#   ./scripts/install-app.sh --uninstall  remove the bundle (keeps settings), no build
#   ./scripts/install-app.sh --purge      ... and remove its settings directory too
#   TAILREMOTE_CUSTOM_HTTPS_PORT / _DIRECT_PORT / _LOCAL_PORT   override the seeded ports
#   TAILREMOTE_CUSTOM_TOKEN                                   pin the Direct Network token
#   TAILREMOTE_CUSTOM_SOURCE_SETTINGS                         settings file to inherit the token from
#   TAILREMOTE_CUSTOM_LOGIN_ITEM=0                            do not enroll it as a login item
set -eu
here="$(cd "$(dirname "$0")" && pwd)"
root="$(dirname "$here")"
cd "$root"
# shellcheck source=lib.sh
source "$here/lib.sh"

CUSTOM_BUNDLE_ID="com.reddawn.tailremote.custom"
CUSTOM_NAME="TailRemote Custom"
app_dir="$HOME/Applications"
target="$app_dir/$CUSTOM_NAME.app"
settings_dir="$HOME/Library/Application Support/$CUSTOM_NAME"
settings="$settings_dir/settings.json"
https_port="${TAILREMOTE_CUSTOM_HTTPS_PORT:-7443}"
direct_port="${TAILREMOTE_CUSTOM_DIRECT_PORT:-8444}"
local_port="${TAILREMOTE_CUSTOM_LOCAL_PORT:-17592}"
source_settings="${TAILREMOTE_CUSTOM_SOURCE_SETTINGS:-$root/.build/devdata/settings.json}"
daemon_template="$PWD/Packaging/com.reddawn.tailremote.daemon.plist"

mode="${1:-}"
case "$mode" in
    --run|--kill|--status|--uninstall|--purge|"") ;;
    -h|--help) sed -n '2,27p' "$here/install-app.sh"; exit 0 ;;
    *) echo "unknown option: $mode" >&2; exit 2 ;;
esac

report_lane() {
    local lane label socket
    lane="$(daemon_lane "$1")"
    label="${lane%%	*}"
    socket="${lane##*	}"
    echo "app:        $2"
    echo "bundle id:  $1"
    echo "settings:   $3"
    echo "loopback:   127.0.0.1:$local_port   (network.localPort in that file)"
    echo "serve:      https=:$https_port      (Tailscale owns one route per https port)"
    echo "direct:     :$direct_port           (directNetwork.port + token in that file)"
    echo "daemon:     system/$label"
    echo "socket:     $socket"
    echo "login item: its own entry, independent of /Applications/TailRemote.app"
}

# --status / --kill / --uninstall must not rebuild anything.
case "$mode" in
    --status)
        TAILREMOTE_SETTINGS_PATH="$settings" "$target/$EXE_NAME" status
        exit 0
        ;;
    --kill)
        kill_same_path "$target"
        echo "done."
        exit 0
        ;;
    --uninstall|--purge)
        kill_same_path "$target"
        "$LSREGISTER" -u "$target" 2>/dev/null || true
        rm -rf "$target"
        defaults delete "$CUSTOM_BUNDLE_ID" ConfiguredLoginItem 2>/dev/null || true
        if [[ "$mode" == "--purge" ]]; then
            rm -rf "$settings_dir"
            echo "removed settings: $settings_dir"
        fi
        echo "removed bundle: $target"
        echo "if Remote Unlock was enabled here, drop the root daemon with:"
        echo "  sudo launchctl bootout system/$(daemon_lane "$CUSTOM_BUNDLE_ID" | cut -f1)"
        exit 0
        ;;
esac

./build.sh

# build.sh stamps the canonical LaunchDaemon plist; replace it with this bundle's own label before
# signing, otherwise SMAppService would register the shipped host's label from the wrong bundle.
mkdir -p "$app_dir"
rm -rf "$target"
cp -R "$PWD/.build/TailRemote.app" "$target"
patch_info_plist "$target" "$CUSTOM_BUNDLE_ID" "$CUSTOM_NAME" "TAILREMOTE_SETTINGS_PATH=$settings"
daemon_info="$(make_daemon_plist "$target" "$CUSTOM_BUNDLE_ID" "$daemon_template")"
sign_bundle "$target"

# Ports and the Direct token live in this instance's own settings file, so the first start cannot
# grab the shipped host's loopback port or invalidate an access link the user already shared.
python3 - "$settings" "$https_port" "$direct_port" "$local_port" "$source_settings" \
    "${TAILREMOTE_CUSTOM_TOKEN:-}" <<'PY'
import json, os, secrets, string, sys

path, https_port, direct_port, local_port, source, pinned = sys.argv[1:7]
try:
    with open(path) as fh:
        root = json.load(fh)
except (FileNotFoundError, ValueError):
    root = {}

network = dict(root.get("network") or {})
network.setdefault("httpsPort", int(https_port))
network.setdefault("localPort", int(local_port))
root["network"] = network

direct = dict(root.get("directNetwork") or {})
token = pinned or direct.get("token")
if not token and os.path.exists(source):
    try:
        with open(source) as fh:
            token = (json.load(fh).get("directNetwork") or {}).get("token")
    except (ValueError, OSError):
        token = None
if not token:
    token = "".join(secrets.choice(string.ascii_uppercase + string.digits) for _ in range(6))
direct.update({"enabled": True, "port": int(direct_port), "token": token, "tokenPinned": True})
root["directNetwork"] = direct

os.makedirs(os.path.dirname(path), exist_ok=True)
with open(path, "w") as fh:
    json.dump(root, fh, indent=2, sort_keys=True)
    fh.write("\n")
print("seeded %s (loopback %s, serve %s, direct %s, token %s)"
      % (path, network["localPort"], network["httpsPort"], direct["port"], token))
PY

if [[ "${TAILREMOTE_CUSTOM_LOGIN_ITEM:-1}" == "0" ]]; then
    defaults write "$CUSTOM_BUNDLE_ID" ConfiguredLoginItem -bool true 2>/dev/null || true
    echo "login item auto-registration skipped (TAILREMOTE_CUSTOM_LOGIN_ITEM=1 or the in-app switch)"
else
    defaults delete "$CUSTOM_BUNDLE_ID" ConfiguredLoginItem 2>/dev/null || true
    echo "login item auto-registration enabled"
fi

# LaunchServices must resolve this bundle id to this path; stop any stale copy first.
kill_foreign "$target" "$CUSTOM_BUNDLE_ID"
kill_same_path "$target"
"$LSREGISTER" -f "$target" 2>/dev/null || true

echo "cdhash: $(codesign -dvvv "$target" 2>&1 | sed -n 's/^CDHash=//p')"
echo "designated requirement: $(codesign -d -r- "$target" 2>&1 | sed -n 's/^designated => //p')"
report_lane "$CUSTOM_BUNDLE_ID" "$target" "$settings"
if [[ "$(dirname "$target")" != */Applications ]]; then
    echo "warning: a bundle outside an Applications folder can be rejected by the background-item"
    echo "         manager, which is what makes Remote Unlock fail to register."
fi
echo "note: the Direct token lives in the settings file above - print it only when sharing the link."

if [[ "$mode" == "--run" ]]; then
    launch_and_verify "$target" "$CUSTOM_BUNDLE_ID"
fi
