#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 Patrick Demichiel
# Prints the release notes of one version: its section of CHANGELOG.md, then the notes every release carries.
#   plugin/release-notes.sh 1.2.3
# Fails when the changelog has no section "## 1.2.3 ...".
set -euo pipefail

version=${1:?usage: release-notes.sh <version>}
root=$(cd "$(dirname "$0")/.." && pwd)

notes=$(awk -v v="$version" '/^## / { on = ($2 == v); next } on' "$root/CHANGELOG.md")
if [ -z "$(printf '%s' "$notes" | tr -d '[:space:]')" ]; then
	echo "CHANGELOG.md has no section for $version" >&2
	exit 1
fi

printf '%s\n' "$notes"
cat <<'NOTES'

---

**Before you start:** Echo Dock contains no firmware. You add the image read from your own module's SPI flash chip; the README in the download explains how.

Free software under the GNU AGPL, version 3, with no warranty. The licences of all parts are in the `licenses` folder of each download.

Line 6, ToneCore and Echo Park are trademarks of Yamaha Guitar Group, Inc. Echo Dock is an independent project, not affiliated with or endorsed by Yamaha Guitar Group or Line 6.
NOTES
