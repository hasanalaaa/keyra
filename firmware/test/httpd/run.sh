#!/usr/bin/env bash
# Runs keyra_api/src/paced.cpp on ESP-IDF's own HTTP server, compiled for this
# machine with small stand-ins for FreeRTOS, logging and events (shim/). Needs
# the ESP-IDF source and clang; uses only 127.0.0.1. About a minute.
#   firmware/test/httpd/run.sh            must pass
#   firmware/test/httpd/run.sh --unpaced  the bare server: must fail
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
api="$here/../../components/keyra_api/src"
idf="${IDF_PATH:-$HOME/esp/esp-idf-v6.0.2}/components"
out="$(mktemp -d)"
trap 'rm -rf "$out"' EXIT

inc=(-include "$here/shim/prefix.h" -I"$here/shim" -I"$idf/esp_common/include" -I"$idf/esp_http_server/include"
     -I"$idf/esp_http_server/src" -I"$idf/esp_http_server/src/util" -I"$idf/http_parser" -I"$api")
san=(-g -fsanitize=address,undefined)
send=(-Dsend=keyra_test_send)  # paced_test.cpp
for f in httpd_main httpd_parse httpd_sess httpd_txrx httpd_uri util/ctrl_sock; do
  clang "${san[@]}" -w "${inc[@]}" "${send[@]}" -c "$idf/esp_http_server/src/$f.c" -o "$out/$(basename "$f").o"
done
clang "${san[@]}" -w -I"$idf/http_parser" -c "$idf/http_parser/http_parser.c" -o "$out/http_parser.o"
cxx=(clang++ -std=c++20 -Wall -Wextra -Wno-missing-field-initializers "${san[@]}" "${inc[@]}")
"${cxx[@]}" "${send[@]}" -c "$api/paced.cpp" -o "$out/paced.o"
"${cxx[@]}" "$here/paced_test.cpp" "$api/pace.cpp" "$out"/*.o -pthread -o "$out/paced_test"
"$out/paced_test" "$@"
