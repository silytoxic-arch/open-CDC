#!/bin/bash
set -euo pipefail

if [[ $# -lt 1 || $# -gt 2 || ! -d "${1:-}" || ( $# == 2 && "$2" != --interactive ) ]]; then
    printf 'Usage: %s /path/to/OpenCDC.app [--interactive]\n' "$0" >&2
    exit 2
fi
interactive=0
if [[ $# == 2 ]]; then
    interactive=1
fi
cold=${OPENCDC_MACOS_CHECK_COLD_PROJECT:-}
warm=${OPENCDC_MACOS_CHECK_WARM_PROJECT:-}
if [[ $interactive == 1 && ( -z "$cold" || -z "$warm" ) ]]; then
    printf 'Interactive verification requires explicit cold and warm project fixtures.\n' >&2
    exit 2
fi

script_dir=$(cd -- "$(dirname -- "$0")" && pwd)
app=$(cd -- "$1" && pwd -P)
/usr/bin/codesign --verify --deep --strict "$app"

scratch=$(mktemp -d "${TMPDIR:-/tmp}/opencdc-launch-check.XXXXXX")
check_finished=0
cleanup() {
    local status=$?
    trap - EXIT
    # A setup failure must never look like a successful native verification.
    if [[ $status == 0 && $check_finished != 1 ]]; then
        printf 'Native verification did not complete; startup was not verified.\n' >&2
        status=1
    fi
    rm -f -- "$scratch/check-app-launch" "$scratch/project-receipt" "$scratch/project-receipt.status.json" || status=1
    rmdir -- "$scratch" || status=1
    exit "$status"
}
trap cleanup EXIT
xcrun clang -fobjc-arc -Wall -Wextra -Werror -framework AppKit -framework CoreGraphics \
    "$script_dir/check-app-launch.m" -o "$scratch/check-app-launch"

arguments=("$app")
if [[ -n "$cold" || -n "$warm" ]]; then
    if [[ ! -f "$cold" || ! -f "$warm" || "$cold" == "$warm" ]]; then
        printf 'Set OPENCDC_MACOS_CHECK_COLD_PROJECT and OPENCDC_MACOS_CHECK_WARM_PROJECT to distinct files.\n' >&2
        exit 2
    fi
    arguments+=("$cold" "$warm" "$scratch/project-receipt")
fi
if [[ $interactive == 1 ]]; then
    arguments+=(--interactive)
fi

checker_pid=
trap '[[ -z "$checker_pid" ]] || kill -TERM "$checker_pid" 2>/dev/null || true' HUP INT TERM
"$scratch/check-app-launch" "${arguments[@]}" &
checker_pid=$!
# A trapped signal interrupts wait before the checker has finished closing the app.
while true; do
    status=0
    wait "$checker_pid" || status=$?
    if ! kill -0 "$checker_pid" 2>/dev/null; then
        check_finished=1
        exit "$status"
    fi
done
