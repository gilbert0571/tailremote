#!/bin/bash
# Shared helpers for the local build scripts in this directory (dev-app.sh, install-app.sh).
# Sourced, never executed. Everything here exists because two host bundles on one machine
# otherwise collide: LaunchServices maps a bundle id to a single path, the loopback port is a
# single listener, and launchd keys a system daemon on its Label instead of on its bundle.

LSREGISTER="/System/Library/Frameworks/CoreServices.framework/Versions/A/Frameworks/LaunchServices.framework/Support/lsregister"
EXE_NAME="Contents/MacOS/TailRemote"

pids_for() {
    # `ps -o comm=` prints the full executable path, which contains spaces for these bundles, so
    # match on the tail of the line instead of on a whitespace-delimited field.
    local exe="$1"
    ps axww -o pid=,comm= 2>/dev/null | awk -v exe="$exe" -v len="${#exe}" '
        { line = $0; sub(/[ \t]+$/, "", line)
          if (length(line) >= len && substr(line, length(line) - len + 1) == exe) print $1 }'
}

# Prints "pid<TAB>path" for every running process that carries $2 as its bundle id, is owned by
# the current user and is not installed at $1. Such copies hijack `open` (LaunchServices keys on
# the bundle id) and hold the loopback port, which is why a freshly built bundle silently
# "does not open".
foreign_copies() {
    python3 - "$1" "$2" <<'PY'
import os, plistlib, subprocess, sys

keep = os.path.realpath(sys.argv[1])
bundle_id = sys.argv[2]
uid = os.getuid()
out = subprocess.run(["ps", "-axww", "-o", "pid=,uid=,comm="],
                     capture_output=True, text=True).stdout
for line in out.splitlines():
    parts = line.split(None, 2)
    if len(parts) != 3:
        continue
    pid, euid, path = int(parts[0]), int(parts[1]), parts[2].strip()
    if euid != uid or not path.endswith("Contents/MacOS/TailRemote"):
        continue
    bundle = os.path.dirname(os.path.dirname(os.path.dirname(path)))
    try:
        with open(os.path.join(bundle, "Contents", "Info.plist"), "rb") as fh:
            identifier = plistlib.load(fh).get("CFBundleIdentifier")
    except Exception:
        # Bundle already deleted but still registered in LaunchServices: equally fatal.
        print("%d\t%s (bundle deleted)" % (pid, bundle))
        continue
    if identifier != bundle_id or os.path.realpath(bundle) == keep:
        continue
    print("%d\t%s" % (pid, bundle))
PY
}

kill_foreign() {
    local rows row pid path
    rows="$(foreign_copies "$1" "$2" || true)"
    [[ -z "$rows" ]] && return 0
    while IFS=$'\t' read -r pid path; do
        [[ -z "$pid" ]] && continue
        echo "stopping conflicting copy: $path (pid $pid)" >&2
        kill "$pid" 2>/dev/null || true
    done <<<"$rows"
    sleep 1
}

kill_same_path() {
    # A rebuild replaces the bundle on disk; the process still running holds the *old* binary and
    # the loopback port, so it has to go before the fresh build can start.
    local app="$1" pid
    for pid in $(pids_for "$app/$EXE_NAME"); do
        echo "stopping previous instance: $app (pid $pid)" >&2
        kill "$pid" 2>/dev/null || true
    done
    sleep 1
}

launch_and_verify() {
    local app="$1" bundle_id="$2" pid
    "$LSREGISTER" -f "$app" 2>/dev/null || true
    open -n "$app"
    for _ in 1 2 3 4 5 6 7 8 9 10; do
        pid="$(pids_for "$app/$EXE_NAME" || true)"
        [[ -n "$pid" ]] && { echo "launched from $app (pid $pid)"; return 0; }
        sleep 0.5
    done
    echo "ERROR: nothing started from $app." >&2
    echo "       Another bundle carries the id $bundle_id - kill the copies above, then run" >&2
    echo "       '$LSREGISTER -f \"$app\"' and open it again." >&2
    return 1
}

# Rewrites the identity of an assembled bundle. LSEnvironment is how a bundle finds its own
# settings file (TAILREMOTE_SETTINGS_PATH is honoured in release builds too); the loopback port
# override only survives in debug builds, so release installs carry it inside settings.json.
patch_info_plist() {
    local app="$1" bundle_id="$2" display_name="$3"
    shift 3
    python3 - "$app/Contents/Info.plist" "$bundle_id" "$display_name" "$@" <<'PY'
import plistlib, sys

path, bundle_id, display_name = sys.argv[1], sys.argv[2], sys.argv[3]
env = dict(arg.split("=", 1) for arg in sys.argv[4:])
with open(path, "rb") as fh:
    info = plistlib.load(fh)
info["CFBundleIdentifier"] = bundle_id
info["CFBundleName"] = display_name
info["CFBundleDisplayName"] = display_name
if env:
    info["LSEnvironment"] = env
else:
    info.pop("LSEnvironment", None)
with open(path, "wb") as fh:
    plistlib.dump(info, fh)
PY
}

