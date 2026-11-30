#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD_DIR="${BUILD_DIR:-$ROOT/build-web}"
REMOTE_URL="${REMOTE_URL:-$(git -C "$ROOT" remote get-url origin)}"
BRANCH="${BRANCH:-gh-pages}"

"$ROOT/scripts/build.sh"

STAGING="$(mktemp -d)"
trap 'rm -rf "$STAGING"' EXIT
cp -r "$BUILD_DIR/web/." "$STAGING/"
touch "$STAGING/.nojekyll"

SOURCE_COMMIT="$(git -C "$ROOT" rev-parse --short HEAD 2>/dev/null || echo unknown)"
git -C "$STAGING" init -q -b "$BRANCH"
git -C "$STAGING" add -A
git -C "$STAGING" -c user.name="$(git -C "$ROOT" config user.name)" -c user.email="$(git -C "$ROOT" config user.email)" commit -q -m "Deploy character designer ($SOURCE_COMMIT)"
git -C "$STAGING" push -f "$REMOTE_URL" "$BRANCH"
echo "Deployed $SOURCE_COMMIT to $BRANCH"
