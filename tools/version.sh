#!/bin/bash
# The version, which the file VERSION holds: X.Y.Z, shown in Settings and used by every installer. A release is the git tag vX.Y.Z.
#   tools/version.sh            shows it, and how it stands to the tags
#   tools/version.sh 1.2.0      sets it. Then build the installers and commit
#   tools/version.sh tag        tags the last commit with it; "git push origin main vX.Y.Z" puts both on GitHub
#   tools/version.sh check      fails if the tag of this version is already on another commit (tools/installer.sh asks)
set -eu
cd "$(dirname "$0")/.."
good() { [[ $1 =~ ^(0|[1-9][0-9]*)\.(0|[1-9][0-9]?)\.(0|[1-9][0-9]?)$ ]] || { echo "\"$1\" is not a version: X.Y.Z, with Y and Z at most 99"; exit 1; }; }
V=$(cat VERSION); good "$V"
at() { git rev-parse -q --verify "refs/tags/v$V^{commit}" 2>/dev/null || true; }
check() {
    [ -z "$(at)" ] || { [ "$(at)" = "$(git rev-parse HEAD)" ] && [ -z "$(git status --porcelain)" ]; } ||
        { echo "v$V is already tagged, and this is not what was tagged. Set a new version: tools/version.sh X.Y.Z"; exit 1; }
}
case ${1:-} in
"") echo "$V"; if [ -n "$(at)" ]; then echo "v$V is the commit $(git rev-parse --short "$(at)")"; else echo "v$V is not tagged yet"; fi ;;
check) check ;;
tag)
    [ -z "$(git status --porcelain)" ] || { echo "commit first: a tag is of a commit"; exit 1; }
    [ -z "$(at)" ] || { echo "v$V exists already"; exit 1; }
    git tag -a "v$V" -m "v$V"
    echo "v$V is $(git rev-parse --short HEAD). Now: git push origin $(git branch --show-current) v$V" ;;
*) N=${1#v}; good "$N"; echo "$N" > VERSION; echo "$V -> $N" ;;
esac
