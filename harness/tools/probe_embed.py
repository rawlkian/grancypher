"""启动一次外壳，记录窗口树并抓图，用于对比不同嵌入模式。

用法：
    python harness/tools/probe_embed.py reparent
    python harness/tools/probe_embed.py child
    python harness/tools/probe_embed.py alloy

输出：
    harness/out/probe_<mode>.png   外壳窗口截图
    harness/out/probe_<mode>.log   窗口树 + 外壳日志摘要
"""

from __future__ import annotations

import ctypes
import ctypes.wintypes as wt
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
OUT = os.path.join(ROOT, "harness", "out")
PYTHON = sys.executable

# 外壳换到 Qt 之后可执行文件与进程名都变了（原来是 grancypher_host.exe，
# Win32 + Direct2D 那套）。日志文件名没变，仍是 grancypher_host.log。
# 想回到 Win32 版：GRANCYPHER_EXE=grancypher_host.exe。
EXE_NAME = os.environ.get("GRANCYPHER_EXE", "grancypher_qt.exe")
PROC_NAME = os.path.splitext(EXE_NAME)[0]

user32 = ctypes.WinDLL("user32", use_last_error=True)
user32.EnumWindows.argtypes = [
    ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM),
    wt.LPARAM,
]
user32.GetWindowThreadProcessId.argtypes = [wt.HWND, ctypes.POINTER(wt.DWORD)]
user32.GetClassNameW.argtypes = [wt.HWND, wt.LPWSTR, ctypes.c_int]
user32.GetWindowTextW.argtypes = [wt.HWND, wt.LPWSTR, ctypes.c_int]
user32.IsWindowVisible.argtypes = [wt.HWND]
user32.IsWindowVisible.restype = wt.BOOL
user32.GetWindowLongW.argtypes = [wt.HWND, ctypes.c_int]
user32.GetWindowLongW.restype = ctypes.c_long


def running_shells(name=None):
    """当前在跑的外壳进程：[(pid, 可执行文件路径, 命令行), ...]。

    判归属必须看「这个 exe 是从哪个目录起的」，镜像名不够用：Qt 外壳改名成
    grancypher_qt.exe 之后，正式产物和用户发行包里的产物是同一个镜像名。
    """
    image = (name or PROC_NAME) + ".exe"
    result = subprocess.run(
        ["powershell", "-NoProfile", "-Command",
         "Get-CimInstance Win32_Process -Filter \"name='%s'\" | "
         "ForEach-Object { '{0}|{1}|{2}' -f $_.ProcessId, $_.ExecutablePath, $_.CommandLine }"
         % image],
        capture_output=True, text=True, encoding="mbcs", errors="replace",
        timeout=45)
    rows = []
    for line in (result.stdout or "").splitlines():
        pid, _, rest = line.partition("|")
        path, _, command = rest.partition("|")
        if pid.strip().isdigit():
            rows.append((int(pid.strip()), path.strip(), command.strip()))
    return rows


def owned_pids(name=None, extra_dirs=()) -> set[int]:
    """只挑探针自己起的外壳。

    以前的 kill_all 按镜像名杀，等于「谁在跑 grancypher_qt.exe 就杀谁」——用户
    正在玩的那一份（发行包 dist\\Grancypher-Preview-…\\grancypher_qt.exe）也在名单里。
    探针的二进制一律在 harness/out，所以按可执行文件目录判定；把 exe 拷到别处的
    探针要把自己的目录通过 extra_dirs 传进来，否则清不掉自己留下的孤儿。
    """
    prefixes = [os.path.realpath(OUT).lower().rstrip("\\/")]
    prefixes += [os.path.realpath(d).lower().rstrip("\\/") for d in extra_dirs]
    found = set()
    for pid, path, command in running_shells(name):
        real = os.path.realpath(path).lower() if path else ""
        if any(real.startswith(prefix + "/") or real.startswith(prefix + "\\")
               for prefix in prefixes):
            found.add(pid)
            continue
        # 权限不够时 ExecutablePath 会是空，退回命令行里的路径。
        if not path and any(prefix in command.lower() for prefix in prefixes):
            found.add(pid)
    return found


