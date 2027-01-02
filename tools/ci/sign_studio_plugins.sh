#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Signs the plugins that come with Studio, for the release workflow (docs/releasing.md, "The plugins in the packages").
#
#   tools/ci/sign_studio_plugins.sh <folder of .tar files> <output folder> <folder for the key file>
#
# Each .tar contains a folder studio-plugins with one folder for each plugin. The output is a .tar with the same name, in
# which each plugin has a plugin.sig. The script examines each signature with the public key in Studio's list of official
# keys, so a wrong key stops the release here. It reads the key from the environment: PLUGIN_SIGNING_KEY (the text of the
# PEM file) and, for a key that has one, PLUGIN_SIGNING_PASSPHRASE. VSS_PLUGIN_KEY_LIST names a different key list, for
# the test.

set -euo pipefail

in=$(cd "${1:?a folder of .tar files}" && pwd)
mkdir -p "${2:?an output folder}"
out=$(cd "$2" && pwd)
key="${3:?a folder for the key file}/plugin-signing.key"
tools=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
list=${VSS_PLUGIN_KEY_LIST:-$tools/../libs/vss_plugin/keys/official-keys.payload.json}
: "${PLUGIN_SIGNING_KEY:?is not set}"

work=$(mktemp -d)
trap 'rm -rf "$key" "$work"' EXIT
(umask 077 && printf '%s\n' "$PLUGIN_SIGNING_KEY" > "$key")
passphrase=()
if [ -n "${PLUGIN_SIGNING_PASSPHRASE:-}" ]; then passphrase=(--passphrase-env PLUGIN_SIGNING_PASSPHRASE); fi

# The id and the public key of the first key that signs plugins.
read -r key_id public_key < <(python3 - "$list" <<'PY'
import json
import sys

keys = [k for k in json.load(open(sys.argv[1], encoding="utf-8"))["keys"] if k["purpose"] == "plugin"]
print(keys[0]["key_id"], keys[0]["public_key"])
PY
)

count=0
for archive in "$in"/*.tar; do
  tree="$work/$(basename "$archive" .tar)"
  mkdir "$tree"
  tar -xf "$archive" -C "$tree"
  for plugin in "$tree"/studio-plugins/*/; do
    plugin=${plugin%/}
    python3 "$tools/plugin_sign.py" plugin --key "$key" --key-id "$key_id" --plugin "$plugin" \
      ${passphrase[@]+"${passphrase[@]}"}
    python3 "$tools/plugin_sign.py" verify --public-key "$public_key" --purpose plugin "$plugin/plugin.sig"
    count=$((count + 1))
  done
  tar -cf "$out/$(basename "$archive")" -C "$tree" studio-plugins
done
test "$count" -gt 0
echo "Signed $count plugin folder(s) with $key_id."
