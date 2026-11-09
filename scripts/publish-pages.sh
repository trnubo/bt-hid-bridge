#!/usr/bin/env bash
# Updates the gh-pages branch from web/ (without its tests), plus the README
# and its images, which the page shows while no bridge is connected. Commits
# locally; push with: git push origin gh-pages
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"
[[ -z $(git status --porcelain web README.md docs/images LICENSE) ]] ||
    { echo "commit web/, README.md, docs/images and LICENSE first" >&2; exit 1; }
rev=$(git rev-parse --short HEAD)
tmp=$(mktemp -d)
trap 'git worktree remove --force "$tmp" 2>/dev/null || rm -rf "$tmp"' EXIT
git worktree add -q "$tmp" gh-pages
find "$tmp" -mindepth 1 -maxdepth 1 ! -name .git -exec rm -rf {} +
cp -r web/index.html web/style.css web/js README.md LICENSE "$tmp"/
mkdir -p "$tmp/docs" && cp -r docs/images "$tmp/docs/"
touch "$tmp/.nojekyll"
git -C "$tmp" add -A
if git -C "$tmp" diff --cached --quiet; then
    echo "gh-pages already matches $rev"
else
    git -C "$tmp" commit -q -m "Web page from main $rev"
    echo "gh-pages updated from $rev; push with: git push origin gh-pages"
fi
