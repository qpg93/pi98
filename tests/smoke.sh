#!/bin/sh
set -eu

bin=${1:?usage: smoke.sh /path/to/pi98}

fail() {
    printf '%s\n' "$*" >&2
    exit 1
}

help=$("$bin" --help) || fail '--help should succeed'
case "$help" in
    'Usage: pi98 '*) ;;
    *) fail 'missing usage text' ;;
esac

[ "$("$bin" -h)" = "$help" ] || fail '-h must match --help'
printf '%s\n' "$help" | awk '
    length > 78 { exit 1 }
    description { if ($0 !~ /^      [^ ]/) exit 1; count++; description = 0 }
    /^  -/ { description = 1 }
    END { if (description || count < 20) exit 1 }
' || fail 'expected separate, indented option descriptions within 78 columns'

version=$("$bin" --version) || fail '--version should succeed'
[ "$("$bin" -V)" = "$version" ] || fail '-V must match --version'
case "$version" in
    'pi98 '[0-9]*) ;;
    *) fail 'unexpected --version output' ;;
esac

expect_usage_error() {
    status=0
    output=$("$bin" "$@" 2>&1) || status=$?
    [ "$status" -eq 2 ] || fail "expected exit status 2 for $*, got $status"
    case "$output" in
        *--help*) ;;
        *) fail "expected a help hint for $*" ;;
    esac
}

expect_usage_error --unknown
expect_usage_error --version extra
expect_usage_error --provider
expect_usage_error --check-config extra

printf '%s\n' 'CLI smoke tests passed'