# Mirrors PrivilegedDaemonService.identity(forBundleID:) in Swift: prints "<label><TAB><socket
# path>" for a bundle id without touching any file.
daemon_lane() {
    python3 - "$1" <<'PY'
import re, sys

bundle_id = sys.argv[1]
canonical = "com.reddawn.tailremote"
if bundle_id == canonical:
    token = ""
else:
    remainder = bundle_id[len(canonical) + 1:] if bundle_id.startswith(canonical + ".") else bundle_id
    folded = re.sub(r"[^a-z0-9-]+", "-", remainder.lower())
    token = "-".join(part for part in folded.split("-") if part)[:48] or "variant"
label = "%s%s.daemon" % (canonical, "." + token if token else "")
socket_dir = "/var/run/tailremote%s" % ("-" + token if token else "")
print("%s\t%s/input.sock" % (label, socket_dir))
PY
}

# SMAppService only looks for the plist inside the bundle, and launchd refuses a Label that does
# not match the file name, so a variant bundle has to ship its own copy of the template.
make_daemon_plist() {
    local app="$1" bundle_id="$2" template="$3"
    python3 - "$app" "$bundle_id" "$template" <<'PY'
import os, plistlib, re, sys

app, bundle_id, template = sys.argv[1], sys.argv[2], sys.argv[3]
canonical = "com.reddawn.tailremote"
if bundle_id == canonical:
    token = ""
else:
    remainder = bundle_id[len(canonical) + 1:] if bundle_id.startswith(canonical + ".") else bundle_id
    folded = re.sub(r"[^a-z0-9-]+", "-", remainder.lower())
    token = "-".join(part for part in folded.split("-") if part)[:48] or "variant"

label = "%s%s.daemon" % (canonical, "." + token if token else "")
socket_dir = "/var/run/tailremote%s" % ("-" + token if token else "")

with open(template, "rb") as fh:
    plist = plistlib.load(fh)
plist["Label"] = label
out_dir = os.path.join(app, "Contents", "Library", "LaunchDaemons")
os.makedirs(out_dir, exist_ok=True)
with open(os.path.join(out_dir, "%s.plist" % label), "wb") as fh:
    # Keep the same on-disk format as the shipped template.
    plistlib.dump(plist, fh, fmt=plistlib.FMT_XML)
for stale in os.listdir(out_dir):
    if stale != "%s.plist" % label:
        os.remove(os.path.join(out_dir, stale))
# stdout: "<label><TAB><socket path>" - callers decide how to report it.
print("%s\t%s/input.sock" % (label, socket_dir))
PY
}

# Removes the privileged helper from a bundle that will not keep it (see dev-app.sh): the label is
# now per-bundle, but a rebuild of a throwaway bundle still leaves a KeepAlive root daemon behind.
strip_daemon() {
    rm -rf "$1/Contents/Library/LaunchDaemons"
    echo "privileged LaunchDaemon removed from this bundle"
}

sign_id="${TAILREMOTE_DEV_SIGN_IDENTITY:-TailRemote Dev Code Signing}"
sign_bundle() {
    local bundle="$1"
    if [[ "${TAILREMOTE_DEV_ADHOC:-0}" != "1" ]] &&
       security find-identity -v -p codesigning 2>/dev/null | grep -q "$sign_id"; then
        codesign --force --deep --timestamp=none -s "$sign_id" "$bundle" >/dev/null
        echo "signed with: $sign_id"
    else
        codesign --force --deep --sign - "$bundle" >/dev/null
        echo "signed ad-hoc (TCC grants break on every rebuild; run ./scripts/dev-codesign.sh once)"
    fi
}

# Locally built bundles are rebuilt (or deleted) constantly, so they must not enroll themselves as
# a login item: launchd would keep a stale entry pointing at a bundle that no longer exists. Opt
# back in with TAILREMOTE_DEV_LOGIN_ITEM=1, or flip the switch inside the app.
seed_login_item_flag() {
    local bundle_id="$1"
    if [[ "${TAILREMOTE_DEV_LOGIN_ITEM:-0}" == "1" ]]; then
        defaults delete "$bundle_id" ConfiguredLoginItem 2>/dev/null || true
        echo "login item auto-registration left enabled"
    else
        defaults write "$bundle_id" ConfiguredLoginItem -bool true 2>/dev/null || true
        echo "login item auto-registration skipped (TAILREMOTE_DEV_LOGIN_ITEM=1 to allow)"
    fi
}
