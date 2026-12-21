#!/usr/bin/env bash
# Copyright 2026 Grancypher. All rights reserved.
#
# 树外编译验证：用 zig 自带的 clang + MinGW 头文件，配合 harness/shim 下的
# base 垫片，在没有 Chromium 源码的机器上真实编译并运行 core 的四个单测。
#
# 能验证什么：C++ 语法、类型、模板实例化、core 五个模块自身的逻辑。
# 不能验证什么：与真实 Chromium base 的 API 吻合度（那要进树编译）。
#
# 用法：
#   ./harness/build_and_test.sh            # 编译 + 运行
#   ./harness/build_and_test.sh --clean    # 先删产物

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
SHIM_DIR="${SCRIPT_DIR}/shim"
CORE_DIR="${REPO_ROOT}/grancypher/core"
OUT_DIR="${SCRIPT_DIR}/out"

# zig 的位置由环境变量覆盖，默认放在仓库外，避免污染 git 工作区。
if [ -z "${ZIG:-}" ]; then
  if command -v zig >/dev/null 2>&1; then
    ZIG="$(command -v zig)"
  elif command -v python >/dev/null 2>&1 && \
       ZIG="$(python -c 'import pathlib, ziglang; print(pathlib.Path(ziglang.__file__).parent / "zig.exe")' 2>/dev/null)"; then
    :
  else
    ZIG="D:/tmp/gc-build/zigpkg/ziglang/zig.exe"
  fi
fi

COMPILER=("${ZIG}" c++)
TARGET_FLAGS=(-target x86_64-windows-gnu)
if [ -n "${CXX:-}" ]; then
  COMPILER=("${CXX}")
  TARGET_FLAGS=()
elif [ ! -x "${ZIG}" ] && [ -x "C:/Qt/Tools/mingw1310_64/bin/g++.exe" ]; then
  COMPILER=("C:/Qt/Tools/mingw1310_64/bin/g++.exe")
  export PATH="C:/Qt/Tools/mingw1310_64/bin:${PATH}"
  TARGET_FLAGS=()
elif [ ! -x "${ZIG}" ]; then
  echo "找不到 zig：${ZIG}" >&2
  echo "用 ZIG=/path/to/zig 指定，或先按 harness/README.md 装好工具链。" >&2
  exit 1
fi

if [ "${1:-}" = "--clean" ]; then
  rm -rf "${OUT_DIR}"
  echo "已清理 ${OUT_DIR}"
  exit 0
fi

mkdir -p "${OUT_DIR}"

SOURCES=(
  "${SHIM_DIR}/shim.cc"
  "${CORE_DIR}/app_settings.cc"
  "${CORE_DIR}/bookmark_native_mirror.cc"
  "${CORE_DIR}/bookmark_store.cc"
  "${CORE_DIR}/cache_content.cc"
  "${CORE_DIR}/cache_dependency.cc"
  "${CORE_DIR}/cache_info.cc"
  "${CORE_DIR}/cache_memory.cc"
  "${CORE_DIR}/cache_policy.cc"
  "${CORE_DIR}/cache_range.cc"
  "${CORE_DIR}/cache_versions.cc"
  "${CORE_DIR}/environment_report.cc"
  "${CORE_DIR}/kernel_command_line.cc"
  "${CORE_DIR}/localization.cc"
  "${CORE_DIR}/profile_manager.cc"
  "${CORE_DIR}/url_check.cc"
  "${CORE_DIR}/update_check.cc"
  "${CORE_DIR}/update_package.cc"
  "${CORE_DIR}/app_settings_unittest.cc"
  "${CORE_DIR}/bookmark_native_mirror_unittest.cc"
  "${CORE_DIR}/bookmark_store_unittest.cc"
  "${CORE_DIR}/cache_content_unittest.cc"
  "${CORE_DIR}/cache_dependency_unittest.cc"
  "${CORE_DIR}/cache_info_unittest.cc"
  "${CORE_DIR}/cache_memory_unittest.cc"
  "${CORE_DIR}/cache_policy_unittest.cc"
  "${CORE_DIR}/cache_range_unittest.cc"
  "${CORE_DIR}/cache_versions_unittest.cc"
  "${CORE_DIR}/environment_report_unittest.cc"
  "${CORE_DIR}/kernel_command_line_unittest.cc"
  "${CORE_DIR}/localization_unittest.cc"
  "${CORE_DIR}/profile_manager_unittest.cc"
  "${CORE_DIR}/update_check_unittest.cc"
  "${CORE_DIR}/update_package_unittest.cc"
  "${SCRIPT_DIR}/game_fit_math_unittest.cc"
  "${SCRIPT_DIR}/host_log_unittest.cc"
  "${SCRIPT_DIR}/network_config_unittest.cc"
)

INCLUDES=(
  "-I${SHIM_DIR}"
  "-I${REPO_ROOT}"
)

# -Wno-unused-parameter 之类不是"放水"：垫片里的空实现天然带未用参数。
FLAGS=(
  -std=c++20
  "${TARGET_FLAGS[@]}"
  -O0
  -g0
  -Wall
  -Wextra
  -Wno-unused-parameter
  -Wno-sign-compare
  -Wno-missing-field-initializers
)

BINARY="${OUT_DIR}/grancypher_unittests.exe"

echo "== 编译 =="
set +e
"${COMPILER[@]}" "${FLAGS[@]}" "${INCLUDES[@]}" "${SOURCES[@]}" -o "${BINARY}" 2>&1 \
  | tee "${OUT_DIR}/build.log"
STATUS=${PIPESTATUS[0]}
set -e

if [ "${STATUS}" -ne 0 ]; then
  echo
  echo "编译失败（exit ${STATUS}）。完整日志：${OUT_DIR}/build.log"
  exit "${STATUS}"
fi

echo
echo "== 运行 =="
set +e
"${BINARY}"
TEST_STATUS=$?
set -e
echo
if [ "${TEST_STATUS}" -eq 0 ]; then
  echo "全部通过。"
else
  echo "有测试失败（exit ${TEST_STATUS}）。"
fi
exit "${TEST_STATUS}"
