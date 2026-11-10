#!/usr/bin/env bash
# Copyright 2026 Grancypher. All rights reserved.
#
# 编译 Qt 外壳（ElaSkybound 组件库 + 进程内 CEF 内核）。
#
# 依赖：
#   * Qt 6.8.3 mingw_64（aqt 装的，默认 D:/Qt/6.8.3/mingw_64）
#     —— 必须带 private headers（Ela 的标签页/滚动条直接用 Qt 私有接口）
#   * MinGW 13.1（aqt 的 tools_mingw1310，默认 D:/Qt/Tools/mingw1310_64）
#   * CEF 发行包 + **用 MinGW 重编的** libcef_dll_wrapper（见
#     build_cef_wrapper_mingw.sh——不能复用 zig/clang 那份，标准库 ABI 不同）
#
# 用法：
#   bash grancypher/host/build_qt.sh            # 增量编译
#   bash grancypher/host/build_qt.sh --clean    # 清掉 Ela 的目标文件重编
#   bash grancypher/host/build_qt.sh --run
#
# 产物：harness/out/grancypher_qt.exe（同目录放好 CEF 与 Qt 的运行时依赖）
#
# ---------------------------------------------------------------------------
# 为什么是手写脚本而不是 CMake
# ---------------------------------------------------------------------------
#
# 这台机器上没有 CMake，也不想为了一个 200 文件的静态库引入整套 CMake 配置。
# ElaSkybound 自带的 CMakeLists 只用到了三件事：file(GLOB) 收集源文件、
# AUTOMOC、AUTORCC。这三件手工都能做，而且做出来的是**增量**构建——CMake
# 每次都要重跑配置，这里只重编改过的文件。
#
# 编译单元数量：vendor 里 202 个 .cpp + 203 个 moc_*.cpp + 外壳自己的 15 个，
# 合计 420 上下。全量编一次约 6 分钟（8 路并行），增量只编改动的那几个。
#
# ---------------------------------------------------------------------------
# 两个必须知道的坑
# ---------------------------------------------------------------------------
#
# 1. **别在循环里用 $(...)、sed、basename。** Git Bash 在 Windows 上的 fork
#    是模拟出来的，一次 fork 几十到几百毫秒。生成 400 条规则时每条约两次
#    fork，光算文件名就能耗掉两分钟——比编译还久。路径拼接一律用 bash 的
#    参数展开（${x##*/}、${x//\//_}），零 fork。
#
# 2. **别自己写后台 job 池。** 之前试过
#    `while [ $(jobs -rp | wc -l) -ge 8 ]; do sleep; done`：bash 只在收到
#    SIGCHLD 时更新 job 表，脚本里没有 trap 的话 `jobs -rp` 会长时间停在旧
#    值，队列以为一直满、实际只剩两个编译器在跑（13 分钟只编出 29 个 .o）。
#    并行调度交给 mingw32-make。

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"
SHIM_DIR="${REPO_ROOT}/harness/shim"
CORE_DIR="${REPO_ROOT}/grancypher/core"
HOST_DIR="${REPO_ROOT}/grancypher/host"
ELA_DIR="${REPO_ROOT}/third_party/ElaSkybound"
ELA_SRC="${ELA_DIR}/vendor/ElaWidgetTools"
OUT_DIR="${REPO_ROOT}/harness/out"
OBJ_DIR="${OUT_DIR}/qt_obj"

MINGW_BIN="${MINGW_BIN:-D:/Qt/Tools/mingw1310_64/bin}"
export PATH="${MINGW_BIN}:${PATH}"
QT_DIR="${QT_DIR:-D:/Qt/6.8.3/mingw_64}"
CXX="${MINGW_BIN}/g++.exe"
MAKE="${MINGW_BIN}/mingw32-make.exe"
RCC="${QT_DIR}/bin/rcc.exe"
MOC="${QT_DIR}/bin/moc.exe"
WINDRES="${MINGW_BIN}/windres.exe"

CEF_ROOT="${CEF_ROOT:-D:/GrancypherToolchain/cef_binary_156.0.14+g4fa4ab5+chromium-156.0.8078.48_windows64_minimal}"
CEF_WRAPPER="${CEF_WRAPPER:-D:/GrancypherToolchain/wrapper/libcef_dll_wrapper_mingw.a}"

