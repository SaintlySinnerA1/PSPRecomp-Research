#!/bin/sh
# Makes the copy of the history that goes to GitHub: a fresh clone of the
# given branches with game-derived paths removed from EVERY commit and our own
# authorship re-attributed, then the publish check over the whole history.
# The local repository is not touched.
#
#   EXPORT_NAME=<public name> EXPORT_EMAIL=<id+user@users.noreply.github.com> \
#   sh tools/export_for_github.sh <export dir> <branch> [<branch>...]
#
# Authorship: commits by anyone without a GitHub no-reply address (our own,
# made with a personal e-mail) are re-attributed to EXPORT_NAME/EXPORT_EMAIL.
# Upstream authors (no-reply addresses) keep their name: their credit stays.
#
# Then, in the export dir (only after the check passes and the owner agreed):
#   git remote add origin https://github.com/<owner>/<repo>.git
#   git push origin --all && git push origin --tags
set -eu
: "${EXPORT_NAME:?set EXPORT_NAME (the public author name)}"
: "${EXPORT_EMAIL:?set EXPORT_EMAIL (a GitHub no-reply address)}"
[ $# -ge 2 ] || { echo "usage: $0 <export dir> <branch>..."; exit 2; }
src=$(git rev-parse --show-toplevel)
out=$1; shift
[ ! -e "$out" ] || { echo "$out exists; remove it first"; exit 1; }

git clone --no-local --no-checkout "$src" "$out"
cd "$out"
git checkout -q --detach
for b in "$@"; do git branch -f "$b" "origin/$b"; done
git remote remove origin
git tag -l | xargs -r git tag -d >/dev/null   # local tags are not published

# Paths that were committed upstream or earlier and must not be published.
# Keep this list in step with .gitignore and tools/publish_check.js.
strip='profiles/vcs/generated'

export EXPORT_NAME EXPORT_EMAIL
FILTER_BRANCH_SQUELCH_WARNING=1 git filter-branch -f --prune-empty \
    --env-filter '
        case "$GIT_AUTHOR_EMAIL" in
            *@users.noreply.github.com|*@github.com) ;;
            *) GIT_AUTHOR_NAME=$EXPORT_NAME; GIT_AUTHOR_EMAIL=$EXPORT_EMAIL ;;
        esac
        case "$GIT_COMMITTER_EMAIL" in
            *@users.noreply.github.com|*@github.com) ;;
            *) GIT_COMMITTER_NAME=$EXPORT_NAME; GIT_COMMITTER_EMAIL=$EXPORT_EMAIL ;;
        esac
        export GIT_AUTHOR_NAME GIT_AUTHOR_EMAIL GIT_COMMITTER_NAME GIT_COMMITTER_EMAIL' \
    --index-filter "git rm -r -q --cached --ignore-unmatch $strip" -- "$@"
rm -rf .git/refs/original
git reflog expire --expire=now --all
git gc -q --prune=now --aggressive

for b in "$@"; do
    git checkout -q "$b"
    node "$src/tools/publish_check.js" --history || { echo "publish check FAILED on $b"; exit 1; }
done
echo "authors after export:"; git log --all --format="  %an <%ae>" | sort -u
echo "export ready in $out (no remote set)"
