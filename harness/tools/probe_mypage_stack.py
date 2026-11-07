# -*- coding: utf-8 -*-
"""量 GBF 主页上「入口按钮」到底是被立绘盖住，还是被窗口边缘切掉。

上一轮探针（probe_mypage_layers.py）按 cursor:pointer 找入口，跑出来是 0 条，
不能区分「层级遮挡」和「画布超出视口」。这里改成按可见的文字叶子和 img 找，
每个候选点用 elementsFromPoint 问最上面是谁，再按窗口宽度分别量一遍。

只动自己创建的窗口，用临时配置副本，不碰真实实例。
"""

import base64
import json
import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import probe_mypage_layers as base  # noqa: E402
from probe_mypage_layers import (  # noqa: E402
    EXE, OUT, PROBE_PROFILE, build_profile, close, enable_dpi_awareness,
    evaluate, open_page, set_width, top_windows, wait_port, _rect)

REPORT = Path(OUT) / "mypage_stack.json"
SUMMARY = Path(OUT) / "mypage_stack_summary.txt"
WIDTHS = [1448, 519, 490, 367]

STACK_JS = r"""(() => JSON.stringify((() => {
  const W = innerWidth, H = innerHeight;
  const wrap = document.querySelector('#wrapper');
  const canvas = wrap.getBoundingClientRect();
  const num = (v) => Math.round(v * 10) / 10;

  const desc = (el) => el ? {
    tag: el.tagName.toLowerCase(),
    id: el.id || '',
    cls: (el.className || '').toString().trim().split(/\s+/).slice(0, 3).join('.'),
    text: (el.textContent || '').trim().replace(/\s+/g, ' ').slice(0, 18),
    pos: getComputedStyle(el).position,
    z: getComputedStyle(el).zIndex,
  } : null;

  // 1. 画布内部的层级结构：定位过或有 z-index 的节点，才是真正决定谁在上的。
  const layers = [];
  for (const el of wrap.querySelectorAll('*')) {
    const cs = getComputedStyle(el);
    if (cs.position === 'static') continue;
    const r = el.getBoundingClientRect();
    if (r.width < 30 || r.height < 30) continue;
    layers.push({...desc(el), rect: {x: num(r.x), y: num(r.y), w: num(r.width), h: num(r.height)},
               depth: (() => {let d = 0, p = el.parentElement;
                              while (p && p !== wrap) {d++; p = p.parentElement;} return d;})()});
    if (layers.length > 60) break;
  }

  // 2. 入口候选：有自己文本的叶子节点 + 图片。GBF 的入口是 div+背景图，
  //    所以两种都要，不能只看 a/button，也不能只看 cursor。
  const seen = new Set();
  const cands = [];
  for (const el of wrap.querySelectorAll('*')) {
    const cs = getComputedStyle(el);
    if (cs.display === 'none' || cs.visibility === 'hidden' || parseFloat(cs.opacity) < 0.05) continue;
    if (!el.isConnected || el === wrap) continue;
    const r = el.getBoundingClientRect();
    if (r.width < 14 || r.height < 14) continue;
    const ownText = [...el.childNodes].filter(n => n.nodeType === 3)
        .map(n => n.textContent).join('').trim();
    const isImg = el.tagName === 'IMG';
    const bgImg = cs.backgroundImage && cs.backgroundImage !== 'none';
    if (!ownText && !isImg && !bgImg) continue;
    if (seen.has(el)) continue;
    seen.add(el);
    cands.push({el, r, kind: isImg ? 'img' : (ownText ? 'text' : 'bg')});
  }

  // 3. 每个候选：中心点最上面是谁 + 是否落在视口外。
  const items = [];
  const clip = {off_right: 0, part_right: 0, off_bottom: 0, covered: 0, ok: 0};
  for (const c of cands) {
    const cx = c.r.x + c.r.width / 2, cy = c.r.y + c.r.height / 2;
    const e = desc(c.el);
    e.kind = c.kind;
    e.rect = {x: num(c.r.x), y: num(c.r.y), w: num(c.r.width), h: num(c.r.height)};
    e.text = e.text || (c.el.currentSrc || '').split('/').pop().slice(0, 18);
    const stack = (cx >= 0 && cy >= 0 && cx < W && cy < H)
        ? document.elementsFromPoint(cx, cy) : [];
    const top = stack[0];
    e.inViewport = cx >= 0 && cy >= 0 && cx < W && cy < H;
    e.offRight = c.r.left >= W;
    e.partRight = c.r.right > W && c.r.left < W;
    e.offBottom = c.r.top >= H;
    e.topmost = top ? {...desc(top), contains: top === c.el || c.el.contains(top) || top.contains(c.el)} : null;
    if (e.offRight) clip.off_right++;
    else if (e.partRight) clip.part_right++;
    else if (e.offBottom) clip.off_bottom++;
    else if (!e.inViewport) clip.off_right++;
    else if (e.topmost && !e.topmost.contains) clip.covered++;
    else clip.ok++;
    items.push(e);
    if (items.length > 220) break;
  }

  // 4. 视口里每一格最上面是谁：直接看画面被什么铺满，不靠猜。
  const grid = [];
  for (let gy = 40; gy < H; gy += 140) {
    for (let gx = 30; gx < W; gx += 120) {
      const top = document.elementsFromPoint(gx, gy)[0];
      if (!top) continue;
      const inside = wrap.contains(top);
      grid.push({x: gx, y: gy, inside, who: (desc(top) || {}).cls || (desc(top) || {}).tag,
                z: (desc(top) || {}).z, src: (top.currentSrc || '').split('/').pop().slice(0, 16)});
    }
  }

  return {
    inner: {w: W, h: H, dpr: devicePixelRatio},
    canvas: {x: num(canvas.x), y: num(canvas.y), w: num(canvas.width), h: num(canvas.height)},
    containerZoom: getComputedStyle(document.querySelector('#mobage-game-container')).zoom,
    wrapperZoom: getComputedStyle(wrap).zoom,
    wrapperLeftCss: canvas.x,
    overflowX: getComputedStyle(document.body).overflowX,
    docScrollW: document.documentElement.scrollWidth,
    ourStyleCount: [...document.querySelectorAll('style')].filter(s => /mobage-game-container/.test(s.textContent)).length,
    clip,
    total: items.length,
    items,
    layers,
    grid,
  };
})()))()"""