# 并行度。i7-1260P 是 4P+8E，每个 cc1plus 峰值 300~600MB，8 路大约 3GB——
# 这台机器常态只剩 3~4GB，别再往上加，否则开始换页反而更慢。
JOBS="${JOBS:-8}"

if [ "${1:-}" = "--clean" ]; then
  echo "== 清理 Ela 目标文件 =="
  rm -rf "${OBJ_DIR}/ela"
  shift
fi

for path in "${CXX}" "${MAKE}" "${RCC}" "${MOC}" "${WINDRES}"; do
  if [ ! -x "${path}" ]; then
    echo "找不到 ${path}" >&2
    echo "用 MINGW_BIN= / QT_DIR= 指定安装位置。" >&2
    exit 1
  fi
done
if [ ! -d "${CEF_ROOT}" ]; then
  echo "找不到 CEF 发行包：${CEF_ROOT}" >&2
  exit 1
fi
if [ ! -f "${CEF_WRAPPER}" ]; then
  echo "找不到 MinGW 版 CEF wrapper：${CEF_WRAPPER}" >&2
  echo "先跑：bash grancypher/host/build_cef_wrapper_mingw.sh" >&2
  exit 1
fi

mkdir -p "${OBJ_DIR}/ela" "${OBJ_DIR}/host" "${OUT_DIR}"

# exe 文件图标。windres 是原生程序，不认 MSYS 的 /d/... 路径；-o 用
# cygpath 转成 Windows 形式，输入在 host 目录下跑（rc 里的 assets/ 相对它）。
echo "== 编译资源（exe 图标）=="
( cd "${HOST_DIR}" && "${WINDRES}" --input-format=rc --output-format=coff \
    grancypher_icon.rc -o "$(cygpath -m "${OBJ_DIR}")/host/grancypher_icon_res.o" )

QT_INC="${QT_DIR}/include"
QT_LIB="${QT_DIR}/lib"
# Qt 私有头的目录名带版本号（include/QtCore/6.8.3/...）。别写死 6.8.3，
# 换个 Qt 小版本就得改脚本；这里自己探。
QT_VER=""
for entry in "${QT_INC}/QtCore"/*; do
  case "${entry##*/}" in
    [0-9]*.[0-9]*) QT_VER="${entry##*/}"; break ;;
  esac
done
if [ -z "${QT_VER}" ]; then
  echo "在 ${QT_INC}/QtCore 下找不到 Qt 版本目录——这台 Qt 没装 private headers。" >&2
  echo "Ela 需要 private headers（标签页、滚动条用到了 Qt 私有接口）。" >&2
  exit 1
fi
echo "Qt 私有头版本：${QT_VER}"

# ---------------------------------------------------------------------------
# 头文件路径
# ---------------------------------------------------------------------------
#
# vendor 的 CMake 里 include 目录是四个：根、private、Development、
# Development/Command。Ela 的源码里既有 #include "ElaTheme.h"（根），
# 也有 #include "private/ElaAppBarPrivate.h"（相对根的写法）——两种都要能找到，
# 所以 private/ 既要在 -I 列表里（"ElaAppBarPrivate.h"），又要能从根拼出
# "private/ElaAppBarPrivate.h"。这两条都靠 -I$ELA_SRC 和 -I$ELA_SRC/private 同时在场。
# qplatformdefs.h 不在 include/QtCore 下，它在 mkspecs/<平台>/ 里。
# 用 CMake 时 Qt6::Core 会自己带上这个目录；手写命令行必须自己加，
# 否则任何 #include <qthread_p.h> 之类都会断在 qplatformdefs.h 上。
QT_PRIVATE_INCLUDES=(
  "-I${QT_DIR}/mkspecs/win32-g++"
  "-I${QT_INC}/QtCore/${QT_VER}"
  "-I${QT_INC}/QtCore/${QT_VER}/QtCore"
  "-I${QT_INC}/QtGui/${QT_VER}"
  "-I${QT_INC}/QtGui/${QT_VER}/QtGui"
  "-I${QT_INC}/QtWidgets/${QT_VER}"
  "-I${QT_INC}/QtWidgets/${QT_VER}/QtWidgets"
)

ELA_INCLUDES=(
  "-I${ELA_SRC}"
  "-I${ELA_SRC}/private"
  "-I${ELA_SRC}/Development"
  "-I${ELA_SRC}/Development/Command"
  "-I${ELA_DIR}/include"
)

