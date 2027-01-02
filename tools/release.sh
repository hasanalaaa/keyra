#!/usr/bin/env bash
# Builds, signs and publishes a Keyra release on GitHub (SPEC §14).
#
#   tools/release.sh            → release v<PROJECT_VER> from firmware/CMakeLists.txt
#
# Needs: ESP-IDF in the environment (. ~/esp/esp-idf-v6.0.2/export.sh), `gh`
# logged in, a clean tree at origin/main, a "## [<version>]" section in
# CHANGELOG.md (its text becomes the release notes; the top of it is what
# Keyra shows in Settings → Firmware update), and the signing key (see
# tools/sign_release.sh). Every Keyra signed with that key can then install it
# from Settings → Firmware update.
#
# Assets: keyra-firmware.bin (the signed app for the default board: what its
# updates install), keyra-firmware-<id>.bin for every other board in
# firmware/boards/boards.json (tools/build_boards.sh), boards.json itself and,
# for a first install by USB, bootloader.bin, partition-table.bin,
# ota_data_initial.bin and flash-offsets.txt.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"
version=$(sed -n 's/^set(PROJECT_VER "\(.*\)")$/\1/p' firmware/CMakeLists.txt)
tag="v$version"
[ -n "$version" ] || { echo "no PROJECT_VER in firmware/CMakeLists.txt" >&2; exit 1; }
# Untracked files matter only where the build would pick them up (a component, sdkconfig.defaults.esp32s3).
clean() { [ -z "$(git status --porcelain --untracked-files=no)$(git ls-files --others --exclude-standard firmware)" ]; }
clean || { echo "commit your changes first (and no untracked files in firmware/)" >&2; exit 1; }
[ -n "${IDF_PATH:-}" ] || { echo "Activate ESP-IDF first" >&2; exit 1; }
[ "$(git -C "$IDF_PATH" describe --tags --dirty)" = v6.0.2 ] || {
  echo "Use a clean ESP-IDF v6.0.2 checkout for a signed release" >&2
  exit 1
}
git fetch -q origin
commit=$(git rev-parse HEAD)
[ "$commit" = "$(git rev-parse origin/main)" ] || { echo "HEAD is not origin/main: release what was merged and passed CI" >&2; exit 1; }
[ "$(gh run list --workflow ci.yml --commit "$commit" --status success --json databaseId --jq length)" != 0 ] || {
  echo "CI has not passed on $commit: wait for it (gh run watch)" >&2
  exit 1
}
# GitHub ignores --target for a tag that exists: the release would name other source than it was built from.
tagged=$(git ls-remote origin "refs/tags/$tag" "refs/tags/$tag^{}" | tail -n 1 | cut -f 1)
[ -z "$tagged" ] || [ "$tagged" = "$commit" ] || { echo "$tag already exists on another commit ($tagged)" >&2; exit 1; }
if gh release view "$tag" >/dev/null 2>&1; then echo "$tag is already released" >&2; exit 1; fi

notes=$(mktemp)
dist=$(mktemp -d)
trap 'rm -f "$notes"; rm -rf "$dist"' EXIT
awk -v v="$version" '
  $0 ~ "^## \\[" v "\\]" { on = 1; next }
  on && /^## \[/ { exit }
  on { print }
' CHANGELOG.md > "$notes"
[ -s "$notes" ] || { echo "CHANGELOG.md has no \"## [$version]\" section" >&2; exit 1; }

others=$(tools/build_boards.sh --ids --others)  # also checks boards.json before the long builds

# A clean build directory, inside the gitignored firmware/build* tree.
out=firmware/build-release
rm -rf "$out"
(cd firmware && idf.py -B "../$out" -D SDKCONFIG="../$out/sdkconfig" \
  -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.release" build >/dev/null)
built=$(python3 -c "import json;print(json.load(open('$out/project_description.json'))['project_version'])")
[ "$built" = "$version" ] || { echo "built $built, expected $version" >&2; exit 1; }
python3 tools/check_release.py devkitc1 "$out/sdkconfig"
tools/sign_release.sh "$out"
# A Keyra installs only what its own firmware's key signed. Another key (a test one left in
# KEYRA_SIGNING_KEY) would be refused by every Keyra and would lock new ones to that key.
signer() { python -m espsecure signature-info-v2 "$1" | grep 'Public key digest'; }
gh release download --pattern keyra-firmware.bin --output "$dist/previous"
ours=$(signer "$out/keyra-signed.bin")  # an unreadable signature stops here (set -e), it never compares equal
theirs=$(signer "$dist/previous")
[ "$ours" = "$theirs" ] || {
  echo "signed with another key than the latest release: Keyras would refuse this update" >&2
  exit 1
}
rm "$dist/previous"
# shellcheck disable=SC2086 # word splitting is the list of ids
tools/build_boards.sh $others

cp "$out/keyra-signed.bin" "$dist/keyra-firmware.bin"
assets=("$dist/keyra-firmware.bin")
for id in $others; do
  cp "firmware/build-$id/keyra-signed.bin" "$dist/keyra-firmware-$id.bin"
  assets+=("$dist/keyra-firmware-$id.bin")
done
cp firmware/boards/boards.json "$dist/"
cp "$out/bootloader/bootloader.bin" "$out/partition_table/partition-table.bin" "$out/ota_data_initial.bin" "$dist/"
cat > "$dist/flash-offsets.txt" <<OFFSETS
First install by USB (esptool --chip esp32s3 write_flash):
0x0      bootloader.bin
0x8000   partition-table.bin
0xf000   ota_data_initial.bin
0x20000  keyra-firmware.bin
Other boards (boards.json): keyra-firmware-<id>.bin at 0x20000 instead.
After that, update from Settings → Firmware update.
OFFSETS
(cd "$dist" && shasum -a 256 ./*.bin > SHA256SUMS)

# The builds take long enough for someone to edit or switch branches in this folder.
[ "$(git rev-parse HEAD)" = "$commit" ] && clean || { echo "the checkout changed during the build: start again" >&2; exit 1; }
node tools/provenance.mjs "$dist" "$tag"
gh release create "$tag" --target "$commit" --title "Keyra $version" --notes-file "$notes" \
  "${assets[@]}" "$dist/bootloader.bin" "$dist/partition-table.bin" \
  "$dist/ota_data_initial.bin" "$dist/flash-offsets.txt" "$dist/boards.json" "$dist/SHA256SUMS" "$dist/provenance.json"
echo "released $tag"
