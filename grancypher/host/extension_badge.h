// Copyright 2026 Grancypher. All rights reserved.
//
// 扩展角标（`chrome.action.setBadgeText`）读取。
//
// ===========================================================================
// 为什么能读到
// ===========================================================================
//
// CEF 没有扩展 UI API，但内核把每个扩展的 service worker 暴露成了 CDP
// target（`/json/list` 里 type=service_worker）。连上它的 page 级 WS 后，
// 在**它自己的上下文**里执行 `chrome.action.getBadgeText({tabId})` 就能拿到
// 这个扩展当前的角标文字和底色。
//
// 这条路是实测出来的（2026-10-30，CEF 156）：browser 级 CDP 的
// `Extensions.*` 只能装卸扩展；`Target.getTargets` 也能看到 SW，
// 但 `Runtime.evaluate` 必须走 target 自己的 page WS。
//
// ===========================================================================
// 为什么读的是「网页标签页」而不是活动标签页
// ===========================================================================
//
// 角标和图标在 Chrome 里都按标签页存。扩展自己的页面（popup、面板、仪表盘）
// 在内核里也是标签页，而且它一打开就成了 `lastFocusedWindow` 的活动页——照着
// 活动页去读，读到的是那个扩展页面的状态，多半是空。实测（2026-11-01，TM
// 5.5.1）：游戏页角标是 `2`，一开 CrxMouse 弹窗读出来就变成 `""`。所以这里
// 先排掉 `chrome-extension://` 再挑活动页：竖栏图标只对用户真正在看的网页
// 负责。
//
// ===========================================================================
// 为什么同一个扩展要合并多个 target 的回答
// ===========================================================================
//
// 一个 MV3 扩展常常同时挂着两个可读 target：SW 和 offscreen 后台页。后台页里
// 没有 `chrome.tabs`，也读不到 action 状态，答回来的一定是空角标。逐条回给
// 外壳就成了「谁排在最后谁说了算」，角标在真值和空之间来回跳。所以按扩展
// 合并：只有读得到状态的那一路能定角标和图标，读不到的那一路只贡献侧栏请求
// （它可能正好是 `sidePanel.open` 的调用方）。
//
// ===========================================================================
// 为什么要独立线程
// ===========================================================================
//
// 每次轮询都要连 socket、等扩展的 SW 回应。放在 UI 线程上，某个扩展的
// SW 卡住就会把整个外壳拖住（最多一个超时周期）。角标只是装饰，不值得
// 让主线程冒这个险。
//
// 线程每 |interval_ms| 扫一遍：先 HTTP 拿 `/json/list`，再逐个 SW 求值。
// 结果通过回调送回（回调在**工作线程**上执行，调用方自己排队回 UI）。
//
// SW 睡着时 target 会消失：这一轮拿不到就不回调该项，外壳保留上一次的
// 角标，而不是把图标擦干净。
//
// ===========================================================================
// 为什么要 KickNow()
// ===========================================================================
//
// 扩展是在页面加载**之后**才算出角标的（内容脚本回报给 SW，SW 再 setBadge），
// 所以导航完成那一刻补一轮常常读到新值之前。KickNow() 让线程立刻开始，并在
// 之后几轮缩短间隔连打，把「最多等一个完整周期」压成几百毫秒内。
//
// ===========================================================================
// 为什么 Stop() 能等
// ===========================================================================
//
// Stop() 在 UI 线程上等这个线程，而它手里的 CDP 请求要回 UI 线程应答——
// 这是「UI 等线程、线程等 UI」的对撞，谁都不肯先松手就只能各自熬满超时
// （曾经是 6 秒的真·假死，见 docs/09 第 4 条）。现在线程给自己装了打断
// 事件（browser_cdp.h 的 SetCdpInterruptEvent），SetEvent 之后最多一个
// 切片就收，所以这里的等待只是几十毫秒。

#ifndef GRANCYPHER_HOST_EXTENSION_BADGE_H_
#define GRANCYPHER_HOST_EXTENSION_BADGE_H_

#include <windows.h>

#include <atomic>
#include <algorithm>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace grancypher {

class BrowserCdp;