BASE_INCLUDES=(
  "-I${SHIM_DIR}"
  "-I${REPO_ROOT}"
  "-I${CEF_ROOT}"
  "-I${QT_INC}"
  "-I${QT_INC}/QtCore"
  "-I${QT_INC}/QtGui"
  "-I${QT_INC}/QtWidgets"
  # Qt6Network：书签图标可能是 http/https 地址，要异步拉图。
  "-I${QT_INC}/QtNetwork"
)

# 不能给 Ela 加 -DQT_NO_KEYWORDS：它的头文件里直接写 signals/slots。
ELA_FLAGS=(
  -std=c++17
  -O1
  -w
  -DELAWIDGETTOOLS_STATIC
  -DUNICODE
  -D_UNICODE
  -DQT_NO_DEBUG
)

HOST_FLAGS=(
  -std=c++20
  -O1
  -Wall
  -Wextra
  -Wno-unused-parameter
  -Wno-sign-compare
  -Wno-missing-field-initializers
  -Wno-cast-function-type
  -DGC_SHIM_NO_MAIN
  -DELAWIDGETTOOLS_STATIC
  -DUNICODE
  -D_UNICODE
  -DQT_NO_DEBUG
)

# 额外宏：给外壳编诊断/对照版本用，按空格拆开后并入 HOST_FLAGS。
#   EXTRA_HOST_DEFINES="-DGRANCYPHER_WEBVIEW2_GPU_PARITY" \
#     GRANCYPHER_BINARY_NAME=grancypher_qt_webview2_gpu.exe \
#     bash grancypher/host/build_qt.sh
# 改这个变量不会让 make 重编已有的 .o，换宏前要先删掉对应的目标文件。
if [ -n "${EXTRA_HOST_DEFINES:-}" ]; then
  # shellcheck disable=SC2206
  HOST_FLAGS+=(${EXTRA_HOST_DEFINES})
fi

# moc 生成的代码只有元对象表和信号槽转发，没有热路径，-O0 编得最快。
MOC_FLAGS=(
  -std=c++17
  -O0
  -w
  -DELAWIDGETTOOLS_STATIC
  -DUNICODE
  -D_UNICODE
  -DQT_NO_DEBUG
)

# ---------------------------------------------------------------------------
# 1. Qt 资源（ElaAwesome 图标字体 + 两张图）
# ---------------------------------------------------------------------------
#
# Ela 的图标全是字体（Font/ElaAwesome.ttf），按钮上画的是一个 QChar 码位，
# 没有这张字体整个界面就是一堆方框。ElaApplication.cpp 里写着
# Q_INIT_RESOURCE(ElaWidgetTools)，所以资源名必须叫 ElaWidgetTools。
if [ ! -f "${OBJ_DIR}/qrc_ElaWidgetTools.cpp" ] || \
   [ "${ELA_SRC}/ElaWidgetTools.qrc" -nt "${OBJ_DIR}/qrc_ElaWidgetTools.cpp" ]; then
  echo "== 生成 Qt 资源 =="
  ( cd "${ELA_SRC}" && "${RCC}" -name ElaWidgetTools ElaWidgetTools.qrc \
      -o "${OBJ_DIR}/qrc_ElaWidgetTools.cpp" )
fi

# ---------------------------------------------------------------------------
# 2. moc
# ---------------------------------------------------------------------------
#
# Ela 的 .cpp 里**没有** #include "moc_xxx.cpp"，所以每个带 Q_OBJECT 的头
# 都要单独 moc 出一份 .cpp 再编译，不能像很多库那样塞回源文件。
#
# 输出文件名不能直接用 basename：vendor 根目录和 Development/ 下有同名头
# （ElaListView.h / ElaCalendar.h 等），会互相覆盖。用「相对路径压平」当文件名。
ELA_SRC_REL="${ELA_SRC#"${REPO_ROOT}/"}"

# moc 自己带一套预处理器，它**不会**继承编译器的内置宏（_WIN32 之类），
# 所以 Q_OS_WIN 在 moc 眼里是未定义的。Ela 有几个类整个包在
# #ifdef Q_OS_WIN 里（ElaDxgi / ElaDxgiManager / ElaWinShadowHelper），
# 不显式告诉 moc 就会得到 "No relevant classes found. No output generated."，
# 然后链接期报一堆 "undefined reference to vtable for ElaDxgi"。
# 用 CMake 时这层被 AUTOMOC 掩盖了，手写命令行必须自己补。
MOC_DEFINES=(-DQ_OS_WIN -D_WIN32)

