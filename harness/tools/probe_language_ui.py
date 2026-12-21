"""D6/L acceptance: the settings UI in all four app languages.

`GRANCYPHER_DUMP_UI_TEXTS` asks the settings dialog to build every page and log
each label / button / combo / nav text after localization. This probe launches
the host once per language on an isolated LOCALAPPDATA, opens settings on the
Data page (the debug page switch accepts the Chinese source title in every
language) and checks:

  * the 10 nav titles and the footer buttons are the expected translations;
  * representative page copy is translated (not left at the Chinese source);
  * for Simplified Chinese nothing regressed.

It cannot reach native window menus; those still need a manual pass.

Usage: python harness/tools/probe_language_ui.py
"""
import json
import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "harness/tools"))
from probe_dual_pane_fit import close_window, start_server  # noqa: E402
from probe_popup_window import top_level_windows, post_close

BINARY = Path(os.environ.get("GRANCYPHER_HOST_BINARY",
                             ROOT / "harness/out/grancypher_qt.exe"))

NAV = {
    "SimplifiedChinese": ["常规", "游戏", "太郎", "外观", "网络", "性能",
                          "快捷键", "书签", "数据", "诊断"],
    "TraditionalChinese": ["一般", "遊戲", "太郎", "外觀", "網路", "效能",
                           "快速鍵", "書籤", "資料", "診斷"],
    "English": ["General", "Game", "Tarou", "Appearance", "Network",
                "Performance", "Shortcuts", "Bookmarks", "Data", "Diagnostics"],
    "Japanese": ["一般", "ゲーム", "太郎", "外観", "ネットワーク",
                 "パフォーマンス", "ショートカット", "ブックマーク", "データ", "診断"],
}
FOOTER = {
    "SimplifiedChinese": {"取消", "应用", "确定"},
    "TraditionalChinese": {"取消", "套用", "確定"},
    "English": {"Cancel", "Apply", "OK"},
    "Japanese": {"キャンセル", "適用", "OK"},
}
# Representative copy that must appear translated, per language.
SAMPLES = {
    "TraditionalChinese": ["視窗不透明度", "開啟快取目錄",
                           "環境報告", "記憶體熱快取", "託管資源快取",
                           "快取位置：", "直接連線"],
    "English": ["Window opacity", "Open cache folder",
                "Check for updates on startup", "Environment report",
                "RAM hot cache", "Managed resource cache",
                "Cache location:", "Direct connection"],
    "Japanese": ["ウィンドウの不透明度", "キャッシュフォルダーを開く",
                 "起動時に更新を確認", "環境レポート", "メモリホットキャッシュ",
                 "管理リソースキャッシュ", "キャッシュの場所：", "直接接続"],
}
# Leftovers that would mean a page still shows the Simplified source text.
SIMPLIFIED_NAV = set(NAV["SimplifiedChinese"])
# The language picker intentionally shows each language in its own script.
EN_HAN_ALLOW = {"简体中文", "繁體中文", "日本語"}


def wait_for(predicate, timeout=90, what="condition"):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        value = predicate()
        if value:
            return value
        time.sleep(0.2)
    raise TimeoutError(f"Timed out waiting for {what}")


def close_host(process, timeout=25):
    """Close the modal settings dialog first, then the shell.

    A single WM_CLOSE broadcast can land on the modal dialog and the main
    window in the wrong order, leaving the shell waiting for the dialog.
    Repeat the broadcast until the process exits.
    """
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if process.poll() is not None:
            return
        settings = [w for w in top_level_windows(process.pid)
                    if w['title'] in ('设置', '設定', 'Settings')]
        if settings:
            for window in settings:
                post_close(window['hwnd'])
            time.sleep(0.5)
            continue
        try:
            close_window(process.pid)
        except AssertionError:
            # The shell window can already be destroyed while the process is
            # still tearing down; poll() will notice it shortly.
            pass
        time.sleep(0.5)
    subprocess.run(["taskkill", "/PID", str(process.pid), "/T", "/F"],
                   capture_output=True)


def parse_ui_texts(text):
    """[(kind, text)] from the [ui-text] dump after the '共 N 条' header."""
    lines = text.splitlines()
    dumped = []
    for line in lines:
        marker = line.find("[ui-text] ")
        if marker < 0:
            continue
        body = line[marker + len("[ui-text] "):]
        if body.startswith("共 "):
            dumped = []
            continue
        kind, _, value = body.partition("\t")
        dumped.append((kind, value))
    return dumped


