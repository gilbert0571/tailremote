#!/bin/bash
# Resolve the version to stamp into locally built bundles and artifact names.
# Precedence:
#   1. TAILREMOTE_VERSION (CI and packagers)
#   2. the closest tag, e.g. v2.3.2-dev.2 -> 2.3.2-dev.2 (suffixed "-dirty" when the tree is dirty)
#   3. the version already recorded in Packaging/Info.plist
# The tag's commit distance is intentionally dropped so a local build shows the same
# version string as the release it was cut from; uncommitted edits stay visible via "-dirty".
set -eu
cd "$(dirname "$0")"

version=${TAILREMOTE_VERSION:-}
if [[ -z "$version" ]] && command -v git >/dev/null 2>&1 && git rev-parse --git-dir >/dev/null 2>&1; then
    tag=$(git describe --tags --match 'v[0-9]*' --abbrev=0 2>/dev/null || true)
    if [[ -n "$tag" ]]; then
        version=${tag#v}
        if [[ -n "$(git status --porcelain 2>/dev/null)" ]]; then
            version="${version}-dirty"
        fi
    fi
fi
if [[ -z "$version" ]]; then
    version=$(/usr/libexec/PlistBuddy -c "Print :CFBundleShortVersionString" Packaging/Info.plist 2>/dev/null || printf '0.0.0')
fi
printf '%s\n' "$version"
