#!/bin/bash
# Create a LOCAL self-signed code-signing identity so every locally built host keeps ONE stable
# signing identity.
#
# Why: ad-hoc signing (`codesign -s -`) carries no certificate, so macOS TCC binds the Screen
# Recording / Accessibility grants to the build's cdhash -> every rebuild invalidates them and the
# app shows "待授权" again. A certificate-backed signature lets codesign derive a designated
# requirement from the certificate leaf, which survives rebuilds.
#
# Usage: ./scripts/dev-codesign.sh     (idempotent; touches only the login keychain, no sudo)
# The private key and certificate stay under the gitignored build directory, never in git.
set -eu
here="$(cd "$(dirname "$0")" && pwd)"
root="$(dirname "$here")"
dir="$root/.build/dev-codesign"
name="TailRemote Dev Code Signing"
keychain="$HOME/Library/Keychains/login.keychain-db"
ssl="/usr/bin/openssl"

if security find-identity -v -p codesigning 2>/dev/null | grep -q "$name"; then
    echo "Identity already present: $name"
    exit 0
fi

mkdir -p "$dir"; chmod 700 "$dir"
cat > "$dir/signing.cnf" <<'CNF'
[req]
distinguished_name = dn
x509_extensions = v3_cs
prompt = no

[dn]
O = TailRemote
OU = Development
CN = TailRemote Dev Code Signing

[v3_cs]
basicConstraints = critical,CA:FALSE
keyUsage = critical,digitalSignature
extendedKeyUsage = codeSigning
subjectKeyIdentifier = hash
CNF

if [[ ! -f "$dir/cert.pem" ]]; then
    "$ssl" req -x509 -newkey rsa:2048 -sha256 -days 3650 -nodes \
        -keyout "$dir/key.pem" -out "$dir/cert.pem" \
        -config "$dir/signing.cnf" -extensions v3_cs 2>/dev/null
    chmod 600 "$dir/key.pem" "$dir/cert.pem"
fi

pass="$(head -c 24 /dev/urandom | base64 | tr -d '/+=')"
"$ssl" pkcs12 -export -inkey "$dir/key.pem" -in "$dir/cert.pem" \
    -out "$dir/identity.p12" -passout "pass:$pass" 2>/dev/null
security import "$dir/identity.p12" -k "$keychain" -P "$pass" >/dev/null
rm -f "$dir/identity.p12"

# Trust the leaf for code signing in the *user* domain (no sudo, no system trust change).
security add-trusted-cert -p codeSign -k "$keychain" "$dir/cert.pem" >/dev/null

security find-identity -v -p codesigning | grep "$name" || {
    echo "Identity not usable - open Keychain Access and check the login keychain." >&2
    exit 1
}
