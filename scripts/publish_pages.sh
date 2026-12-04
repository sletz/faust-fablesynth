#!/bin/sh
# Updates the gh-pages branch with the web version: web/ with its compiled
# WebAssembly modules (ignored on main), served by GitHub Pages at
# https://sletz.github.io/faust-fablesynth/web/. Commits locally only; push with
#   git push origin gh-pages
# Run through `make pages`, which rebuilds web/dsp first.
set -eu

root=$(git rev-parse --show-toplevel)
cd "$root"
test -f web/dsp/voice.wasm && test -f web/dsp/effect.wasm || { echo "run make web first" >&2; exit 1; }
source_commit=$(git rev-parse --short HEAD)
work=$(mktemp -d)
trap 'git worktree remove --force "$work" >/dev/null 2>&1 || true; rm -rf "$work"' EXIT

if git show-ref --verify --quiet refs/heads/gh-pages; then
    git worktree add --quiet "$work" gh-pages
else
    git worktree add --quiet --detach "$work"
    (cd "$work" && git checkout --quiet --orphan gh-pages && git rm -rf --quiet .)
fi

rm -rf "$work/web"
mkdir -p "$work/web"
# Every file the page loads, nothing else (no tests, no sources outside web/).
(cd web && find . -type f ! -name '.DS_Store' ! -name 'package.json' -print) | while read -r f; do
    mkdir -p "$work/web/$(dirname "$f")"
    cp "web/$f" "$work/web/$f"
done
cat > "$work/index.html" <<'EOF'
<!doctype html>
<meta charset="utf-8">
<title>FableSynth WT-1 · Faust</title>
<meta http-equiv="refresh" content="0; url=web/">
<a href="web/">FableSynth WT-1 · Faust</a>
EOF
touch "$work/.nojekyll"
cp LICENSE "$work/LICENSE"

cd "$work"
git add -A
if git diff --cached --quiet; then
    echo "gh-pages already up to date"
else
    git commit --quiet -m "Publish the web version from $source_commit"
    echo "gh-pages updated from $source_commit; publish with: git push origin gh-pages"
fi
