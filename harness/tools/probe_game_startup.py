"""Isolated real-game startup soak; never uses existing account profiles."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import tempfile
import time
from probe_dual_pane_fit import close_window

ROOT = Path(__file__).resolve().parents[2]

def main():
    parser = argparse.ArgumentParser()
    # 默认打当前构建产物；原来写死的一个旧发行包（20261031-124441）早就被后续
    # 打包顶掉了，不传 --binary 直接跑会在 Popen 那里炸掉，看着像外壳起不来。
    parser.add_argument("--binary", type=Path,
                        default=ROOT / "harness/out/grancypher_qt.exe")
    parser.add_argument("--seconds", type=int, default=45)
    parser.add_argument("--cache-off", action="store_true")
    parser.add_argument("--fit-off", action="store_true")
    parser.add_argument("--software", action="store_true")
    parser.add_argument("--fresh", action="store_true", help="do not seed settings/profile, match first launcher startup")
    args = parser.parse_args()
    run = Path(tempfile.mkdtemp(prefix="grancypher_startup_"))
    profile = run / "Grancypher/Profiles/StartupProbe"
    if not args.fresh: profile.mkdir(parents=True)
    settings = {"HomeUrl":"https://game.granbluefantasy.jp/#mypage",
                "LocalCacheEnabled":not args.cache_off,
                "AutoCropGameContentOnPageLoad":not args.fit_off,
                "CheckForUpdatesOnStartup":True, "RuntimeLogEnabled":False}
    if not args.fresh:
        (profile / "settings.json").write_text(json.dumps(settings), encoding="utf-8")
    env = dict(os.environ, LOCALAPPDATA=str(run))
    env.pop("GRANCYPHER_BACKDROP_PROBE", None)
    env.pop("GRANCYPHER_SETTINGS_PAGE", None)
    if args.software: env["GRANCYPHER_DISABLE_GPU"] = "1"
    with (run / "stderr.log").open("w", encoding="utf-8") as output:
        process = subprocess.Popen([str(args.binary.resolve()), "--profile", "Preview" if args.fresh else "StartupProbe"],
            cwd=run, env=env, stdout=output, stderr=output, creationflags=subprocess.CREATE_NO_WINDOW)
        deadline = time.monotonic() + args.seconds
        while process.poll() is None and time.monotonic() < deadline:
            time.sleep(.2)
        survived = process.poll() is None
        if survived:
            close_window(process.pid)
            process.wait(timeout=25)
        result = {"survived":survived, "seconds":args.seconds,
                  "exit":hex(process.returncode & 0xffffffff), "artifacts":str(run),
                  "cache_off":args.cache_off, "fit_off":args.fit_off, "software":args.software}
        (run / "result.json").write_text(json.dumps(result,indent=2), encoding="utf-8")
        print(json.dumps(result,indent=2))
        if not survived or process.returncode != 0: raise SystemExit(1)

if __name__ == "__main__": main()
