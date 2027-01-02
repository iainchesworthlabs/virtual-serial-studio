#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Signs the plugins that come with Studio, for the release workflow (docs/releasing.md, "The plugins in the packages").
#
#   tools/ci/sign_studio_plugins.sh <folder of .tar files> <output folder> <folder for the key file>
#
# Each .tar contains a folder studio-plugins with one folder for each plugin. The output is a .tar with the same name, in
# which each plugin has a plugin.sig. Before it signs, the script writes two things in plugin.json that Studio requires
# from an official plugin: the list of files with their sizes and SHA-512 checksums, and the last day on which the plugin
# runs (`not_after`), which is the last day of the signing key. The script examines each signature with the public key in Studio's list of official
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

# The id, the public key and the last day of the first key that signs plugins.
read -r key_id public_key last_day < <(python3 - "$list" <<'PY'
import json
import sys

keys = [k for k in json.load(open(sys.argv[1], encoding="utf-8"))["keys"] if k["purpose"] == "plugin"]
print(keys[0]["key_id"], keys[0]["public_key"], keys[0]["valid_to"])
PY
)

# Writes `files` and `not_after` in the manifest of a plugin folder.
complete_manifest()
{
  python3 - "$1" "$last_day" <<'PY'
import hashlib
import json
import pathlib
import sys

folder = pathlib.Path(sys.argv[1])
manifest_file = folder / "plugin.json"
manifest = json.loads(manifest_file.read_text(encoding="utf-8"))
manifest["not_after"] = sys.argv[2]
manifest["files"] = [
    {
        "path": file.relative_to(folder).as_posix(),
        "size": file.stat().st_size,
        "sha512": hashlib.sha512(file.read_bytes()).hexdigest(),
    }
    for file in sorted(folder.rglob("*"))
    if file.is_file() and file not in (manifest_file, folder / "plugin.sig")
]
manifest_file.write_text(json.dumps(manifest, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
PY
}

count=0
for archive in "$in"/*.tar; do
  tree="$work/$(basename "$archive" .tar)"
  mkdir "$tree"
  tar -xf "$archive" -C "$tree"
  for plugin in "$tree"/studio-plugins/*/; do
    plugin=${plugin%/}
    complete_manifest "$plugin"
    python3 "$tools/plugin_sign.py" plugin --key "$key" --key-id "$key_id" --plugin "$plugin" \
      ${passphrase[@]+"${passphrase[@]}"}
    python3 "$tools/plugin_sign.py" verify --public-key "$public_key" --purpose plugin "$plugin/plugin.sig"
    count=$((count + 1))
  done
  tar -cf "$out/$(basename "$archive")" -C "$tree" studio-plugins
done
test "$count" -gt 0
echo "Signed $count plugin folder(s) with $key_id."