MOC_OUTPUTS=()
HOST_MOC_OUTPUTS=()
moc_count=0
echo "== 生成 moc =="
while IFS= read -r header; do
  rel="${header#"${ELA_SRC}/"}"
  rel="${rel//\//_}"
  out="${OBJ_DIR}/ela/moc_${rel%.h}.cpp"
  MOC_OUTPUTS+=("${out}")
  # -s 而不是 -f：上一次构建被中断时 moc 可能留下一个 0 字节的输出，
  # 光看时间戳会以为它是最新的，于是这 4 个类永远缺 staticMetaObject，
  # 链接期报一堆 "undefined reference to vtable for ..."。
  if [ -s "${out}" ] && [ "${out}" -nt "${header}" ]; then
    continue
  fi
  "${MOC}" "${MOC_DEFINES[@]}" "${ELA_INCLUDES[@]}" "${BASE_INCLUDES[@]}" \
    "${header}" -o "${out}" || {
      echo "moc 失败：${header}" >&2
      exit 1
    }
  moc_count=$((moc_count + 1))
done < <(grep -rl "Q_OBJECT" --include=*.h "${ELA_SRC}" | sort)

# 外壳自己的 moc：ElaSkybound::Panel 带 Q_OBJECT。
header="${ELA_DIR}/include/ElaSkybound.h"
out="${OBJ_DIR}/ela/moc_ElaSkybound.cpp"
MOC_OUTPUTS+=("${out}")
if [ ! -f "${out}" ] || [ "${header}" -nt "${out}" ]; then
  "${MOC}" "${MOC_DEFINES[@]}" "${ELA_INCLUDES[@]}" "${BASE_INCLUDES[@]}" \
    "${header}" -o "${out}"
  moc_count=$((moc_count + 1))
fi

# 宿主自己的 moc：带 Q_OBJECT 的头文件要单独 moc，否则链接期报
# "undefined reference to vtable for grancypher::Xxx"。
# 加新的带 Q_OBJECT 的宿主头文件时，往这个列表里补一行。
HOST_MOC_HEADERS=(
  "${HOST_DIR}/settings_dialog.h"
)
for header in "${HOST_MOC_HEADERS[@]}"; do
  name="${header##*/}"
  out="${OBJ_DIR}/host/moc_${name%.h}.cpp"
  HOST_MOC_OUTPUTS+=("${out}")
  if [ -s "${out}" ] && [ "${out}" -nt "${header}" ]; then
    continue
  fi
  "${MOC}" "${MOC_DEFINES[@]}" "${ELA_INCLUDES[@]}" "${BASE_INCLUDES[@]}" \
    "-I${REPO_ROOT}" "-I${REPO_ROOT}/${ELA_SRC_REL}" "${header}" -o "${out}" || {
      echo "moc 失败：${header}" >&2
      exit 1
    }
  moc_count=$((moc_count + 1))
done
echo "moc：${#MOC_OUTPUTS[@]} 个头文件，本次更新 ${moc_count} 个"

# ---------------------------------------------------------------------------
# 3. 收集编译单元
# ---------------------------------------------------------------------------
#
# 注意排除项：
#   * main.cc / shell_renderer.cc / skin.cc —— Win32 + Direct2D 那套外壳，
#     被 qt_main.cc 取代了，编进来会重复定义 WinMain 和一堆符号。
#     它们的源码留在仓库里当参考，但不参与 Qt 构建。
ELA_SOURCES=()
while IFS= read -r file; do
  ELA_SOURCES+=("${file}")
done < <(find "${ELA_SRC}" -name "*.cpp" | sort)
ELA_SOURCES+=("${ELA_DIR}/src/ElaSkybound.cpp")

