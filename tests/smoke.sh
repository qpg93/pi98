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

output=$("$bin") || fail 'running without arguments should succeed'
[ "$output" = "$help" ] || fail 'running without arguments should show help'

version=$("$bin" --version) || fail '--version should succeed'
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

printf '%s\n' 'CLI smoke tests passed'
