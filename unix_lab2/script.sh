#!/bin/sh
set -eu

trap 'exit 0' INT TERM

SHARED_DIR="${SHARED_DIR:-/shared}"

LOCK_FILE="$SHARED_DIR/.lock"
SEQ=0

CONTAINER_ID=$(dd if=/dev/urandom bs=8 count=1 2>/dev/null | od -An -tx1 | tr -d ' \n')
[ -n "$CONTAINER_ID" ] || CONTAINER_ID="unknown-$$"

exec 9>"$LOCK_FILE"

while :; do
    flock -x 9

    i=1
    while [ -e "$SHARED_DIR/$(printf '%03d' "$i")" ]; do
        i=$((i + 1))
    done

    NAME=$(printf '%03d' "$i")
    touch "$SHARED_DIR/$NAME"

    flock -u 9
    SEQ=$((SEQ + 1))
    printf '%s %s\n' "$CONTAINER_ID" "$SEQ" > "$SHARED_DIR/$NAME"

    sleep 1
    rm -f "$SHARED_DIR/$NAME"
    sleep 1
done