def kill_all(extra_dirs=()) -> None:
    """强杀探针自己起的外壳（连刚 spawn 的子进程），不碰用户那一份。"""
    for _ in range(3):
        pids = owned_pids(extra_dirs=extra_dirs)
        if not pids:
            break
        for pid in pids:
            subprocess.run(["taskkill", "/F", "/T", "/PID", str(pid)],
                           capture_output=True)
        time.sleep(1.0)
    time.sleep(0.5)
    skipped = [pid for pid, _, _ in running_shells() if pid not in owned_pids()]
    if skipped:
        # 说清楚「还有外壳在跑，但不是探针起的」，否则清不干净的挂窗会让人以为
        # 探针没执行到收尾。
        print("跳过 %d 个非探针外壳进程: %s" % (len(skipped), skipped))



def log_path_for(path=None) -> str:
    """探针自己的日志位置。

    日志写进程 CWD，隔离跑法的探针（cwd=临时目录）日志就在那里，不在 harness/out。
    读错文件会得到「日志里什么都没有」，看着像功能没生效。
    """
    return str(path) if path else os.path.join(OUT, "grancypher_host.log")


def clear_logs(path=None) -> None:
    target = log_path_for(path)
    for name in ("grancypher_host.log", "cef_internal.log"):
        candidate = target if name == "grancypher_host.log" else os.path.join(
            os.path.dirname(target), name)
        if os.path.exists(candidate):
            with open(candidate, "w", encoding="utf-8"):
                pass


def read_log(path=None) -> str:
    target = log_path_for(path)
    if not os.path.exists(target):
        return ""
    with open(target, "r", encoding="utf-8", errors="replace") as handle:
        return handle.read()


def count_stray_windows(pids: set[int]) -> list[str]:
    """统计属于本进程的顶层窗口，标出哪些不是外壳窗口。"""
    rows: list[str] = []

    def callback(hwnd, _l):
        pid = wt.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
        if pid.value not in pids:
            return True
        cls = ctypes.create_unicode_buffer(256)
        user32.GetClassNameW(hwnd, cls, 256)
        if not cls.value.startswith(("Chrome_WidgetWin", "Grancypher")):
            return True
        title = ctypes.create_unicode_buffer(256)
        user32.GetWindowTextW(hwnd, title, 256)
        style = user32.GetWindowLongW(hwnd, -16) & 0xFFFFFFFF
        visible = bool(user32.IsWindowVisible(hwnd))
        kind = "CHILD" if style & 0x40000000 else "TOPLEVEL"
        mark = "  <-- 多余顶层窗口" if (
            kind == "TOPLEVEL" and visible and cls.value.startswith("Chrome_")
        ) else ""
        rows.append(
            "  pid={:<6} {} {} vis={} style=0x{:08X} title='{}'{}".format(
                pid.value, cls.value, kind, int(visible), style, title.value,
                mark
            )
        )
        return True

    user32.EnumWindows(
        ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)(callback), 0
    )
    return rows


def pids_of(name: str) -> set[int]:
    out = subprocess.run(
        ["tasklist", "/FI", f"IMAGENAME eq {name}.exe", "/FO", "CSV", "/NH"],
        capture_output=True,
        text=True,
        encoding="mbcs",
        errors="replace",
    ).stdout
    result = set()
    for line in out.splitlines():
        parts = [p.strip('"') for p in line.split('","')]
        if len(parts) >= 2 and parts[0].lower().startswith(name.lower()):
            try:
                result.add(int(parts[1]))
            except ValueError:
                pass
    return result


def debug_port_from_log(default: int = 0, path=None) -> int:
    """从外壳日志里读实际使用的调试端口。

    端口是动态挑的（避免撞 Windows 保留区间 9323–9422，见 docs/09），
    所以不能再写死 9222。以前读不到时兜底 9222，等于把「日志里根本没有端口行」
    伪装成「端口连不上」——现在返回 0，调用方必须自己处理没读到的情况。
    """
    import re

    match = re.search(r"调试端口:\s*(\d+)", read_log(path))
    return int(match.group(1)) if match else default


