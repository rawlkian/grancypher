#!/usr/bin/env bash
# Copyright 2026 Grancypher. All rights reserved.
#
# 编译外壳宿主（M1：纯 Win32 + Direct2D 自绘 + 进程内 CEF 内核）。
#
# 依赖：
#   * zig（自带 clang + MinGW 头文件 + libc++，不需要 Visual Studio）
#   * 一份 CEF 二进制发行包（minimal 即可），路径由 CEF_ROOT 指定
#   * libcef_dll_wrapper 静态库，路径由 CEF_WRAPPER 指定；没有会自动编（约 30 分钟）
#
# 用法：
#   bash grancypher/host/build_host.sh
#   bash grancypher/host/build_host.sh --run
#   bash grancypher/host/build_host.sh --stage-only     # 只补运行时文件
#
# 产物：harness/out/grancypher_host.exe（同目录会放好 libcef.dll 等运行时依赖，
#       可以直接双击运行）

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"
SHIM_DIR="${REPO_ROOT}/harness/shim"
CORE_DIR="${REPO_ROOT}/grancypher/core"
HOST_DIR="${REPO_ROOT}/grancypher/host"
OUT_DIR="${REPO_ROOT}/harness/out"

ZIG="${ZIG:-D:/tmp/gc-build/zigpkg/ziglang/zig.exe}"

# CEF 发行包。默认指向本机已经下好并解压的那份。
CEF_ROOT="${CEF_ROOT:-D:/tmp/cef/cef_binary_156.0.14+g4fa4ab5+chromium-156.0.8078.48_windows64_minimal}"
# 我们自己用 zig 编出来的 libcef_dll_wrapper 静态库。
CEF_WRAPPER="${CEF_WRAPPER:-D:/tmp/cef/wrapper/libcef_dll_wrapper.a}"
# 编 wrapper 时的中间产物目录。
CEF_WRAPPER_OBJ="${CEF_WRAPPER_OBJ:-D:/tmp/cef/obj}"
# 替代 MSVC 专有实现的证书校验桩（见 docs/06-cef-runtime-choice.md）。
CEF_CERT_STUB="${CEF_CERT_STUB:-D:/tmp/cef/cef_certificate_util_stub.cc}"

if [ ! -x "${ZIG}" ]; then
  echo "找不到 zig：${ZIG}" >&2
  echo "用 ZIG=/path/to/zig 指定。" >&2
  exit 1
fi
if [ ! -d "${CEF_ROOT}" ]; then
  echo "找不到 CEF 发行包：${CEF_ROOT}" >&2
  echo "用 CEF_ROOT=/path/to/cef_binary_xxx 指定。" >&2
  exit 1
fi

mkdir -p "${OUT_DIR}"

