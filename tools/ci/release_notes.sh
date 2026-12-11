#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
#
# The `notes-script` of the shared publish workflow, run as
# `bash <this> <dist> <output-file> <version> <tag> <signed>`. It writes the release notes, short
# enough for GitHub's limit (tools/ci/release_notes.py, docs/releasing.md).

set -euo pipefail

output=${2:?usage: release_notes.sh <dist> <output-file> <version> <tag> <signed>}
version=${3:?usage: release_notes.sh <dist> <output-file> <version> <tag> <signed>}
tag=${4:?usage: release_notes.sh <dist> <output-file> <version> <tag> <signed>}

python3 "$(dirname "${BASH_SOURCE[0]}")/release_notes.py" --version "$version" --tag "$tag" --out "$output"