HOST_SOURCES=(
  "${SHIM_DIR}/shim.cc"
  "${CORE_DIR}/app_settings.cc"
  "${CORE_DIR}/bookmark_native_mirror.cc"
  "${CORE_DIR}/bookmark_store.cc"
  "${CORE_DIR}/cache_info.cc"
  "${CORE_DIR}/cache_content.cc"
  "${CORE_DIR}/cache_dependency.cc"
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
  "${HOST_DIR}/about_window.cc"
  "${HOST_DIR}/changelog_window.cc"
  "${HOST_DIR}/welcome_window.cc"
  "${HOST_DIR}/address_bar.cc"
  "${HOST_DIR}/browser_cdp.cc"
  "${HOST_DIR}/browser_data.cc"
  "${HOST_DIR}/devtools_channel.cc"
  "${HOST_DIR}/extension_action_button.cc"
  "${HOST_DIR}/extension_host.cc"
  "${HOST_DIR}/extension_manager.cc"
  "${HOST_DIR}/extension_badge.cc"
  "${HOST_DIR}/extension_view.cc"
  "${HOST_DIR}/extension_panel.cc"
  "${HOST_DIR}/environment_report_host.cc"
  "${HOST_DIR}/network_config_win.cc"
  "${HOST_DIR}/network_diagnostics.cc"
  "${HOST_DIR}/process_disguise.cc"
  "${HOST_DIR}/window_state.cc"
  "${HOST_DIR}/page_script.cc"
  "${HOST_DIR}/page_bridge.cc"
  "${HOST_DIR}/popup_window.cc"
  "${HOST_DIR}/restart_prompt.cc"
  "${HOST_DIR}/update_service.cc"
  "${HOST_DIR}/ui_localization.cc"
  "${HOST_DIR}/cef_host.cc"
  "${HOST_DIR}/bookmark_visuals.cc"
  "${HOST_DIR}/bookmark_actions.cc"
  "${HOST_DIR}/bookmark_add_dialog.cc"
  "${HOST_DIR}/bookmark_bar.cc"
  "${HOST_DIR}/bookmark_manager.cc"
  "${HOST_DIR}/floating_bookmarks.cc"
  "${HOST_DIR}/global_hotkey.cc"
  "${HOST_DIR}/icon_manager.cc"
  "${HOST_DIR}/mouse_shortcut.cc"
  "${HOST_DIR}/key_capture.cc"
  "${HOST_DIR}/managed_cache.cc"
  "${HOST_DIR}/nav_rail.cc"
  "${HOST_DIR}/sidebar_bookmarks.cc"
  "${HOST_DIR}/settings_dialog.cc"
  "${HOST_DIR}/qt_main.cc"
)
# 宿主自己 moc 出来的元对象代码。
HOST_SOURCES+=("${HOST_MOC_OUTPUTS[@]}")

# 目标文件路径。结果写进 REPLY，调用方直接读——不用 $(...) 就不用 fork。
#
# 必须把 .cpp 也换成 .o：g++ 是按**扩展名**判断输入是不是源码的。之前只处理了
# .cc，qrc / moc 编出来的目标文件就叫 xxx.cpp，链接那一步 g++ 又把它当源码
# 重新编了一遍，报出满屏 "stray '\206' in program"。
ela_obj_of() {
  local rel="${1#"${REPO_ROOT}/"}"
  rel="${rel#"${ELA_SRC_REL}/"}"
  rel="${rel//\//_}"
  REPLY="${OBJ_DIR}/ela/${rel%.*}.o"
}

host_obj_of() {
  local rel="${1#"${REPO_ROOT}/"}"
  rel="${rel//\//_}"
  REPLY="${OBJ_DIR}/host/${rel%.*}.o"
}

# ---------------------------------------------------------------------------
# 4. 编译（make 调度，增量）
# ---------------------------------------------------------------------------
#
# 生成一份 Makefile 交给 mingw32-make：并行调度、增量判断、失败退出都由
# make 负责，这几个正是它做得最好的事。
#
# 两个坑：
#   * Makefile 里**不能出现带空格的路径**（仓库路径是 "Grancypher Rewrite"），
#     所以规则一律用相对仓库根的路径，make 用 -C 进到仓库根跑。
#   * 目标文件全部列进 .SECONDARY，否则 make 会把它们当中间产物删掉。
MAKEFILE="${OBJ_DIR}/build.mk"

# 头文件改了要重编。Ela 的头互相引用极密，与其让 make 去解析 -MMD 依赖，
# 不如给每个 .o 加一个「vendor 里最新 .h」的前置依赖：任何头一变，全部重编。
# 400 个文件的库，这个粒度是够的，也简单。
NEWEST_HEADER="$(find "${ELA_SRC}" -name '*.h' -printf '%T@ %p\n' 2>/dev/null \
  | sort -rn | head -1 | cut -d' ' -f2-)"
NEWEST_HEADER_REL="${NEWEST_HEADER#"${REPO_ROOT}/"}"
# find 失败时会是空串，那样每条规则都会多一个空依赖（make 语法错）。
[ -n "${NEWEST_HEADER_REL}" ] || NEWEST_HEADER_REL="/dev/null"