struct ExtensionBadgeInfo {
  std::string extension_id;
  // 空串 = 没有角标（扩展调了 setBadgeText({text:''})）。
  std::string text;
  unsigned char red = 229;
  unsigned char green = 57;
  unsigned char blue = 53;
  // 动态图标的 data URL（扩展调过 `chrome.action.setIcon`）。空 = 没换过，
  // 外壳继续用 manifest 里的静态图。见 extension_badge.cc 的说明。
  std::string icon_data_url;
  // 假 = 这个 target 读不到 action 状态（offscreen 后台页没有 chrome.tabs）。
  // 外壳遇到它要留着上一次的角标，不能当成「扩展把角标清了」。
  bool answered = false;
  // Successful sidePanel.open requests, consumed once by the shell.
  std::vector<std::string> side_panel_urls;
};

// Preserve one-shot panel commands while filtering unchanged visual results.
inline void FilterUnchangedExtensionBadges(std::vector<ExtensionBadgeInfo>& badges,
    std::map<std::string, ExtensionBadgeInfo>& delivered) {
  badges.erase(std::remove_if(badges.begin(), badges.end(), [&](auto& badge) {
    const auto old = delivered.find(badge.extension_id);
    const bool same = old != delivered.end() && badge.answered &&
        old->second.text == badge.text && old->second.red == badge.red &&
        old->second.green == badge.green && old->second.blue == badge.blue &&
        old->second.icon_data_url == badge.icon_data_url;
    if (badge.answered && !same) {
      delivered[badge.extension_id] = badge;
      delivered[badge.extension_id].side_panel_urls.clear();
    }
    if (same) badge.answered = false;
    return !badge.answered && badge.side_panel_urls.empty();
  }), badges.end());
}

class ExtensionBadgeWatcher {
 public:
  using Callback = std::function<void(std::vector<ExtensionBadgeInfo>)>;

  ExtensionBadgeWatcher() = default;
  ~ExtensionBadgeWatcher();

  ExtensionBadgeWatcher(const ExtensionBadgeWatcher&) = delete;
  ExtensionBadgeWatcher& operator=(const ExtensionBadgeWatcher&) = delete;

  // |extension_ids| 是内核分配的扩展 id。只轮询列表里的扩展。
  void Start(int debug_port,
             std::vector<std::string> extension_ids,
             Callback callback,
             int interval_ms = 3000,
             std::map<std::string, std::string> side_panel_paths = {});

  // 幂等；析构时也会调。
  void Stop();

  // 打断当前的睡眠，让下一轮立刻开始，并连着几轮缩短间隔（见文件头的
  // KickNow 说明）。只 SetEvent，不等任何东西，所以可以在 UI 线程上随手调。
  // 返回假表示没有在跑的轮询线程，调用方自己决定要不要重来一遍。
  bool KickNow();

  // 当前这一轮在盯的扩展 id 列表。调用方拿它判断「列表没变就别重开线程」——
  // Start()/Stop() 只在 UI 线程上调，所以 UI 线程读它是稳的。
  const std::vector<std::string>& polled_extension_ids() const {
    return extension_ids_;
  }

 private:
  static DWORD WINAPI ThreadProc(void* param);
  void Run();

  HANDLE thread_ = nullptr;
  HANDLE stop_event_ = nullptr;
  HANDLE wake_event_ = nullptr;
  // KickNow 在 UI 线程写、Run() 在工作线程读。
  std::atomic<int> burst_rounds_{0};
  int port_ = 0;
  int interval_ms_ = 3000;
  std::vector<std::string> extension_ids_;
  std::map<std::string, std::string> side_panel_paths_;
  Callback callback_;
  // 同一个扩展的同一类失败只记一次日志，避免每轮刷屏。
  std::set<std::string> reported_errors_;
};

