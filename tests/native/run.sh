#!/usr/bin/env bash
# Runs the native backend tests on a connected arm64 phone.
#
#   tests/native/run.sh <path to backend_emu_test binary>
#
# Build the binary first (from the repo root):
#   $NDK/toolchains/llvm/prebuilt/<host>/bin/clang++ --target=aarch64-linux-android30 \
#     -std=c++17 -O1 -Wall -Wextra -I opg3d/src/main/cpp tests/native/backend_emu_test.cpp \
#     -static-libstdc++ -llog -o backend_emu_test
#
# The game is force-stopped first: the "http" phase must own port 47317 and
# would otherwise join the game's backend as a LAN client. Any existing
# /data/local/tmp/opg3d-backend is moved aside and restored afterwards. The
# game's own state (in its private app folder) is never touched.
set -u
BIN="${1:?path to backend_emu_test}"
ADB="${ADB:-adb}"
DIR=/data/local/tmp/redux-native-test
STATE=/data/local/tmp/opg3d-backend

"$ADB" shell am force-stop com.pixel.gun3d
"$ADB" shell "mkdir -p $DIR && rm -rf $STATE.testbak && { [ -e $STATE ] && mv $STATE $STATE.testbak; true; }"
"$ADB" push "$BIN" "$DIR/backend_emu_test" > /dev/null
"$ADB" shell chmod 755 "$DIR/backend_emu_test"

failed=0
run_phase() {
    "$ADB" shell "cd $DIR && ./backend_emu_test $1"
    local code=$?
    echo "EXIT $1 = $code"
    [ "$code" -eq 0 ] || failed=1
}
"$ADB" shell "rm -rf $STATE"
run_phase create
run_phase restart      # a new process over the state "create" left
run_phase threads
run_phase http
run_phase corrupt      # last: it overwrites the state file on purpose

"$ADB" shell "rm -rf $STATE $DIR; { [ -e $STATE.testbak ] && mv $STATE.testbak $STATE; true; }"
echo "OVERALL $([ $failed -eq 0 ] && echo PASS || echo FAIL)"
exit $failed