# 自己的头也必须算依赖。上面那条只盯 vendor 里最新的 Ela 头，本项目头文件
# 改了（比如给 AddressBar 加一个成员）不会触发重编——只改了 .cc 的单元按新
# 头文件编译、其余还按旧布局，最后是堆损坏（0xC0000374），排查起来很贵。
# 项目里路径没有空格，直接展开成相对仓库根的列表。
HOST_HEADERS_REL="$(cd "${REPO_ROOT}" && find grancypher -name '*.h' \
  -printf '%p ' 2>/dev/null | sed 's/ $//')"
[ -n "${HOST_HEADERS_REL}" ] || HOST_HEADERS_REL="/dev/null"

# Makefile 里的 -I 也必须是不带空格的路径（make 按空格分词，会把
# "-ID:/ProgramDesign/Grancypher" 和 "Rewrite/..." 当成两个参数）。
# 仓库内的路径一律写成相对仓库根的——make 用 -C 进来，编译器的当前目录
# 就是仓库根，相对路径照样有效。Qt / CEF 的安装路径本来就没有空格。
MAKE_INC=(
  "-I${ELA_SRC_REL}"
  "-I${ELA_SRC_REL}/private"
  "-I${ELA_SRC_REL}/Development"
  "-I${ELA_SRC_REL}/Development/Command"
  "-Ithird_party/ElaSkybound/include"
  "-Iharness/shim"
  "-I."
  "-I${CEF_ROOT}"
  "${QT_PRIVATE_INCLUDES[@]}"
  "-I${QT_INC}"
  "-I${QT_INC}/QtCore"
  "-I${QT_INC}/QtGui"
  "-I${QT_INC}/QtWidgets"
  "-I${QT_INC}/QtNetwork"
)

{
  echo "# 由 build_qt.sh 生成，别手改。"
  echo "CXX := ${CXX}"
  echo "ELA_FLAGS := ${ELA_FLAGS[*]}"
  echo "MOC_FLAGS := ${MOC_FLAGS[*]}"
  echo "HOST_FLAGS := ${HOST_FLAGS[*]}"
  echo "INC := ${MAKE_INC[*]}"
  echo
  echo ".SECONDARY:"
  echo ".SUFFIXES:"
  echo
} > "${MAKEFILE}"

ALL_OBJECTS=()

emit_rule() {
  local src="$1" obj="$2" flags="$3"
  local extra_deps="${4:-${NEWEST_HEADER_REL}}"
  local src_rel="${src#"${REPO_ROOT}/"}"
  local obj_rel="${obj#"${REPO_ROOT}/"}"
  local name="${src##*/}"
  ALL_OBJECTS+=("${obj_rel}")
  {
    echo "${obj_rel}: ${src_rel} ${extra_deps}"
    printf '\t@mkdir -p $(dir $@)\n'
    printf '\t@echo "  %s"\n' "${name}"
    # 不能接 `| head`：管道的退出码是 head 的，编译失败会被当成成功。
    # 限制错误条数用 g++ 自己的 -fmax-errors。
    printf '\t@$(CXX) $(%s) $(INC) -fmax-errors=8 -c $< -o $@\n\n' "${flags}"
  } >> "${MAKEFILE}"
}

for src in "${ELA_SOURCES[@]}"; do
  ela_obj_of "${src}"
  emit_rule "${src}" "${REPLY}" ELA_FLAGS
done
for src in "${MOC_OUTPUTS[@]}"; do
  emit_rule "${src}" "${src%.cpp}.o" MOC_FLAGS
done
for src in "${HOST_SOURCES[@]}"; do
  host_obj_of "${src}"
  source_deps="${NEWEST_HEADER_REL} ${HOST_HEADERS_REL}"
  if [ "${src}" = "${CORE_DIR}/localization.cc" ]; then
    source_deps+=" grancypher/core/localization_catalog.inc grancypher/core/localization_extra.inc grancypher/core/localization_release.inc"
  fi
  emit_rule "${src}" "${REPLY}" HOST_FLAGS "${source_deps}"
done
# qrc 走 host 的 flags（它就是普通 C++）
emit_rule "${OBJ_DIR}/qrc_ElaWidgetTools.cpp" "${OBJ_DIR}/qrc_ElaWidgetTools.o" HOST_FLAGS

