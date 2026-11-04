#!/usr/bin/env bash
# Decode the firmware's HID report descriptors with hid-decode and diff
# against the checked-in expected output.
#
#   check_descriptors.sh <dump_report_desc> <hid-decode> <expected_dir> [--update]
set -euo pipefail

dump=$1
decode=$2
expected=$3
update=${4:-}

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

"$dump" "$work"
status=0
for bin in "$work"/iface*.bin; do
    name=$(basename "$bin" .bin)
    "$decode" "$bin" > "$work/$name.txt"
    if [[ $update == --update ]]; then
        cp "$work/$name.txt" "$expected/$name.txt"
        echo "updated $expected/$name.txt"
    elif ! diff -u "$expected/$name.txt" "$work/$name.txt"; then
        echo "MISMATCH: $name (re-run with --update after reviewing the change)" >&2
        status=1
    fi
done
exit $status
