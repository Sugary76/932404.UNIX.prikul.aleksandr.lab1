#!/bin/sh
set -u

PROG=${0##*/}
TEMP_DIR=''; child=''; rc=0

err() { printf '%s: %s\n' "$PROG" "$*" >&2; }

clean() {
    rc=$?
    if [ -n "$TEMP_DIR" ]; then rm -rf -- "$TEMP_DIR" || :; fi
    exit "$rc"
}
on_sig() {
    if [ -n "$child" ]; then
        kill -TERM "$child" 2>/dev/null || :
        kill -KILL "$child" 2>/dev/null || :
    fi
    exit "$((128 + $1))"
}
trap clean EXIT
trap 'on_sig 1' HUP; trap 'on_sig 2' INT
trap 'on_sig 3' QUIT; trap 'on_sig 15' TERM

run() {
    "$@" >"$TEMP_DIR/build.log" 2>&1 &
    child=$!
    rc=0
    wait "$child" || rc=$?
    child=''
}

[ $# -eq 1 ] || { err "usage: $PROG <file.c|.cpp|.tex>"; exit 2; }

FILE=$1
DIR=$(CDPATH= cd -- "$(dirname -- "$FILE")" && pwd -P) || { err "cannot resolve dir"; exit 3; }
BASE=$(basename -- "$FILE")
SRC=$DIR/$BASE
[ -f "$SRC" ] || { err "not a regular file: $SRC"; exit 3; }
[ -r "$SRC" ] || { err "not readable: $SRC"; exit 3; }

case ${BASE##*.} in
    c)          KIND=c;   RE='^[[:space:]]*(//|/\*|\*).*Output:' ;;
    cc|cpp|cxx) KIND=cxx; RE='^[[:space:]]*(//|/\*|\*).*Output:' ;;
    tex)        KIND=tex; RE='^[[:space:]]*%.*Output:' ;;
    *) err "unsupported extension: .${BASE##*.}"; exit 5 ;;
esac

NAME=$(grep -E -e "$RE" -- "$SRC" | head -n 1 | sed \
        -e 's/.*Output:[[:space:]]*//' \
        -e 's/[[:space:]]*\*\/[[:space:]]*$//' \
        -e 's/[[:space:]].*$//')
[ -n "$NAME" ] || { err "no 'Output: <name>' comment in $SRC"; exit 4; }
case $NAME in
    */*|.|..|"$BASE") err "bad output name: '$NAME'"; exit 4 ;;
esac

case $KIND in
    c)   command -v "${CC:-cc}"   >/dev/null 2>&1 || { err "no C compiler";   exit 6; } ;;
    cxx) command -v "${CXX:-c++}" >/dev/null 2>&1 || { err "no C++ compiler"; exit 6; } ;;
    tex) command -v pdflatex      >/dev/null 2>&1 || { err "no pdflatex";     exit 6; } ;;
esac

TEMP_DIR=$(mktemp -d "${TMPDIR:-/tmp}/build.XXXXXXXX") || { err "mktemp failed"; exit 9; }
cd -- "$TEMP_DIR" || exit 9

case $KIND in
    c)   run "${CC:-cc}"  -std=c11   -Wall -Wextra -I"$DIR" "$SRC" -o "$NAME" -lm ;;
    cxx) run "${CXX:-c++}" -std=c++17 -Wall -Wextra -I"$DIR" "$SRC" -o "$NAME" -lm ;;
    tex) cp -- "$SRC" source.tex || exit 7
         TEXINPUTS=$DIR:; export TEXINPUTS
         run pdflatex -interaction=nonstopmode -halt-on-error -jobname=build source.tex
         if [ "$rc" -eq 0 ]; then mv -- build.pdf "$NAME" || rc=$?; fi ;;
esac

if [ "$rc" -ne 0 ]; then
    cat -- "$TEMP_DIR/build.log" >&2
    err "build failed (status $rc)"
    exit 7
fi
[ -f "$NAME" ] || { err "build produced no '$NAME'"; exit 7; }

mv -f -- "$NAME" "$DIR/$NAME" || { err "cannot install into $DIR"; exit 8; }
printf '%s\n' "$DIR/$NAME"
exit 0
