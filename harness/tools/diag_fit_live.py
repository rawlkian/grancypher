"""只读量一下真游戏页上自适应链路的每一环，不改任何东西。

为什么需要它：宿主日志里 `[page]` 这一级默认不落盘（host_log.h:240 只在
运行日志/Debug 开着时写），所以「超时 N 次」旁边看不到页面有没有上报、上报
有没有被判越界——日志缺失不等于链路没通。这个脚本直接从活动实例的 CDP 口读
页面侧的事实。

红线：只发 Runtime.evaluate 的**纯读**表达式。绝不调用
window.__grancypherFitGame / __grancypherRefit——那两个会往宿主发消息、
宿主就把用户的窗口改了。同理不碰 Page.printToPDF 之外的任何带副作用的域。

用法：python harness/tools/diag_fit_live.py [端口]
      端口从 grancypher_host.log 的「调试端口: NNNNN」读，默认 65405。
"""
from __future__ import annotations

import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from cdp import CDP  # noqa: E402

# 每一段都是"这一环到底成不成立"的一个可判定的问句。
PROBE = r"""(() => {
  const out = {};
  out.href = location.href;
  out.hostname = location.hostname;
  // 1) 通道在不在。page_script 里 post() 是 try/catch 静默的（155 行），
  //    cefQuery 不存在时页面什么都不报，日志里也什么都看不见。
  out.cefQuery = typeof window.cefQuery;
  out.cefQueryCancel = typeof window.cefQueryCancel;
  // 2) 脚本装没装上（装了才有这两个函数 + __grancypherAutoCrop）。
  out.fitGame = typeof window.__grancypherFitGame;
  out.refit = typeof window.__grancypherRefit;
  out.autoCrop = window.__grancypherAutoCrop;
  // 3) 注入的 <style> 在不在文档里。
  const styles = [...document.querySelectorAll('style')];
  out.injectedStyle = styles.some(s =>
      (s.textContent || '').includes('_gpf-navL'));
  // 4) 量的对象找不找得到（只读地重放 gameContainer()/gameWidth()）。
  const wrapper = document.getElementById('wrapper');
  const game = wrapper &&
      (wrapper.closest('#mobage-game-container, #gree-game-container') || wrapper);
  out.hasWrapper = !!wrapper;
  out.hasGameContainer = !!game;
  out.gameId = game ? game.id : null;
  out.panelId = game && game.parentElement ? game.parentElement.id : null;
  out.menuClass = game && game.parentElement &&
      game.parentElement.previousElementSibling
      ? game.parentElement.previousElementSibling.className : null;
  if (game && wrapper) {
    const gameRect = game.getBoundingClientRect();
    const wrapperRect = wrapper.getBoundingClientRect();
    out.gameLeft = Math.round(gameRect.left);
    out.gameWidth = Math.round(gameRect.width);
    out.wrapperRight = Math.round(wrapperRect.right);
    // page_script.cc:318 的同一句，不写不 post。
    out.measured = Math.ceil(wrapperRect.right - gameRect.left + 1);
  }
  out.innerWidth = window.innerWidth;
  out.devicePixelRatio = window.devicePixelRatio;
  out.readyState = document.readyState;
  // 5) 游戏画布是不是被塞进 iframe 了——脚本只注主框架。
  out.frames = [...document.querySelectorAll('iframe')].map(
      f => (f.id || f.className || '') + '/' + (f.src || '').slice(0, 60));
  return out;
})()"""


def main(port: int) -> int:
    targets = CDP.list_targets(port)
    games = [t for t in targets if t.get("type") == "page" and
             "granbluefantasy" in (t.get("url") or "")]
    others = [(t.get("type"), (t.get("url") or "")[:80]) for t in targets]
    print("目标 %d 个，游戏页 %d 个" % (len(targets), len(games)))
    for kind, url in others:
        print("  - %-10s %s" % (kind, url))
    if not games:
        print("!! 这个实例里没有游戏页目标，量不了。")
        return 1
    problems = []
    for target in games:
        print("\n=== %s ===" % (target.get("title") or target["url"]))
        with CDP(target["webSocketDebuggerUrl"]) as cdp:
            result = cdp.send("Runtime.evaluate", {
                "expression": PROBE, "returnByValue": True,
                "awaitPromise": False, "allowEval": False})
            value = (result.get("result") or {}).get("value") or {}
        for key in sorted(value):
            print("  %-18s %s" % (key, json.dumps(
                value[key], ensure_ascii=False)[:150]))
        # 判读：哪一环不成立就是断点。
        if value.get("hostname") != "game.granbluefantasy.jp":
            problems.append("hostname 不是 game.granbluefantasy.jp"
                            "（page_script.cc:145 会直接 return，脚本整段不装）")
        if value.get("cefQuery") != "function":
            problems.append("window.cefQuery 不是 function → 页面发消息无处可发")
        if value.get("fitGame") != "function":
            problems.append("自适应脚本没装上（__grancypherFitGame 缺失）")
        if not value.get("hasGameContainer"):
            problems.append("找不到 #wrapper / 平台容器，量不出宽度")
        measured = value.get("measured")
        if measured is not None and not (160 <= measured <= 1200):
            problems.append("量出的 %s 不在 160~1200，页面会自己咽掉这条上报"
                            % measured)
        if measured is not None and value.get("gameLeft") not in (0, 1, 2, None):
            problems.append("gameLeft=%s > 2，页面判 cropped=False 就不上报"
                            % value.get("gameLeft"))
    print("\nPROBLEMS: %d" % len(problems))
    for line in problems:
        print("  " + line)
    return 0


if __name__ == "__main__":
    sys.exit(main(int(sys.argv[1]) if len(sys.argv) > 1 else 65405))