{
  printf 'all:'
  printf ' \\\n  %s' "${ALL_OBJECTS[@]}"
  printf '\n'
} >> "${MAKEFILE}"

echo "== 编译（make -j${JOBS}，共 ${#ALL_OBJECTS[@]} 个单元）=="
compile_start=$(date +%s)
# 输出进文件：make 的进度行和编译错误混在一起会看不清。
if ! "${MAKE}" -C "${REPO_ROOT}" -f "${MAKEFILE}" -j"${JOBS}" all \
     > "${OBJ_DIR}/build.log" 2>&1; then
  echo "编译失败，错误摘要：" >&2
  grep -E "error|Error|错误" "${OBJ_DIR}/build.log" | head -40 >&2
  echo >&2
  echo "完整日志：${OBJ_DIR}/build.log" >&2
  exit 1
fi
echo "编译耗时 $(( $(date +%s) - compile_start ))s"

# ---------------------------------------------------------------------------
# 5. 链接
# ---------------------------------------------------------------------------
#
# -municode 不需要：入口点是 WinMain，Qt 的 qtmain 也不需要（我们自己拆
# 命令行给 QApplication）。
# D3D11/DXGI/Dwmapi 是 Ela 的 Dxgi 模糊与窗口阴影用的。
BINARY="${OUT_DIR}/${GRANCYPHER_BINARY_NAME:-grancypher_qt.exe}"
echo "== 链接 =="
OBJECTS=()
for src in "${ELA_SOURCES[@]}"; do
  ela_obj_of "${src}"
  OBJECTS+=("${REPLY}")
done
for src in "${MOC_OUTPUTS[@]}"; do
  OBJECTS+=("${src%.cpp}.o")
done
for src in "${HOST_SOURCES[@]}"; do
  host_obj_of "${src}"
  OBJECTS+=("${REPLY}")
done
OBJECTS+=("${OBJ_DIR}/qrc_ElaWidgetTools.o")
OBJECTS+=("${OBJ_DIR}/host/grancypher_icon_res.o")

# 421 个目标文件的路径加起来超过 32KB，直接摊在命令行上会被 Windows 拒绝
# （"Argument list too long"）。改成响应文件：gcc 的 @file 支持用引号包住
# 带空格的参数（仓库路径里有空格，不加引号会被拆成两个）。
#
# 还有一个坑：脚本里的路径是 MSYS 风格（/d/ProgramDesign/...）。放在命令行上
# 时 MSYS 会自动换成 D:/...，但**响应文件里的内容不会被转换**——ld 拿到的
# 是 /d/...，在 Windows 上不是有效路径，于是 421 个文件全都"cannot find"。
# 所以写进 rsp 之前自己转一遍。
RSP="${OBJ_DIR}/link.rsp"
: > "${RSP}"
for obj in "${OBJECTS[@]}"; do
  case "${obj}" in
    /[a-zA-Z]/*)
      drive="${obj:1:1}"
      printf '"%s:/%s"\n' "${drive^^}" "${obj:3}" >> "${RSP}"
      ;;
    *)
      printf '"%s"\n' "${obj}" >> "${RSP}"
      ;;
  esac
done

"${CXX}" -mwindows \
  "@${RSP}" \
  "${CEF_WRAPPER}" "${CEF_ROOT}/Release/libcef.lib" \
  -L"${QT_LIB}" -lQt6Widgets -lQt6Gui -lQt6Network -lQt6Core \
  -luser32 -lgdi32 -lshell32 -ladvapi32 -lole32 -loleaut32 -luuid \
  -lcomctl32 -lcrypt32 -lrpcrt4 -lshlwapi -liphlpapi -lws2_32 -lwintrust -limm32 \
  -lbcrypt \
  -ld3d11 -ldxgi -ldwmapi -loleacc \
  -Wl,--stack,8388608 \
  -o "${BINARY}"
echo "编译成功：${BINARY}"

# ---------------------------------------------------------------------------
# 6. 运行时
# ---------------------------------------------------------------------------
stage_file() {
  local src="$1"
  local dst="${OUT_DIR}/${1##*/}"
  # Existing files may belong to a different SDK or be truncated. Never keep
  # them solely because the filename exists.
  [ -e "${dst}" ] && cmp -s "${src}" "${dst}" && return 0
  ln "${src}" "${dst}" 2>/dev/null || cp "${src}" "${dst}"
}
cp -f "${HOST_DIR}/crash_reporter.cfg" "${OUT_DIR}/crash_reporter.cfg"

