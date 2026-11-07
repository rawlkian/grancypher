"""Verify native popup autosizing follows CSS and subsequent content changes."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[2]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", type=Path, default=ROOT / "harness/out/grancypher_qt.exe")
    parser.add_argument("--dark-content", action="store_true")
    args = parser.parse_args()
    work = Path(tempfile.mkdtemp(prefix="grancypher_popup_sizing_"))
    ext = work / "extension"
    ext.mkdir()
    (ext / "manifest.json").write_text(json.dumps({"manifest_version": 3,
        "name": "Popup sizing probe", "version": "1.0",
        "action": {"default_popup": "popup.html"}}), encoding="utf-8")
    (ext / "popup.html").write_text('<!doctype html><html><head><style>body{margin:0;width:280px;height:120px}</style></head><body>Popup sizing<script src="popup.js"></script></body></html>', encoding="utf-8")
    (ext / "popup.js").write_text('setTimeout(()=>{document.body.style.width="410px";document.body.style.height="210px"},150)', encoding="utf-8")
    if args.dark_content:
        html = (ext / "popup.html").read_text(encoding="utf-8")
        (ext / "popup.html").write_text(html.replace("body{", "body{background:#1a1a2e;color:#eee;"), encoding="utf-8")
    profile = work / "Grancypher/Profiles/Sizing"
    profile.mkdir(parents=True)
    (profile / "settings.json").write_text(json.dumps({"HomeUrl":"about:blank",
        "CheckForUpdatesOnStartup":False,"AutoCropGameContentOnPageLoad":False,
        "RuntimeLogEnabled":True,"WindowWidth":900,"WindowHeight":780,
        "SidebarOnLeft":True,"ExtensionFolders":[str(ext)]}), encoding="utf-8")
    env = dict(os.environ, LOCALAPPDATA=str(work), GRANCYPHER_OPEN_EXT_POPUP="1",
               GRANCYPHER_LOG_POPUP="1", GRANCYPHER_DISABLE_GPU="1")
    with (work / "stderr.log").open("w") as output:
        process = subprocess.Popen([str(args.binary.resolve()),"--profile","Sizing"],
            cwd=work,env=env,stdout=output,stderr=output,creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            deadline = time.monotonic() + 40
            while time.monotonic() < deadline:
                logs = "\n".join(p.read_text(encoding="utf-8",errors="replace") for p in work.rglob("grancypher_host.log"))
                if "内容尺寸 280x120" in logs and "内容尺寸 410x210" in logs and "内容就绪后显示" in logs:
                    from probe_bookmark_bar import find_window, window_rect
                    from probe_sidebar_bookmarks import capture_composed
                    from probe_dual_pane_fit import enable_dpi_awareness, window_scale
                    enable_dpi_awareness()
                    hwnd = find_window(process.pid, "Grancypher Extension Popup")
                    assert hwnd, "Popup window missing after ready"
                    time.sleep(0.3)
                    rect = window_rect(hwnd)
                    scale = window_scale(hwnd)
                    assert abs(rect[2] / scale - 410) <= 2, rect
                    assert abs(rect[3] / scale - 210) <= 2, rect
                    image = capture_composed(hwnd)
                    image.save(work / "popup.png")
                    # White fixture: no OS caption/sizing band may cover its top.
                    if not args.dark_content:
                        assert min(image.getpixel((image.width // 2, 5))) > 200, "Unexpected nonclient band"
                    import ctypes
                    from ctypes import wintypes
                    from probe_bookmark_bar import top_windows
                    owner = next((handle for handle, title in top_windows(process.pid)
                                  if handle != hwnd and title == "Grancypher"), None)
                    assert owner, "Main window missing"
                    user32 = ctypes.WinDLL("user32")
                    user32.SetForegroundWindow.argtypes = [wintypes.HWND]
                    user32.SetForegroundWindow(owner)
                    time.sleep(0.5)
                    assert not find_window(process.pid, "Grancypher Extension Popup"), "Popup did not dismiss"

                    print("PASS: native popup resizes to 410x210, without title bar, and appears after load")
                    print("Artifacts:", work)
                    return
                time.sleep(0.4)
            raise AssertionError("Popup did not report both CSS sizes; artifacts: " + str(work))
        finally:
            subprocess.run(["taskkill","/PID",str(process.pid),"/T","/F"],capture_output=True)


if __name__ == "__main__":
    main()

