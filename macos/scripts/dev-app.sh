#!/bin/bash
# Local development lane. Builds the debug host and installs it as a separate
# "TailRemote Dev.app" bundle so it never touches the installed release host:
#   bundle id   com.reddawn.tailremote.dev   (-> LaunchDaemon label / socket lane of its own)
#   settings    macos/.build/devdata/settings.json (isolated settings + loopback key)
#   loopback    127.0.0.1:17591 instead of 17581 (debug builds read TAILREMOTE_LOCAL_PORT)
#   signing     self-signed "TailRemote Dev Code Signing" (see dev-codesign.sh) so Screen
#               Recording / Accessibility grants survive rebuilds
#
# Prefer ./install-app.sh when you need to exercise Remote Unlock: a throwaway bundle in a hidden
# directory is a poor home for a root LaunchDaemon, and this script drops the helper by default so
# a rebuild cannot leave a KeepAlive root daemon pointing at a deleted bundle (removing one needs
# sudo). TAILREMOTE_DEV_KEEP_DAEMON=1 keeps it anyway.
#
# Usage:
#   ./scripts/dev-app.sh              build + sign + register in LaunchServices
#   ./scripts/dev-app.sh --run        ... and launch it
#   ./scripts/dev-app.sh --regrant    ... clear stale TCC grants, then launch
#   ./scripts/dev-app.sh --kill       quit stale dev copies (no build)
#   ./scripts/dev-app.sh --status     ask the running dev instance for its status
#   ./scripts/dev-app.sh --copy DIR   install a standalone copy in DIR with its own
#                                     bundle id / loopback port / settings directory,
#                                     so copies never collide with this one
#   TAILREMOTE_DEV_ADHOC=1        force ad-hoc signing (breaks TCC grants on every rebuild)
#   TAILREMOTE_DEV_KEEP_DAEMON=1  keep the root LaunchDaemon inside the dev bundle
set -eu
here="$(cd "$(dirname "$0")" && pwd)"
root="$(dirname "$here")"
cd "$root"
# shellcheck source=lib.sh
source "$here/lib.sh"

DEV_BUNDLE_ID="com.reddawn.tailremote.dev"
DEV_LOCAL_PORT="${TAILREMOTE_DEV_LOCAL_PORT:-17591}"
# The shipped host owns serve https :7443 and the installed lane (scripts/install-app.sh) owns
# :8444, so the debug lane moves off both. The Direct listener has no environment override, so its
# port is written into the dev settings file instead.
DEV_HTTPS_PORT="${TAILREMOTE_DEV_HTTPS_PORT:-7445}"
DEV_DIRECT_PORT="${TAILREMOTE_DEV_DIRECT_PORT:-8445}"
dev=".build/TailRemote Dev.app"
dev_settings="$PWD/.build/devdata/settings.json"
DAEMON_PLIST="$PWD/Packaging/com.reddawn.tailremote.daemon.plist"

mode="${1:-}"
case "$mode" in
    --copy)
        target_dir="${2:?usage: --copy DIR}"
        mkdir -p "$target_dir"
        target_dir="$(cd "$target_dir" && pwd)"
        slug="$(printf '%s' "$(basename "$target_dir")" | tr '[:upper:]' '[:lower:]' \
            | sed 's/[^a-z0-9]/-/g; s/-\{2,\}/-/g; s/^-//; s/-$//' | cut -c1-24)"
        copy_bundle_id="${DEV_BUNDLE_ID}.${slug}"
        copy_app="$target_dir/TailRemote Dev.app"
        copy_settings="$target_dir/tailremote-dev-$slug/settings.json"
        copy_port="$(python3 -c 'import sys,zlib; print(17600 + (zlib.crc32(sys.argv[1].encode()) % 380))' "$copy_bundle_id")"
        ;;
    --run|--regrant|--kill|--status|"") ;;
    -h|--help) sed -n '2,25p' "$here/dev-app.sh"; exit 0 ;;
    *) echo "unknown option: $mode" >&2; exit 2 ;;
esac

if [[ "$mode" == "--kill" ]]; then
    kill_foreign "$PWD/$dev" "$DEV_BUNDLE_ID"
    kill_same_path "$PWD/$dev"
    echo "done."
    exit 0
fi

if [[ "$mode" == "--status" ]]; then
    TAILREMOTE_SETTINGS_PATH="$dev_settings" TAILREMOTE_LOCAL_PORT="$DEV_LOCAL_PORT" \
        TAILREMOTE_HTTPS_PORT="$DEV_HTTPS_PORT" "$dev/$EXE_NAME" status
    exit 0
fi

./build.sh --debug

