#!/bin/sh
# Build or update the local technical reference library (docs/REFERENCES.md).
#
#   sh tools/refs/fetch_refs.sh [library dir]     default: $PSPRECOMP_REFS or C:/dev/refs
#
# Third-party sources are downloaded OUTSIDE this repository, each with its own
# licence file, and are never committed or published from here. Shallow clones
# only (~80 MB in all); PPSSPP is a sparse checkout of the emulation folders.
# Re-run any time to update; PROVENANCE.tsv records what was fetched and when.
set -eu
lib=${1:-${PSPRECOMP_REFS:-C:/dev/refs}}
src="$lib/sources"
mkdir -p "$src"
export MSYS_NO_PATHCONV=1   # Git Bash: keep /patterns as patterns

clone() { # name url branch
    if [ -d "$src/$1/.git" ]; then
        git -C "$src/$1" fetch -q --depth 1 origin "$3" && git -C "$src/$1" reset -q --hard FETCH_HEAD
    else
        git clone -q --depth 1 -b "$3" "$2" "$src/$1"
    fi
}

clone pspsdk    https://github.com/pspdev/pspsdk.git          master
clone uofw      https://github.com/uofw/uofw.git              master
clone vfpu-docs https://github.com/pspdev/vfpu-docs.git       master
clone upspd     https://github.com/uofw/upspd.git             gh-pages
clone psp-re    https://github.com/psp-re/psp-re.github.io.git code
clone upspd-wiki https://github.com/uofw/upspd.wiki.git     master

if [ ! -d "$src/ppsspp/.git" ]; then
    git clone -q --depth 1 --filter=blob:none --sparse https://github.com/hrydgard/ppsspp.git "$src/ppsspp"
fi
git -C "$src/ppsspp" sparse-checkout set --no-cone '/*.md' '/LICENSE.TXT' \
    '/Core/HLE/' '/Core/MIPS/' '/Core/ELF/' '/Core/FileSystems/' '/Core/Dialog/' '/Core/MemMap*' \
    '/GPU/GPUCommon*' '/GPU/ge_constants.h' '/GPU/GPUState*' '/GPU/Common/' '/GPU/Software/' '/Common/Math/'
git -C "$src/ppsspp" pull -q --depth 1 origin master 2>/dev/null || true

# The VFPU manual as published (the repo holds only its generator), plus a
# plain-text copy that grep can search.
mkdir -p "$src/vfpu-docs-site"
curl -sSfL -o "$src/vfpu-docs-site/index.html" https://pspdev.github.io/vfpu-docs/
curl -sSfL -o "$src/vfpu-docs-site/docs.pdf"   https://pspdev.github.io/vfpu-docs/docs.pdf
node "$(dirname "$0")/html2text.js" "$src/vfpu-docs-site/index.html" "$src/vfpu-docs-site/vfpu.txt"

{
    printf 'source\turl\tcommit\tfetched\n'
    for d in pspsdk uofw vfpu-docs upspd upspd-wiki psp-re ppsspp; do
        printf '%s\t%s\t%s\t%s\n' "$d" "$(git -C "$src/$d" remote get-url origin)" \
            "$(git -C "$src/$d" rev-parse --short HEAD)" "$(date -u +%Y-%m-%d)"
    done
    printf 'vfpu-docs-site\thttps://pspdev.github.io/vfpu-docs/\t-\t%s\n' "$(date -u +%Y-%m-%d)"
} > "$lib/PROVENANCE.tsv"
cp "$(dirname "$0")/LIBRARY_README.md" "$lib/README.md"
echo "reference library ready: $lib"
cat "$lib/PROVENANCE.tsv"
