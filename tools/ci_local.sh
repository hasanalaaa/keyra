#!/usr/bin/env bash
# Runs the core build and test jobs from .github/workflows/ci.yml on this machine, starting from a clean
# state. GitHub also runs the FIDO interoperability harness and full web e2e. Usage: tools/ci_local.sh
set -euo pipefail
cd "$(dirname "$0")/.."
root=$PWD
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT

step() { printf '\n== %s\n' "$1"; }

step "Host tests"
cmake -S firmware/test/host -B "$out/host" -DCMAKE_BUILD_TYPE=Debug >/dev/null
cmake --build "$out/host" --parallel >/dev/null
ctest --test-dir "$out/host" --output-on-failure

step "Web app (clean install, typecheck, unit tests, build)"
npm --prefix web ci --no-audit --no-fund >/dev/null
npm --prefix web run typecheck
npm --prefix web test
npm --prefix web run build
# CI rebuilds the web assets; a diff here means the committed www/ is stale.
node web/scripts/verify-www.mjs

step "Website and installer checks"
node --test site/release.test.mjs
python3 tools/check_enclosure.py
node site/build.mjs --out "$out/site"

step "Browser extension (clean install, typecheck, unit tests, build, e2e)"
npm --prefix extension ci --no-audit --no-fund >/dev/null
npm --prefix extension run typecheck
npm --prefix extension test
npm --prefix extension run build
SHOTS=0 npm --prefix extension run e2e

step "keyra-mcp (tests against the device mock)"
node --test tools/keyra-mcp/server.test.mjs

step "Android app (unit tests, builds, lint)"
(cd android && ANDROID_HOME="${ANDROID_HOME:-$HOME/Library/Android/sdk}" JAVA_HOME="${JAVA_HOME:-/Applications/Android Studio.app/Contents/jbr/Contents/Home}" \
  ./gradlew --console=plain --rerun-tasks testDebugUnitTest assembleDebug assembleRelease lint \
  | grep -E "BUILD|FAIL")

step "Firmware (dev, release)"
# shellcheck disable=SC1091
source "${IDF_PATH:-$HOME/esp/esp-idf-v6.0.2}/export.sh" >/dev/null
(cd firmware && idf.py -B "$out/fw-dev" build >/dev/null && echo "dev: ok")
(cd firmware && idf.py -B "$out/fw-release" \
  -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.release" build >/dev/null && echo "release: ok")
python3 tools/check_release.py devkitc1 "$out/fw-release/sdkconfig"

step "Slow clients against the real HTTP server (host)"
IDF_PATH="${IDF_PATH:-$HOME/esp/esp-idf-v6.0.2}" firmware/test/httpd/run.sh

step "Board profiles (release, unsigned)"
tools/build_boards.sh --unsigned --out "$out/boards"

step "Isolated YD HTTPS profile (no device, no signing)"
python -B tools/signing_drill.py
python -B tools/test_provision_lab.py
(cd firmware && idf.py -B "$out/fw-https" -DKEYRA_PROVISIONED=ON \
  -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.release;boards/yd-esp32-s3.defaults" build >/dev/null)
test -s "$out/fw-https/keyra_tls.bin"
python3 tools/check_release.py yd-esp32-s3 "$out/fw-https/sdkconfig"

step "Docs links"
python3 - "$root" <<'EOF'
import pathlib, re, sys
root = pathlib.Path(sys.argv[1])
bad = []
for md in [*root.glob("*.md"), *root.glob("docs/*.md"), root / "extension/README.md"]:
    for link in re.findall(r'(?:\]\(|src=")([^)"#\s]+)', md.read_text()):
        if link.startswith(("http://", "https://", "mailto:")):
            continue
        if not (md.parent / link).exists():
            bad.append(f"{md.relative_to(root)} -> {link}")
print("\n".join(bad) or "all relative links resolve")
sys.exit(1 if bad else 0)
EOF

printf '\nAll CI jobs passed locally.\n'
