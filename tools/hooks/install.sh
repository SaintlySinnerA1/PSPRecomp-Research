#!/bin/sh
# Installs the project's git hooks into the repository's shared hooks folder,
# so every worktree of this clone uses them (whatever branch it is on), and
# makes the upstream remote fetch-only.
#   sh tools/hooks/install.sh [upstream-remote]   (default: origin)
# Run it again after changing tools/hooks/ or tools/publish_check.js.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
common=$(git rev-parse --git-common-dir)
mkdir -p "$common/hooks"
for h in pre-commit pre-push; do
    cp "$here/$h" "$common/hooks/$h"
    chmod +x "$common/hooks/$h"
    echo "installed $h -> $common/hooks/$h"
done
# A copy of the check for branches whose own tools/publish_check.js is older.
cp "$here/../publish_check.js" "$common/hooks/publish_check.js"
if [ -n "$(git config --get core.hooksPath || true)" ]; then
    echo "note: core.hooksPath is set; git reads hooks from there instead"
fi

# Upstream is read-only: the remote this project grew from is fetched, never
# pushed to. A fork's own origin (its PSPRecomp-Research copy) is left alone.
up=${1:-origin}
url=$(git remote get-url "$up" 2>/dev/null || true)
if [ -n "$url" ]; then
    case "$url" in
        *PSPRecomp-Research*) echo "$up is this project's own repository ($url): pushes left on" ;;
        *) git remote set-url --push "$up" "DISABLED-upstream-is-read-only"
           echo "$up ($url): fetch only; pushing to it is disabled" ;;
    esac
fi
