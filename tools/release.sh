#!/usr/bin/env bash
# Build a Linux x86_64 release archive and publish it as a GitHub release.
#
# Usage: tools/release.sh VERSION NOTES_FILE
#   e.g. tools/release.sh v0.1.1 /tmp/notes.md
#
# Needs: a clean, pushed main branch and the GitHub CLI (gh) logged in.
set -euo pipefail

VERSION=${1:?usage: tools/release.sh VERSION NOTES_FILE}
NOTES=${2:?usage: tools/release.sh VERSION NOTES_FILE}
ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"

[[ "$VERSION" =~ ^v[0-9]+\.[0-9]+\.[0-9]+$ ]] || { echo "VERSION must look like v1.2.3" >&2; exit 1; }
[ -f "$NOTES" ] || { echo "notes file not found: $NOTES" >&2; exit 1; }
[ "$(git branch --show-current)" = main ] || { echo "not on branch main" >&2; exit 1; }
[ -z "$(git status --porcelain)" ] || { echo "uncommitted changes" >&2; exit 1; }
git fetch -q origin
[ "$(git rev-parse HEAD)" = "$(git rev-parse origin/main)" ] || { echo "main is not pushed" >&2; exit 1; }
! git rev-parse -q --verify "refs/tags/$VERSION" >/dev/null || { echo "tag $VERSION exists" >&2; exit 1; }

NAME="codeview-$VERSION-linux-x86_64"
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT

make -s clean
make -s
mkdir "$OUT/$NAME"
cp codeview README.md "$OUT/$NAME/"
strip "$OUT/$NAME/codeview"
"$OUT/$NAME/codeview" --help >/dev/null # the packed binary must run
tar -C "$OUT" -czf "$OUT/$NAME.tar.gz" "$NAME"
(cd "$OUT" && sha256sum "$NAME.tar.gz" > SHA256SUMS)

gh release create "$VERSION" --target main --title "codeview $VERSION" \
    --notes-file "$NOTES" "$OUT/$NAME.tar.gz" "$OUT/SHA256SUMS"
git fetch -q --tags