if [[ "$mode" == "--copy" ]]; then
    # Built straight from .build/TailRemote.app so the running dev bundle is never clobbered.
    echo "copy: bundle id $copy_bundle_id, loopback 127.0.0.1:$copy_port"
    rm -rf "$copy_app"
    cp -R ".build/TailRemote.app" "$copy_app"
    patch_info_plist "$copy_app" "$copy_bundle_id" "TailRemote Dev" \
        "TAILREMOTE_SETTINGS_PATH=$copy_settings" "TAILREMOTE_LOCAL_PORT=$copy_port"
    if [[ "${TAILREMOTE_DEV_KEEP_DAEMON:-0}" == "1" ]]; then
        daemon_info="$(make_daemon_plist "$copy_app" "$copy_bundle_id" "$DAEMON_PLIST")"
        echo "LaunchDaemon: ${daemon_info%%	*}  socket ${daemon_info##*	}"
    else
        strip_daemon "$copy_app"
    fi
    sign_bundle "$copy_app"
    seed_login_item_flag "$copy_bundle_id"
    "$LSREGISTER" -f "$copy_app" 2>/dev/null || true
    echo "installed: $copy_app"
    echo "settings:  $copy_settings (created on first start)"
    echo "status:    TAILREMOTE_SETTINGS_PATH=\"$copy_settings\" TAILREMOTE_LOCAL_PORT=$copy_port \\"
    echo "               \"$copy_app/$EXE_NAME\" status"
    echo "note:      permissions for $copy_bundle_id are separate, but this signing identity keeps"
    echo "           them across rebuilds of the copy."
    exit 0
fi

rm -rf "$dev"
cp -R ".build/TailRemote.app" "$dev"
mkdir -p .build/devdata
python3 - "$dev_settings" "$DEV_DIRECT_PORT" <<'PY'
import json, os, sys

path, dev_port = sys.argv[1], int(sys.argv[2])
try:
    with open(path) as fh:
        root = json.load(fh)
except (FileNotFoundError, ValueError):
    root = {}
direct = dict(root.get("directNetwork") or {})
previous = direct.get("port")
# Only move a listener that still points at the installed lane's port; a hand-picked port is kept.
if previous is None or previous == 8444:
    direct["port"] = dev_port
    root["directNetwork"] = direct
    with open(path, "w") as fh:
        json.dump(root, fh, indent=2, sort_keys=True)
        fh.write("\n")
    if previous != dev_port:
        print("dev Direct listener: %s -> %s (8444 belongs to the installed lane)"
              % (previous if previous else "default 8444", dev_port))
PY
patch_info_plist "$dev" "$DEV_BUNDLE_ID" "TailRemote Dev" \
    "TAILREMOTE_SETTINGS_PATH=$dev_settings" \
    "TAILREMOTE_LOCAL_PORT=$DEV_LOCAL_PORT" \
    "TAILREMOTE_HTTPS_PORT=$DEV_HTTPS_PORT"
if [[ "${TAILREMOTE_DEV_KEEP_DAEMON:-0}" == "1" ]]; then
    daemon_info="$(make_daemon_plist "$dev" "$DEV_BUNDLE_ID" "$DAEMON_PLIST")"
    daemon_label="${daemon_info%%	*}"
    echo "LaunchDaemon: $daemon_label  socket ${daemon_info##*	}"
    echo "note: this bundle can now toggle Remote Unlock, but it lives in a hidden build directory"
    echo "      and is rebuilt often - clean the root daemon up before deleting the bundle:"
    echo "      sudo launchctl bootout system/$daemon_label"
else
    strip_daemon "$dev"
    echo "note: use ./scripts/install-app.sh to test Remote Unlock safely"
fi
sign_bundle "$dev"
seed_login_item_flag "$DEV_BUNDLE_ID"
echo "cdhash: $(codesign -dvvv "$dev" 2>&1 | sed -n 's/^CDHash=//p')"
echo "designated requirement: $(codesign -d -r- "$dev" 2>&1 | sed -n 's/^designated => //p')"

# LaunchServices resolves a bundle id to a single path; make sure this bundle wins and remove any
# stale sibling (including one whose bundle has already been deleted from disk).
kill_foreign "$PWD/$dev" "$DEV_BUNDLE_ID"
kill_same_path "$PWD/$dev"
"$LSREGISTER" -f "$PWD/$dev" 2>/dev/null || true

if [[ "$mode" == "--regrant" ]]; then
    tccutil reset ScreenCapture "$DEV_BUNDLE_ID" || true
    tccutil reset Accessibility "$DEV_BUNDLE_ID" || true
    defaults delete "$DEV_BUNDLE_ID" TailRemote.screenPermissionPrompted 2>/dev/null || true
    defaults delete "$DEV_BUNDLE_ID" TailRemote.controlPermissionPrompted 2>/dev/null || true
    echo "Stale dev grants cleared."
    launch_and_verify "$PWD/$dev" "$DEV_BUNDLE_ID"
    echo "Grant Screen Recording + Accessibility to 'TailRemote Dev', then rerun this script (or"
    echo "quit and reopen it) so the app picks the grants up."
elif [[ "$mode" == "--run" ]]; then
    launch_and_verify "$PWD/$dev" "$DEV_BUNDLE_ID"
fi
