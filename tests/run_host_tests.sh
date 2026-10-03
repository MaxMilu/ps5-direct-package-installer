#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
test_dir="$PWD/.build-tmp/helper-tests"
mkdir -p "$test_dir"
flags=(-std=c++20 -O1 -Wall -Wextra -Wpedantic -Iinclude -pthread "-DSINGLEDPI_LOG_DIR=\"$test_dir\"")
g++ "${flags[@]}" -DSINGLEDPI_DEBUG_LOG tests/helper_native_mock.cpp source/install_helper_main.cpp source/helper_ipc.cpp source/diagnostics.cpp -o "$test_dir/helper"
g++ "${flags[@]}" -DSINGLEDPI_DEBUG_LOG tests/test_helper.cpp source/install_helper.cpp source/helper_ipc.cpp source/diagnostics.cpp -o "$test_dir/test-helper"
"$test_dir/test-helper" "$test_dir/helper"
g++ "${flags[@]}" -ffunction-sections -fdata-sections -DSYS_thr_set_name=0 -Ithird_party/tiny-json \
    tests/test_protocol.cpp source/diagnostics.cpp third_party/tiny-json/tiny-json.cpp -Wl,--gc-sections -o "$test_dir/test-protocol"
"$test_dir/test-protocol"
g++ "${flags[@]}" -DSINGLEDPI_DEBUG_LOG tests/test_diagnostics.cpp source/diagnostics.cpp -o "$test_dir/test-diagnostics"
"$test_dir/test-diagnostics"
g++ -std=c++20 -O1 -Wall -Wextra -Wpedantic -Iinclude "-DSINGLEDPI_LOG_DIR=\"$test_dir/log-disabled\"" \
    tests/test_logging_disabled.cpp source/diagnostics.cpp -o "$test_dir/test-logging-disabled"
"$test_dir/test-logging-disabled"
