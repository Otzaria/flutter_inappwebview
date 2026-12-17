#!/usr/bin/env sh
set -eu

script_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
build_dir=$(mktemp -d)
trap 'rm -rf "$build_dir"' EXIT HUP INT TERM
cxx=${CXX:-c++}
# CXXFLAGS can enable ThreadSanitizer in CI or a local diagnostics run.
# Intentional splitting follows the usual CXXFLAGS convention.
# shellcheck disable=SC2086
"$cxx" ${CXXFLAGS:-} -pthread -std=c++17 -Wall -Wextra -Werror \
  "$script_dir/current_call_test_main.cpp" \
  "$script_dir/../types/current_call.cpp" \
  -o "$build_dir/current_call_test"
"$build_dir/current_call_test"