echo "== 布置运行时文件 =="
for name in \
  libcef.dll chrome_elf.dll icudtl.dat resources.pak \
  chrome_100_percent.pak chrome_200_percent.pak v8_context_snapshot.bin \
  bootstrap.exe bootstrapc.exe \
  d3dcompiler_47.dll dxcompiler.dll vk_swiftshader.dll vulkan-1.dll \
  vk_swiftshader_icd.json; do
  if [ -f "${CEF_ROOT}/Release/${name}" ]; then
    stage_file "${CEF_ROOT}/Release/${name}"
  elif [ -f "${CEF_ROOT}/Resources/${name}" ]; then
    stage_file "${CEF_ROOT}/Resources/${name}"
  fi
done

# 外壳自带的静态资源（「关于」窗口的 GBF logo）。旧版从 Assets/ 读；这里
# 把源文件随构建布置到 exe 旁边的 assets/，不依赖安装目录里的旧仓库。
mkdir -p "${OUT_DIR}/assets"
cp -f "${HOST_DIR}/assets/granblue_logo.png" "${OUT_DIR}/assets/"
cp -f "${HOST_DIR}/assets/grancypher_icon.png" "${OUT_DIR}/assets/"
cp -f "${HOST_DIR}/assets/welcome_sidebar.png" "${OUT_DIR}/assets/"

mkdir -p "${OUT_DIR}/locales"
for pak in "${CEF_ROOT}/Release/locales"/*.pak "${CEF_ROOT}/Resources/locales"/*.pak; do
  [ -f "${pak}" ] || continue
  dst="${OUT_DIR}/locales/${pak##*/}"
  if ! cmp -s "${pak}" "${dst}"; then
    ln "${pak}" "${dst}" 2>/dev/null || cp "${pak}" "${dst}"
  fi
done

# Qt 运行时。只拷真正用到的 DLL 和插件——整个 bin/ 拷过来是 100+ MB。
#
# MinGW 那三个（libstdc++ / libgcc_s_seh / libwinpthread）必须一起带上：
# Qt 的 win64_mingw 版是动态链 libstdc++ 的，少了它启动就报
# 「error while loading shared libraries: libstdc++-6.dll」。
echo "== 布置 Qt 运行时 =="
# Qt6Network 是给书签图标用的（IconSource 可能是 http/https 地址）。
# 少了 tls/qschannelbackend.dll 的话 https 图标会静默拉不下来。
for dll in Qt6Core.dll Qt6Gui.dll Qt6Widgets.dll Qt6Network.dll; do
  stage_file "${QT_DIR}/bin/${dll}"
done
for dll in libstdc++-6.dll libgcc_s_seh-1.dll libwinpthread-1.dll; do
  stage_file "${MINGW_BIN}/${dll}"
done
mkdir -p "${OUT_DIR}/platforms" "${OUT_DIR}/styles" "${OUT_DIR}/imageformats" \
  "${OUT_DIR}/tls"
cp -f "${QT_DIR}/plugins/platforms/qwindows.dll" "${OUT_DIR}/platforms/"
cp -f "${QT_DIR}/plugins/styles/"*.dll "${OUT_DIR}/styles/" 2>/dev/null || true
cp -f "${QT_DIR}/plugins/imageformats/qico.dll" "${OUT_DIR}/imageformats/" 2>/dev/null || true
cp -f "${QT_DIR}/plugins/imageformats/qjpeg.dll" "${OUT_DIR}/imageformats/" 2>/dev/null || true
cp -f "${QT_DIR}/plugins/tls/qschannelbackend.dll" "${OUT_DIR}/tls/" 2>/dev/null || true
# Qt 标准对话框（QMessageBox / QFileDialog）的按钮文案。
mkdir -p "${OUT_DIR}/translations"
for qm in qtbase_zh_CN.qm qtbase_zh_TW.qm qtbase_ja.qm; do
  cp -f "${QT_DIR}/translations/${qm}" "${OUT_DIR}/translations/" 2>/dev/null || true
done
echo "Qt: $(ls "${OUT_DIR}"/Qt6*.dll 2>/dev/null | wc -l) 个 DLL"

if [ "${1:-}" = "--run" ]; then
  echo "== 启动 =="
  cd "${OUT_DIR}"
  ./grancypher_qt.exe
fi
