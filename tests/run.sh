#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT

run_test() {
    name=$1
    shift
    "${CC:-cc}" -std=gnu17 -Wall -Wextra -Werror -O2 -fsanitize=address,undefined \
        -DSD_MOUNT_PATH='"."' -Itests/stubs -Icomponents/camera -Icomponents/camera/include -Icomponents/oled -Icomponents/nmea_feed/include \
        -Icomponents/file_manager -Icomponents/file_manager/include \
        "tests/${name}_test.c" "$@" -o "$out/$name"
    "$out/$name"
}

run_test gps_overlay components/nmea_feed/nmea_helper.c
run_test oled components/oled/screen.c components/camera/gps_overlay.c
run_test file_manager components/file_manager/file_manager.c
run_test clip_storage components/camera/clip_storage.c components/camera/mp4.c components/file_manager/file_manager.c
run_test mp4 components/camera/mp4.c
run_test mp4_write