# ---------------------------------------------------------------------------
# 1. libcef_dll_wrapper
# ---------------------------------------------------------------------------
#
# CEF 的 C++ 包装层必须编进项目，官方只支持 MSVC / clang-cl。
# 这里用 zig 的 clang 编，踩过的坑：
#   * -std=c++20          include/base/cef_scoped_refptr.h 用了 std::same_as
#   * -DWRAPPING_CEF_SHARED  ctocpp/*.h 的守卫，否则报 "wrapper-side only"
#   * -DUNICODE -D_UNICODE  缺了它 *_win.cc 里 GetModuleFileName 展开成 ANSI 版
#   * wrapper/cef_certificate_util_win.cc 用了 MSVC 专有的 sprintf_s 和
#     Win8+ SDK 的 WINTRUST_SIGNATURE_SETTINGS，MinGW 都没有 → 用桩替掉
if [ ! -f "${CEF_WRAPPER}" ]; then
  echo "== 编译 libcef_dll_wrapper（首次约 30 分钟）=="
  mkdir -p "${CEF_WRAPPER_OBJ}" "$(dirname "${CEF_WRAPPER}")"

  pushd "${CEF_ROOT}/libcef_dll" >/dev/null
  # test/ 是 ceftests 用的，不属于 wrapper 目标；证书文件用桩替代。
  FILES=$(find . -name "*.cc" \
    -not -path "./cpptoc/test/*" \
    -not -path "./ctocpp/test/*" \
    -not -path "./wrapper/cef_certificate_util_win.cc" \
    | sed 's|^\./||' | sort)
  TOTAL=$(echo "${FILES}" | wc -l)
  echo "待编译 ${TOTAL} 个文件"

  compile_one() {
    local f="$1"
    local o="${CEF_WRAPPER_OBJ}/$(echo "$f" | tr '/' '_' | sed 's|\.cc$|.o|')"
    "${ZIG}" c++ -std=c++20 -DWRAPPING_CEF_SHARED -DUNICODE -D_UNICODE \
      -target x86_64-windows-gnu -O1 -c "$f" -I"${CEF_ROOT}" -o "$o" 2>/dev/null
  }
  export -f compile_one
  export ZIG CEF_ROOT CEF_WRAPPER_OBJ
  echo "${FILES}" | xargs -P 6 -I{} bash -c 'compile_one "$@"' _ {} || true

  "${ZIG}" c++ -std=c++20 -DUNICODE -D_UNICODE -target x86_64-windows-gnu -O1 \
    -c "${CEF_CERT_STUB}" -I"${CEF_ROOT}" \
    -o "${CEF_WRAPPER_OBJ}/wrapper_cef_certificate_util_win.o"
  popd >/dev/null

  "${ZIG}" ar rcs "${CEF_WRAPPER}" "${CEF_WRAPPER_OBJ}"/*.o
  echo "wrapper 已生成：${CEF_WRAPPER}"
fi

# ---------------------------------------------------------------------------
# 2. 外壳本体
# ---------------------------------------------------------------------------

SOURCES=(
  "${SHIM_DIR}/shim.cc"
  "${CORE_DIR}/app_settings.cc"
  "${CORE_DIR}/bookmark_store.cc"
  "${CORE_DIR}/cache_content.cc"
  "${CORE_DIR}/cache_dependency.cc"
  "${CORE_DIR}/cache_memory.cc"
  "${CORE_DIR}/cache_policy.cc"
  "${CORE_DIR}/cache_range.cc"
  "${CORE_DIR}/cache_versions.cc"
  "${CORE_DIR}/kernel_command_line.cc"
  "${CORE_DIR}/profile_manager.cc"
  "${CORE_DIR}/url_check.cc"
  "${HOST_DIR}/skin.cc"
  "${HOST_DIR}/browser_cdp.cc"
  "${HOST_DIR}/devtools_channel.cc"
  "${HOST_DIR}/extension_host.cc"
  "${HOST_DIR}/window_state.cc"
  "${HOST_DIR}/page_script.cc"
  "${HOST_DIR}/page_bridge.cc"
  "${HOST_DIR}/managed_cache.cc"
  "${HOST_DIR}/cef_host.cc"
  "${HOST_DIR}/shell_renderer.cc"
  "${HOST_DIR}/main.cc"
)

FLAGS=(
  -std=c++20
  -target x86_64-windows-gnu
  -O1
  -Wall
  -Wextra
  -Wno-unused-parameter
  -Wno-sign-compare
  # GUI 子系统：不要控制台窗口，入口点是 WinMain。
  -mwindows
  # shim.cc 里的 gtest main 要排除，否则与 WinMain 抢入口。
  -DGC_SHIM_NO_MAIN
  # 必须显式定义 UNICODE。zig 不像 MSVC/CMake 那样自动带，
  # 缺了它 IDC_ARROW 会经 __MINGW_NAME_AW 展开成 MAKEINTRESOURCEA（LPSTR），
  # 与 LoadCursorW 的 LPCWSTR 参数不匹配。
  -DUNICODE
  -D_UNICODE
  "-I${SHIM_DIR}"
  "-I${REPO_ROOT}"
  "-I${CEF_ROOT}"
)

LIBS=(
  -luser32
  -lgdi32
  -lshell32
  -ladvapi32
  -lole32
  # Direct2D 自绘外壳 + DirectWrite 文本。
  -ld2d1
  -ldwrite
  # WIC：皮肤 PNG 解码。
  -lwindowscodecs
  # CEF 在 Windows 上需要的系统库（见 cmake/cef_variables.cmake）。
  -lcomctl32
  -lcrypt32
  -lrpcrt4
  -lshlwapi
  -lws2_32
  -lwintrust
  # 托管缓存用 BCrypt 算 SHA-256。
  -lbcrypt
)

BINARY="${OUT_DIR}/grancypher_host.exe"

if [ "${1:-}" != "--stage-only" ]; then
  echo "== 编译外壳宿主 =="
  set +e
  "${ZIG}" c++ "${FLAGS[@]}" "${SOURCES[@]}" \
    "${CEF_WRAPPER}" "${CEF_ROOT}/Release/libcef.lib" \
    "${LIBS[@]}" \
    -Wl,--stack,8388608 \
    -o "${BINARY}" 2>&1 | tee "${OUT_DIR}/host_build.log"
  STATUS=${PIPESTATUS[0]}
  set -e

  if [ "${STATUS}" -ne 0 ]; then
    echo
    echo "编译失败（exit ${STATUS}）。日志：${OUT_DIR}/host_build.log"
    exit "${STATUS}"
  fi
  echo "编译成功：${BINARY}"
fi

# ---------------------------------------------------------------------------
# 3. 运行时文件
# ---------------------------------------------------------------------------
#
# libcef.dll 有 294 MB，每次复制太慢，优先建硬链接（同盘 NTFS 支持）。
# 跨盘时自动退回复制。

stage_file() {
  local src="$1"
  local dst="${OUT_DIR}/$(basename "$1")"
  if [ -e "${dst}" ]; then
    return 0
  fi
  ln "${src}" "${dst}" 2>/dev/null || cp "${src}" "${dst}"
}

echo "== 布置运行时文件 =="
for name in \
  libcef.dll chrome_elf.dll icudtl.dat resources.pak \
  chrome_100_percent.pak chrome_200_percent.pak v8_context_snapshot.bin \
  bootstrap.exe bootstrapc.exe \
  d3dcompiler_47.dll dxcompiler.dll vk_swiftshader.dll vulkan-1.dll \
  vk_swiftshader_icd.json; do
  if [ -f "${CEF_ROOT}/Release/${name}" ]; then
    stage_file "${CEF_ROOT}/Release/${name}"
  fi
done

mkdir -p "${OUT_DIR}/locales"
for pak in "${CEF_ROOT}/Release/locales"/*.pak; do
  [ -f "${pak}" ] || continue
  dst="${OUT_DIR}/locales/$(basename "${pak}")"
  [ -e "${dst}" ] || ln "${pak}" "${dst}" 2>/dev/null || cp "${pak}" "${dst}"
done
echo "locales: $(ls "${OUT_DIR}/locales" | wc -l) 个"

# 皮肤贴图。每次全量覆盖：素材重新生成后必须让新版生效，不能像 DLL 那样
# 因为「文件已存在就跳过」而留着旧图。
echo "== 同步皮肤 =="
rm -rf "${OUT_DIR}/skin"
mkdir -p "${OUT_DIR}/skin"
cp "${HOST_DIR}/skin/"* "${OUT_DIR}/skin/"
echo "skin: $(ls "${OUT_DIR}/skin" | wc -l) 个文件"

if [ "${1:-}" = "--run" ]; then
  echo "== 启动 =="
  cd "${OUT_DIR}"
  ./grancypher_host.exe
fi
