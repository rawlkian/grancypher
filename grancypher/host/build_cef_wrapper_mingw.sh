#!/usr/bin/env bash
# Copyright 2026 Grancypher. All rights reserved.
#
# 用 MinGW GCC 重新编译 libcef_dll_wrapper。
#
# 为什么需要单独一份：CEF 的 C++ 包装层是**静态库**，它的目标文件里带着
# std::string / std::vector 之类的实现细节。之前用 zig（clang + libc++）
# 编的那份，和现在 Qt 用的 MinGW GCC（libstdc++）**不是同一套标准库**，
# 混着链会在运行期炸得莫名其妙（字符串析构、容器布局全对不上）。
#
# 换 UI 到 Qt 之后，整个进程只有一个编译器，所以这份也必须用 MinGW GCC 编。
#
# 用法：bash grancypher/host/build_cef_wrapper_mingw.sh
# 产物：$CEF_WRAPPER_MINGW（默认 D:/GrancypherToolchain/wrapper/libcef_dll_wrapper_mingw.a）

set -euo pipefail

MINGW_BIN="${MINGW_BIN:-D:/Qt/Tools/mingw1310_64/bin}"
export PATH="${MINGW_BIN}:${PATH}"
CXX="${MINGW_BIN}/g++.exe"
AR="${MINGW_BIN}/ar.exe"

CEF_ROOT="${CEF_ROOT:-D:/GrancypherToolchain/cef_binary_156.0.14+g4fa4ab5+chromium-156.0.8078.48_windows64_minimal}"
CEF_WRAPPER_MINGW="${CEF_WRAPPER_MINGW:-D:/GrancypherToolchain/wrapper/libcef_dll_wrapper_mingw.a}"
OBJ_DIR="${OBJ_DIR:-D:/GrancypherToolchain/wrapper-obj}"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
CERT_SOURCE="${CEF_ROOT}/libcef_dll/wrapper/cef_certificate_util_win.cc"

if [ ! -x "${CXX}" ]; then
  echo "找不到 MinGW g++：${CXX}" >&2
  exit 1
fi
if [ ! -d "${CEF_ROOT}/libcef_dll" ]; then
  echo "找不到 CEF 发行包：${CEF_ROOT}" >&2
  exit 1
fi

# 已经编过就跳过（编一次十分钟，别每次都来）。
if [ -f "${CEF_WRAPPER_MINGW}" ] && [ "${1:-}" != "--force" ]; then
  echo "已存在：${CEF_WRAPPER_MINGW}（--force 强制重编）"
  exit 0
fi

mkdir -p "${OBJ_DIR}" "$(dirname "${CEF_WRAPPER_MINGW}")"

# 和 zig 那份完全相同的排除规则，保证两边覆盖的源文件一致。
FILES=$(cd "${CEF_ROOT}/libcef_dll" && find . -name "*.cc" \
  -not -path "./cpptoc/test/*" \
  -not -path "./ctocpp/test/*" \
  -not -path "./wrapper/cef_certificate_util_win.cc" \
  | sed 's|^\./||' | sort)
TOTAL=$(echo "${FILES}" | wc -l)
echo "待编译 ${TOTAL} 个文件（MinGW GCC）"

compile_one() {
  local f="$1"
  local o="${OBJ_DIR}/$(echo "$f" | tr '/' '_' | sed 's|\.cc$|.o|')"
  # -include cstdint：CEF 的 base/cef_logging.cc 直接用了 uint64_t 却没 include
  # <cstdint>。MSVC 的头文件链会间接带进来，libstdc++ 不会，于是报
  # 「'uint64_t' does not name a type」。官方源码不改，靠编译选项补。
  "${CXX}" -std=c++20 -O0 -DWRAPPING_CEF_SHARED -DUNICODE -D_UNICODE \
    -w -include cstdint -c "${CEF_ROOT}/libcef_dll/$f" -I"${CEF_ROOT}" -o "$o"
}
export -f compile_one
export CXX CEF_ROOT OBJ_DIR

cd "${CEF_ROOT}/libcef_dll"
# 并行编。失败的文件不会中断整体（-w 已经把噪声关掉，真错了会缺 .o）。
echo "${FILES}" | xargs -P 8 -I{} bash -c 'compile_one "$@"' _ {} || true
cd - >/dev/null

"${CXX}" -std=c++20 -O0 -DUNICODE -D_UNICODE -w \
  -include "${SCRIPT_DIR}/cef_mingw_compat.h" -c "${CERT_SOURCE}" \
  -I"${CEF_ROOT}" -o "${OBJ_DIR}/wrapper_cef_certificate_util_win.o"

# 逐个核对，别只数个数：证书校验单元也单独生成了一个 .o。
MISSING=0
for f in ${FILES}; do
  o="${OBJ_DIR}/$(echo "$f" | tr '/' '_' | sed 's|\.cc$|.o|')"
  if [ ! -f "$o" ]; then
    echo "未编出：$f" >&2
    MISSING=$((MISSING + 1))
  fi
done
echo "目标文件 $((TOTAL - MISSING)) / ${TOTAL}"
if [ "${MISSING}" -gt 0 ]; then
  echo "有 ${MISSING} 个文件没编出来，检查上面的错误输出。" >&2
  exit 1
fi

rm -f "${CEF_WRAPPER_MINGW}"
"${AR}" rcs "${CEF_WRAPPER_MINGW}" "${OBJ_DIR}"/*.o
echo "wrapper 已生成：${CEF_WRAPPER_MINGW}"