def main() -> int:
    mode = sys.argv[1] if len(sys.argv) > 1 else "reparent"

    kill_all()
    # 隔离跑法：临时 LOCALAPPDATA + 自己的 profile + 自己的 CWD。以前直接起真实
    # Default 配置，而那份已经被发行包实例占着——第二个外壳起不来还只是小事，真正
    # 要紧的是它可能往用户的 profile 目录写。日志按 CWD 找，所以下面统一读 run 里
    # 那一份，不再读 harness/out（那可能是别人的）。
    run = Path(tempfile.mkdtemp(prefix="grancypher_embed_"))
    profile = run / "Grancypher/Profiles/EmbedProbe"
    profile.mkdir(parents=True, exist_ok=True)
    (profile / "settings.json").write_text(json.dumps({
        "HomeUrl": "https://game.granbluefantasy.jp/#mypage",
        "AutoCropGameContentOnPageLoad": True,
        "RuntimeLogEnabled": True,
        "LocalCacheEnabled": False,
        "CheckForUpdatesOnStartup": False,
        "WindowWidth": 1280,
        "WindowHeight": 820,
    }), encoding="utf-8")
    log_path = run / "grancypher_host.log"
    clear_logs(log_path)

    env = dict(os.environ, LOCALAPPDATA=str(run))
    env["GRANCYPHER_DISABLE_GPU"] = "1"
    env["GRANCYPHER_CEF_EMBED"] = mode
    env.pop("GRANCYPHER_SETTINGS_PAGE", None)
    if "--popup" in sys.argv:
        env["GRANCYPHER_CEF_POPUP"] = sys.argv[sys.argv.index("--popup") + 1]

    proc = subprocess.Popen(
        [os.path.join(OUT, EXE_NAME), "--profile", "EmbedProbe"],
        cwd=str(run),
        env=env,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )

    deadline = time.time() + 90
    loaded = False
    samples = []  # (耗时ms, 可见的 Chrome 顶层窗口数)
    started = time.time()
    while time.time() < deadline:
        pids = owned_pids()
        if pids:
            stray = 0
            for row in count_stray_windows(pids):
                if "多余顶层窗口" in row:
                    stray += 1
            samples.append((int((time.time() - started) * 1000), stray))
        if "主框架加载完成" in read_log(log_path):
            loaded = True
            break
        if proc.poll() is not None:
            break
        time.sleep(0.1)

    # 再等 3 秒让首帧画出来
    time.sleep(3)

    report = []
    report.append("模式: {}".format(mode))
    report.append("进程存活: {}".format(proc.poll() is None))
    report.append("页面加载完成: {}".format(loaded))

    pids = owned_pids()
    report.append("进程数: {}".format(len(pids)))
    report.append("产物/日志: {} | {}".format(os.path.join(OUT, EXE_NAME), run))
    report.append("")
    report.append("CDP targets:")
    try:
        import urllib.request

        opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
        port = debug_port_from_log(path=log_path)
        with opener.open("http://127.0.0.1:{}/json/list".format(port),
                         timeout=5) as resp:
            targets = json.load(resp)
        report.append("  端口 {}，共 {} 个".format(port, len(targets)))
        for t in targets:
            if t.get("type") == "page":
                report.append("  page | {} | {}".format(
                    t.get("title", "")[:40], t.get("url", "")[:70]))
    except Exception as exc:  # noqa: BLE001
        report.append("  查询失败: {}".format(exc))
    report.append("")
    report.append("顶层/子窗口:")
    report.extend(count_stray_windows(pids))
    report.append("")
    report.append("启动期采样（每 100ms 统计一次可见的 Chrome 顶层窗口）:")
    if samples:
        peak = max(s[1] for s in samples)
        first = next((s for s in samples if s[1] > 0), None)
        last = None
        for sample in samples:
            if sample[1] > 0:
                last = sample
        report.append("  采样点 {} 个，峰值 {} 个多余窗口".format(len(samples), peak))
        if first:
            report.append("  首次出现: {} ms".format(first[0]))
        if last:
            report.append("  最后出现: {} ms".format(last[0]))
        timeline = "".join(str(s[1]) for s in samples[:120])
        report.append("  前 12 秒时间线: {}".format(timeline))
    report.append("")
    report.append("外壳日志:")
    report.extend("  " + line for line in read_log(log_path).splitlines())

    text = "\n".join(report)
    print(text)
    with open(os.path.join(OUT, "probe_{}.log".format(mode)), "w",
              encoding="utf-8") as handle:
        handle.write(text + "\n")

    shot = os.path.join(OUT, "probe_{}.png".format(mode))
    # Qt 顶层窗口类名带版本号（Qt683QWindowIcon），按进程名找更稳；但只按镜像名找
    # 会连用户发行包里那一份一起参选，面积最大的往往就是他正在玩的那个窗口，
    # 所以再加 --pid 把自己限定在探针起的这个进程里。
    subprocess.run(
        [PYTHON, os.path.join(HERE, "print_window.py"),
         "-", shot, "--proc", EXE_NAME, "--pid", str(proc.pid)],
        capture_output=True,
    )
    print("截图: {}".format(shot))

    kill_all()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