// 扩展刚装完的那一刻，它的 service worker 就起来了，第一笔
// `chrome.action.setIcon` 往往在这之后几百毫秒内就写掉——而轮询最快也要一秒
// 以后才碰到它，于是竖栏一直挂着 manifest 的静态图，直到扩展下次改图标才
// 对（2026-11-02 ZeroOmega 就是这个现象）。同一个道理还有一条：后台被叫醒后的
// 第一句就是「用户现在在看哪个网页」，那一拍的答案决定扩展菜单上写什么
// （2026-11-01 篡改猴的「没有访问此页面的权限」）。
//
// 两笔都写在扩展自己的第一句里，所以都只能靠「赶在第一句之前把包装装上」。
//
// ===========================================================================
// 「按在第一句之前」这一套，两个载荷共用
// ===========================================================================
//
// **事前**：BeginStartupHold() 让内核把之后每个新出生的 target 都停在第一句
// 之前，Claim + InjectAtFirstLine（.cc 内部）认领目标后台、在 line 0 下个断点、
// 用 `Debugger.evaluateOnCallFrame` 把载荷投进去，再放行。协议顺序是实测过的
// （harness/tools/probe_sw_pause.py、probe_sw_first_query.py）：那个瞬间
// `chrome.*` 已经装好，而扩展自己的第一句还没跑。
//
// **事后**（兜底）：连 target 自己的通道求值。它只能等 target 出生，所以第一笔
// 必然错过；事前那条路任何一步没成，就退回这里，至少下一次能接住。
//
// 载荷都只装包装，不读角标、不转发 sidePanel.open——那些是轮询的活，抢过来会把
// 待处理的侧栏请求吞掉。
//
// **只能在工作线程上调用**（里面是同步 CDP，UI 线程等 = 死锁，见
// extension_host.h 的说明）。|stop_event| 叫停时返回假。

// 在同一个 BrowserCdp 上开启「新 target 一出生就按住」。**必须在扩展的后台出生
// 之前**调（装新扩展就是 loadUnpacked 之前），晚一步它就已经在跑了。
// 用完一定要调 FinishStartupHold()：这段期间连新开的网页标签页都会被按住等放行。
bool BeginStartupHold(BrowserCdp* cdp, std::string* error);

// 认领刚被 loadUnpacked 装上去的那个扩展：等它的后台出生（按住态）、注入记录器、
// 放行。返回假 = 这一步没接住（内核不配合、事件形状不对、被叫停），
// 调用方退回 PatchExtensionIconRecorder()。
//
// 扩展本身没有 background 或没有 action 时返回**真**：根本没有图标可记，兜底
// 那一路也是白跑。
//
// 不是这个扩展的 target 一到手就放行，所以多个扩展连着装、或者这期间有网页标签页
// 出生，都不会被晾着。
bool PatchIconRecorderBeforeStart(BrowserCdp* cdp,
                                  const std::string& extension_id,
                                  const std::string& folder,
                                  HANDLE stop_event,
                                  std::string* error,
                                  int timeout_ms = 3000);

// 关掉「一出生就按住」，并把队列里还没认领过的 attachedToTarget 全部放行。
// 幂等；没 Begin 过也可以调。失败只记日志——它不影响功能，只是别再按着新标签页。
void FinishStartupHold(BrowserCdp* cdp);

bool PatchExtensionIconRecorder(int port,
                                const std::string& extension_id,
                                HANDLE stop_event,
                                int timeout_ms = 1500);

// ===========================================================================
// 界面页（popup / 侧栏）刚打开：把这个扩展后台的「当前页面」垫片补上
// ===========================================================================
//
// 只有后台活着才谈得上投垫片，所以先看 `Target.getTargets`：
//
//   * **活着**：`Target.attachToTarget` + `Runtime.evaluate` 直接投。它睁眼那一拍
//     确实已经过去了，但菜单是弹窗打开之后才生成的，投在投之后照样改得到。
//   * **睡了**（MV3 三十秒就停）：这一路才需要按住。弹窗到扩展后台被消息叫醒
//     之间通常有几百毫秒（页面加载 + 框架初始化），足够我们把 autoAttach 装上；
//     于是叫醒后的第一次 `chrome.tabs.query` 落在包装之后。
//     实测（probe_sw_first_query.py，2026-11-01）：对照组里唤醒后第一拍读到的
//     就是弹窗那个标签页，按住 + line 0 包装的那一组拿到的是游戏页，代价 86ms。
//
// |ui_page_url| 是刚打开的界面页（`chrome-extension://<id>/...`），扩展 id 从它
// 身上取；|current_page_url| 是外壳认定的「用户在看哪个网页」，空串时垫片自己按
// 「活动的非扩展界面标签页」挑。
//
// 返回假 = 没投上（这个扩展这会儿没有后台、求值失败、被叫停），原因在 |error|。
// 投不上不影响功能：轮询最多一秒后就会补上，只是那一拍的答案还是旧的。
bool EnsureExtensionUiShim(BrowserCdp* cdp,
                           const std::string& ui_page_url,
                           const std::string& current_page_url,
                           HANDLE stop_event,
                           std::string* error,
                           int hold_timeout_ms = 2500);

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_EXTENSION_BADGE_H_
