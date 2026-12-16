#!/bin/sh
set -eu

bundle=${1:?usage: bundle.sh /path/to/pi98-source.sh}
source_dir=$(cd "$(dirname "$bundle")" && pwd -P)
root=$(cd "$(dirname "$0")/.." && pwd -P)
smoke=$root/tests/smoke.sh
sandbox=$(mktemp -d)
trap 'rm -rf "$sandbox"' 0
trap 'exit 1' HUP INT TERM

fail() {
    printf '%s\n' "$*" >&2
    exit 1
}

mkdir "$sandbox/copy with spaces"
cd "$sandbox/copy with spaces"
cp "$source_dir/$(basename "$bundle")" pi98-source.sh
sh -n pi98-source.sh
for notice in LICENSE third_party/picojson/LICENSE; do
    awk -v path="$notice" '
        /^    cat > / && index($0, "\"$work/" path "\"") { copying = 1; next }
        copying && /^PI98_SOURCE_[0-9]+_*$/ { exit }
        copying { print }
    ' pi98-source.sh > notice.txt
    cmp "$root/$notice" notice.txt || fail "missing or modified $notice in bundle"
done
sh pi98-source.sh
sh "$smoke" ./pi98
cp pi98 expected
if sh pi98-source.sh; then
    fail 'bundle replaced an existing executable'
fi
cmp pi98 expected
rm pi98 expected

ln -s missing pi98
if sh pi98-source.sh; then
    fail 'bundle accepted a dangling output symlink'
fi
[ -L pi98 ] && [ ! -e missing ] || fail 'bundle changed the dangling output symlink'
rm pi98

if CXX=false sh pi98-source.sh; then
    fail 'bundle accepted a failed compiler'
fi
[ ! -e pi98 ] || fail 'bundle left output after a failed compile'

sed '/^}$/,$d' pi98-source.sh > truncated.sh
if sh truncated.sh 2>/dev/null; then
    fail 'bundle accepted a truncated script'
fi
[ ! -e pi98 ] || fail 'truncated bundle left an output file'
for path in ./.pi98-build.*; do
    [ ! -e "$path" ] || fail 'bundle left a temporary directory'
done
printf '%s\n' 'Source bundle tests passed'