def main() -> int:
    enable_dpi_awareness()
    work = Path(tempfile.mkdtemp(prefix="grancypher_mypage_stack_"))
    log_path = work / "grancypher_host.log"
    build_profile(work, WIDTHS[0])
    env = dict(os.environ, LOCALAPPDATA=str(work))
    env.pop("GRANCYPHER_SETTINGS_PAGE", None)
    proc = subprocess.Popen([str(EXE), "--profile", PROBE_PROFILE], cwd=str(work),
                            env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    report: dict = {"workdir": str(work), "pid": proc.pid, "widths": {}}
    lines: list[str] = []
    try:
        port = wait_port(log_path)
        report["port"] = port
        deadline = time.time() + 150
        text = ""
        while time.time() < deadline:
            text = log_path.read_text(encoding="utf-8", errors="replace")
            if "主框架加载完成 status=200" in text:
                break
            time.sleep(1)
        if "主框架加载完成 status=200" not in text:
            report["log_tail"] = text.splitlines()[-25:]
            raise RuntimeError("主页没加载成功，先别量渲染")

        windows = top_windows(proc.pid)
        shell = max(windows, key=lambda h: (_rect(h)[2] - _rect(h)[0]) * (_rect(h)[3] - _rect(h)[1]))
        report["shell"] = hex(shell)

        for width in WIDTHS:
            set_width(shell, width)
            time.sleep(6)
            cdp = None
            for _attempt in range(3):
                try:
                    cdp = open_page(port, timeout=60)
                    ok, value = evaluate(cdp, STACK_JS)
                    if ok:
                        data = json.loads(value) if isinstance(value, str) else value
                        report["widths"][str(width)] = data
                        shot = cdp.send("Page.captureScreenshot", {"format": "png"})
                        png = Path(OUT) / ("stack_{}.png".format(width))
                        png.write_bytes(base64.b64decode(shot["data"]))
                        data["shot"] = str(png)
                        lines.append("=== {} DIP：画布 {} x{} 在 x={}，zoom={}，视口 {}x{}，裁剪={} 总数={}".format(
                            width, data["canvas"]["w"], data["canvas"]["h"], data["canvas"]["x"],
                            data["containerZoom"], data["inner"]["w"], data["inner"]["h"],
                            json.dumps(data["clip"], ensure_ascii=False), data["total"]))
                        for it in data["items"]:
                            if it["offRight"] or it["partRight"] or it["offBottom"] or (
                                    it["topmost"] and not it["topmost"]["contains"]):
                                lines.append("  [{}] {} {} rect={} top={}".format(
                                    "切右" if it["offRight"] else ("切右边" if it["partRight"] else
                                     ("切下" if it["offBottom"] else "被盖")),
                                    it["kind"], it["text"] or it["cls"], it["rect"],
                                    json.dumps(it["topmost"], ensure_ascii=False)))
                        lines.append("  layers=" + json.dumps(data["layers"], ensure_ascii=False)[:3000])
                        lines.append("  grid=" + json.dumps(data["grid"], ensure_ascii=False)[:2000])
                        break
                    report.setdefault("eval_errors", {})[str(width)] = value
                except Exception as exc:
                    report.setdefault("errors", {})[str(width)] = "{}: {}".format(
                        type(exc).__name__, exc)
                finally:
                    if cdp is not None:
                        cdp.close()
                time.sleep(3)
    finally:
        REPORT.write_text(json.dumps(report, ensure_ascii=False, indent=1), encoding="utf-8")
        SUMMARY.write_text("\n".join(lines), encoding="utf-8")
        print(json.dumps({"report": str(REPORT), "summary": str(SUMMARY),
                          "ok": sorted(report["widths"])}, ensure_ascii=False))
        try:
            close(proc.pid)
            proc.wait(timeout=30)
        except Exception as exc:
            print("收尾失败: {}".format(exc))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