def wait_for_dump(text, expected_count):
    def ready():
        body = text()
        for line in reversed(body.splitlines()):
            marker = line.find("[ui-text] 共 ")
            if marker >= 0:
                digits = line[marker + len("[ui-text] 共 "):].split()[0]
                if digits.isdigit() and len(parse_ui_texts(body)) >= int(digits):
                    return True
        return False

    wait_for(ready, timeout=90, what=f"ui-text dump ({expected_count})")
    return parse_ui_texts(text())


def run_language(binary, run, log, switches, language):
    profile = run / f"Grancypher/Profiles/Lang{language}"
    profile.mkdir(parents=True)
    (profile / "settings.json").write_text(json.dumps({
        "HomeUrl": "https://game.granbluefantasy.jp/",
        "Language": language,
        "CheckForUpdatesOnStartup": False,
        "AutoCropGameContentOnPageLoad": False,
        "RuntimeLogEnabled": True,
        "LocalCacheEnabled": False,
    }), encoding="utf-8")

    offset = log.stat().st_size if log.exists() else 0
    env = dict(os.environ, LOCALAPPDATA=str(run),
               GRANCYPHER_SETTINGS_PAGE="数据",
               GRANCYPHER_DUMP_UI_TEXTS="1",
               GRANCYPHER_DISABLE_GPU="1")
    output = (run / "stderr.log").open("a", encoding="utf-8")
    process = subprocess.Popen(
        [str(binary), "--profile", f"Lang{language}", *switches],
        cwd=run, env=env, stdout=output, stderr=output,
        creationflags=subprocess.CREATE_NO_WINDOW)

    def text():
        if process.poll() is not None:
            raise RuntimeError(
                f"Host exited early: 0x{process.returncode & 0xffffffff:08x}")
        if not log.exists():
            return ""
        with log.open("rb") as stream:
            stream.seek(offset)
            return stream.read().decode("utf-8", "replace")

    try:
        return process, text
    finally:
        output.close()


def main():
    assert BINARY.exists(), "Build the Qt host first"
    run = Path(tempfile.mkdtemp(prefix="grancypher_language_ui_"))
    log = run / "grancypher_host.log"
    server, port = start_server(run)
    switches = [
        f"--host-resolver-rules=MAP game.granbluefantasy.jp 127.0.0.1:{port}",
        "--ignore-certificate-errors",
        "--no-proxy-server",
    ]
    failures = []
    try:
        for language in NAV:
            process, text = run_language(BINARY, run, log, switches, language)
            try:
                dumped = wait_for_dump(text, 100)
                kinds = {}
                for kind, value in dumped:
                    kinds.setdefault(kind, []).append(value)

                nav = kinds.get("nav", [])
                assert nav == NAV[language], (
                    f"{language} nav mismatch:\n got {nav}\n"
                    f" want {NAV[language]}")
                buttons = set(kinds.get("button", []))
                missing = FOOTER[language] - buttons
                assert not missing, f"{language} footer missing: {missing}"

                combined = set(value for _kind, value in dumped)
                for sample in SAMPLES.get(language, []):
                    # Long hints are only prefixes of the dumped label.
                    assert any(value.startswith(sample) for value in combined), (
                        f"{language} sample missing: {sample}")

                if language != "SimplifiedChinese":
                    leftovers = sorted(
                        value for value in combined
                        if value in SIMPLIFIED_NAV
                        and value not in NAV[language])
                    assert not leftovers, (
                        f"{language} still shows Simplified nav: {leftovers}")

                han = sorted(
                    value for _kind, value in dumped
                    if any("\u4e00" <= ch <= "\u9fff" for ch in value))
                print(f"PASS {language}: nav {len(nav)} / texts {len(dumped)}"
                      f" / han-containing labels {len(han)}")
                if language == "English":
                    unexpected = sorted(set(han) - EN_HAN_ALLOW)
                    assert not unexpected, (
                        f"English still shows Chinese text: {unexpected}")
                if language == "Japanese":
                    print("  han labels:", han[:12])
            finally:
                close_host(process)
                try:
                    assert process.wait(timeout=20) == 0, "non-zero exit"
                except BaseException as error:  # noqa: BLE001
                    failures.append(f"{language}: {error}")
                    subprocess.run(["taskkill", "/PID", str(process.pid),
                                    "/T", "/F"], capture_output=True)
    finally:
        server.shutdown()
        print("Artifacts:", run)
        print("Log:", log)
    assert not failures, failures


if __name__ == "__main__":
    main()
