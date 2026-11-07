// Copyright 2026 Grancypher. All rights reserved.

#include "grancypher/host/extension_badge.h"

#include <algorithm>

#include "include/cef_parser.h"
#include "include/cef_values.h"

#include "grancypher/host/browser_cdp.h"
#include "grancypher/host/host_log.h"
#include "grancypher/host/page_script.h"

namespace grancypher {
namespace {

// Install in each live extension worker/page, without changing extension files.
// Call the native API synchronously to preserve Chromium's user-gesture check;
// Forward successful calls, or recover missing native panel registration only
// after Chromium has checked the gesture. Disabled panels and other errors stay errors.
constexpr char kSidePanelExpression[] = R"js(
(fallbackPath => {
  const api = chrome.sidePanel;
  if (!api || !api.open) return [];
  if (!globalThis.__grancypherSidePanelRequests) {
    const pending = globalThis.__grancypherSidePanelRequests = [];
    const original = api.open.bind(api);
    api.open = function(options) {
      const result = original(options);
      const forward = async fallback => {
          const effective = await api.getOptions(
              options.tabId === undefined ? {} : {tabId: options.tabId});
          const path = effective.path || fallback;
          if (effective.enabled !== false && path) {
            const url = new URL(path, chrome.runtime.getURL('/'));
            if (url.protocol === 'chrome-extension:' && url.host === chrome.runtime.id) {
              pending.push(url.href);
              return true;
            }
          }
          return false;
      };
      return result.then(async value => {
        try { await forward(''); } catch (error) {}
        return value;
      }, async error => {
        if (fallbackPath && String(error).includes('No active side panel')) {
          try { if (await forward(fallbackPath)) return; } catch (ignored) {}
        }
        throw error;
      });
    };
  }
  return globalThis.__grancypherSidePanelRequests.splice(0);
})
)js";

// 在扩展自己的 SW 上下文里求值。try/catch 兜住没有 action API 的扩展
// （老 MV2 或权限缺失），这样失败也只是空角标，不是协议错误。
//
// 返回的是字符串：CDP 这条通道只取字符串最省事，外壳再解析 JSON。
//
// ===========================================================================
// 按哪个标签页读（|ok| 就是这么来的）
// ===========================================================================
//
// 角标、底色、图标在 Chrome 里都是**按标签页**存的，扩展也只给网页设
// （实测 TM 5.5.1 全篇只有一处 `setBadgeText({text, tabId})`）。所以要先挑出
// 用户真正在看的网页标签页，再拿它的 tabId 去读；挑不到才退回全局值。
//
// 不能直接用活动标签页：扩展自己的 popup / 面板 / 仪表盘在内核里也是标签页，
// 而且一打开就抢走 `lastFocusedWindow` 的活动位。实测开一个 CrxMouse 弹窗，
// 游戏页的 `2` 就变成空串——所以这里先排掉 `chrome-extension://`。
//
// `ok` 标记这一路到底读没读到状态：offscreen 后台页里连 `chrome.tabs` 都没有，
// 它答回来的空不是「扩展清了角标」，外壳不能照它擦掉图标。见 extension_badge.h。
//
// ===========================================================================
// 动态图标（`chrome.action.setIcon`）
// ===========================================================================
//
// `chrome.action` 没有 `getIcon`，CEF 也没有工具栏替扩展保存图标。旧版
// （WebView2）的做法是包一层 `setIcon`，把参数存进 `chrome.storage`，宿主
// 再读出来自己画——这里照搬，只是通道从 webview.postMessage 换成 CDP 求值。
//
// 存 storage 而不是存 globalThis：同一个扩展可能有 SW 和后台页两个 target，
// 装钩子和读回来的不一定是同一个上下文。
//
// 钩子只装一次（`globalThis.__grancypherIconPatched`），之后每次轮询顺带读
// 一次存下来的图标。**装钩子之前的 setIcon 看不到**：SW 重启会丢掉钩子，
// 下一轮补装；扩展如果只在启动时设一次图标，可能会错过，直到它下次再设。
// 这是如实记录的限制，不假装实时。
//
// 图标转成 data URL 在 SW 里完成：路径走 fetch + btoa，ImageData 走
// OffscreenCanvas（SW 里没有 document / FileReader）。选尺寸时取离 32 最近
// 的一档——按钮虽小，但大图缩下来比小图放大清楚。
// chrome.action.setIcon 的记录器。Chromium 没有 getIcon()，图标只能靠「扩展
// 写的时候被我们看见」，所以这段包装必须赶在扩展第一笔写入之前装上——装载线程
// 上的 PatchExtensionIconRecorder() 就是干这个的，轮询只是补漏。两边共用这一
// 段，避免两份包装走偏。
// 记录键前缀必须和 kBadgeHead / kBadgeTail 里的 ICON_PREFIX 一致。
// 求值结果：'ok' = 记录器已就位（这一轮或更早）；'unsupported' = 这个上下文没
// 有 action 或 storage；'failed' = 包装没装上，下一轮再试。
constexpr char kIconRecorder[] =
    R"js((() => {
  const ICON_PREFIX = '__grancypherIcon:';
  const action = chrome.action || chrome.browserAction || chrome.pageAction;
  const storage = chrome.storage && (chrome.storage.session || chrome.storage.local);
  if (!action || !action.setIcon || !storage) return 'unsupported';
  if (globalThis.__grancypherIconPatched) return 'ok';
  try {
    const original = action.setIcon.bind(action);
    action.setIcon = (details, ...rest) => {
      const result = original(details, ...rest);
      try {
        const key = ICON_PREFIX +
            (details.tabId === undefined ? 'global' : details.tabId);
        let record = null;
        if (details.path) {
          record = { path: details.path };
        } else if (details.imageData) {
          const pack = image => image && image.data
              ? { w: image.width, h: image.height, d: Array.from(image.data) }
              : null;
          const data = details.imageData.data
              ? pack(details.imageData)
              : Object.fromEntries(Object.entries(details.imageData)
                    .map(([size, image]) => [size, pack(image)])
                    .filter(([, image]) => image));
          record = data ? { imageData: data } : null;
        }
        if (record) storage.set({ [key]: record }).catch(() => {});
      } catch (error) {}
      return result;
    };
    globalThis.__grancypherIconPatched = true;
  } catch (error) { return 'failed'; }
  return 'ok';
})()
)js";

// 轮询表达式的前半段：helpers + 取 action/storage + 装记录器。记录器本身是
// kIconRecorder，由 kBadgeExpression 拼在中间。
constexpr char kBadgeHead[] = R"js(
(async () => {
  const ICON_PREFIX = '__grancypherIcon:';
  const blobToDataUrl = async blob => {
    const bytes = new Uint8Array(await blob.arrayBuffer());
    let binary = '';
    for (let i = 0; i < bytes.length; i += 0x8000) {
      binary += String.fromCharCode.apply(null, bytes.subarray(i, i + 0x8000));
    }
    return 'data:' + (blob.type || 'image/png') + ';base64,' + btoa(binary);
  };
  const nearest = value => {
    if (typeof value === 'string') return value;
    const sizes = Object.keys(value).filter(key => !isNaN(Number(key)));
    if (!sizes.length) return '';
    sizes.sort((a, b) => Math.abs(Number(a) - 32) - Math.abs(Number(b) - 32));
    return value[sizes[0]];
  };
  try {
    const action = chrome.action || chrome.browserAction || chrome.pageAction;
    if (!action) return JSON.stringify({ t: '', c: null, i: '', ok: false });
    const storage = chrome.storage && (chrome.storage.session || chrome.storage.local);
    // 装载线程多半已经装好了，这里再调一次是幂等的。
    )js";

constexpr char kBadgeTail[] = R"js(
;

    let contentTab = null;
    let tabsReadable = false;
    let webTabs = [];
    try {
      const [all, focused] = await Promise.all([
        chrome.tabs.query({}),
        chrome.tabs.query({active: true, lastFocusedWindow: true})
      ]);
      tabsReadable = true;
      const isWeb = tab => !!tab &&
          String(tab.url || '').indexOf('chrome-extension://') !== 0;
      webTabs = (all || []).filter(isWeb);
      contentTab = (focused || []).filter(isWeb)[0] ||
          webTabs.filter(tab => tab.active)[0] ||
          webTabs[webTabs.length - 1] || null;
    } catch (error) {}
    const tabId = contentTab ? contentTab.id : undefined;
    const scope = tabId === undefined ? {} : {tabId: tabId};

    let text = '';
    let color = null;
    try { text = await action.getBadgeText(scope); } catch (error) {}
    try { color = await action.getBadgeBackgroundColor(scope); } catch (error) {}
    if (!text) { try { text = await action.getBadgeText({}); } catch (error) {} }
    if (!color) {
      try { color = await action.getBadgeBackgroundColor({}); } catch (error) {}
    }

    let icon = null;
    if (storage) {
      const keys = [];
      if (tabId !== undefined) keys.push(ICON_PREFIX + tabId);
      keys.push(ICON_PREFIX + 'global');
      try {
        const saved = await storage.get(keys);
        for (const key of keys) {
          if (saved[key]) { icon = saved[key]; break; }
        }
      } catch (error) {}
      // 关掉的标签页那条图标没人再读，留着只会越积越多（实测 1 个网页标签页
      // 配 8 条记录）。标签页列表读得到才敢删，否则会把好数据扫光。
      //
      // 只在 session 存储上做：`get(null)` 读的是内存，而退到 storage.local 的
      // 扩展里可能压着整个脚本库，为清理去全量读一遍不划算。SW 活得比一次会话
      // 长，所以不能「一辈子只扫一遍」——实测那样 30 秒就又攒出 7 条。
      if (tabsReadable && storage === chrome.storage.session) {
        const polls = globalThis.__grancypherIconPolls =
            (globalThis.__grancypherIconPolls || 0) + 1;
        if (polls % 30 === 1) {
          try {
            const live = new Set(['global']);
            for (const tab of webTabs) live.add(String(tab.id));
            const stored = await storage.get(null);
            const stale = Object.keys(stored).filter(
                key => key.indexOf(ICON_PREFIX) === 0 &&
                       !live.has(key.slice(ICON_PREFIX.length)));
            if (stale.length) await storage.remove(stale);
          } catch (error) {}
        }
      }
    }

    let iconUrl = '';
    if (icon) {
      try {
        const identity = JSON.stringify(icon);
        if (globalThis.__grancypherIconIdentity === identity) {
          iconUrl = globalThis.__grancypherIconUrl || '';
        } else {
          if (icon.path) {
            const root = new URL(chrome.runtime.getURL('/'));
            const url = new URL(nearest(icon.path), root);
            if (url.protocol !== root.protocol || url.host !== root.host) {
              throw new Error('Action icon outside extension');
            }
            const response = await fetch(url.href);
            if (!response.ok) throw new Error('Action icon unavailable');
            iconUrl = await blobToDataUrl(await response.blob());
          } else if (icon.imageData) {
            const packed = icon.imageData.data
                ? icon.imageData
                : (() => {
                    const size = nearest(icon.imageData);
                    return size && size.w ? size : null;
                  })();
            if (packed) {
              const canvas = new OffscreenCanvas(packed.w, packed.h);
              canvas.getContext('2d').putImageData(
                  new ImageData(new Uint8ClampedArray(packed.d), packed.w, packed.h),
                  0, 0);
              iconUrl = await blobToDataUrl(await canvas.convertToBlob());
            }
          }
          globalThis.__grancypherIconIdentity = identity;
          globalThis.__grancypherIconUrl = iconUrl;
        }
      } catch (error) {
        // 图标坏了不能连角标一起丢。
      }
    }
    return JSON.stringify(
        {t: text || '', c: color || null, i: iconUrl, ok: tabsReadable});
  } catch (e) {
    return JSON.stringify({t: '', c: null, i: '', ok: false});
  }
})()
)js";

// 轮询用的完整表达式 = 前半段 + 共用的 setIcon 记录器 + 后半段。记录器单独成
// 一段是因为装载线程要在轮询之前先把它装上。
const std::string kBadgeExpression =
    std::string(kBadgeHead) + kIconRecorder + kBadgeTail;

constexpr char kExtensionScheme[] = "chrome-extension://";

std::string ExtensionIdFromUrl(const std::string& url) {
  const size_t scheme_size = sizeof(kExtensionScheme) - 1;
  if (url.size() <= scheme_size ||
      url.compare(0, scheme_size, kExtensionScheme) != 0) {
    return std::string();
  }
  const size_t slash = url.find('/', scheme_size);
  if (slash == std::string::npos || slash == scheme_size) {
    return std::string();
  }
  return url.substr(scheme_size, slash - scheme_size);
}

// ws://127.0.0.1:<port>/devtools/page/<id> → /devtools/page/<id>
std::string PathFromWsUrl(const std::string& url) {
  const size_t scheme = url.find("://");
  if (scheme == std::string::npos) {
    return std::string();
  }
  const size_t slash = url.find('/', scheme + 3);
  return slash == std::string::npos ? std::string() : url.substr(slash);
}

unsigned char ClampChannel(int value) {
  return static_cast<unsigned char>(std::clamp(value, 0, 255));
}

// KickNow() 之后连打几轮、每轮之间只歇这么久（毫秒）。扩展是在页面加载完
// 之后才算出新角标的（内容脚本回报给 SW，SW 才 setBadge），所以导航那一刻
// 补一轮往往还读到旧值；连着补三轮才接得住。
constexpr int kBurstRounds = 3;
constexpr int kBurstGapMs = 250;

std::vector<ExtensionBadgeInfo> PollOnce(
    int port,
    const std::vector<std::string>& extension_ids,
    const std::map<std::string, std::string>& side_panel_paths,
    HANDLE stop_event,
    std::set<std::string>* reported_errors) {
  std::vector<ExtensionBadgeInfo> badges;

  std::string body;
  std::string error;
  if (!BrowserCdp::HttpGet(port, "/json/list", &body, &error, 1200)) {
    return badges;
  }
  CefRefPtr<CefValue> root =
      CefParseJSON(body, JSON_PARSER_ALLOW_TRAILING_COMMAS);
  if (root == nullptr || root->GetType() != VTYPE_LIST) {
    return badges;
  }

  CefRefPtr<CefListValue> targets = root->GetList();
  for (size_t i = 0; i < targets->GetSize(); ++i) {
    // 每个 target 都要连一条 WS 再等它求值，叫停了就别再往下排了。
    if (::WaitForSingleObject(stop_event, 0) == WAIT_OBJECT_0) {
      break;
    }
    CefRefPtr<CefDictionaryValue> target = targets->GetDictionary(i);
    if (target == nullptr) {
      continue;
    }
    const std::string type = target->GetString("type").ToString();
    if (type != "service_worker" && type != "page" && type != "background_page") {
      continue;
    }
    const std::string id =
        ExtensionIdFromUrl(target->GetString("url").ToString());
    if (id.empty() ||
        std::find(extension_ids.begin(), extension_ids.end(), id) ==
            extension_ids.end()) {
      continue;
    }
    const std::string path =
        PathFromWsUrl(target->GetString("webSocketDebuggerUrl").ToString());
    if (path.empty()) {
      continue;
    }

    BrowserCdp worker;
    std::string value;
    if (!worker.ConnectPath(port, path, &error, 1500)) {
      continue;
    }
    const auto panel = side_panel_paths.find(id);
    CefRefPtr<CefValue> fallback = CefValue::Create();
    fallback->SetString(panel == side_panel_paths.end() ? "" : panel->second);
    // 每轮顺带把「当前页面」垫片投进这个上下文——同一个上下文里只装一次，
    // 反复投不会把 tabs.query 叠成两层（判据见 page_script.cc）。
    //
    // 为什么在这一路投：Tampermonkey 那句「当前页面」的判断（`getSelected`）
    // 住在 background.js 里，菜单上「篡改猴没有访问此页面的权限」那一行也是它
    // 生成的，只给界面页装垫片清不掉。这个通道本来就是每轮连一次 target、
    // 求值一次表达式，加一段字符串不要额外往返。
    //
    // URL 提示给空串：轮询跑在工作线程上，读活动窗格的 URL 得回 UI 线程，为了
    // 一个提示开这条通路不划算。空串时垫片自己按「活动的非扩展界面 tab」挑。
    const std::string expression =
        std::string("(async () => { ") + BuildExtensionUiShimScript("") +
        " const s = (" + kSidePanelExpression +
        ")(" + CefWriteJSON(fallback, JSON_WRITER_DEFAULT).ToString() +
        "); const badge = JSON.parse(await " + kBadgeExpression +
        "); badge.s = s; return JSON.stringify(badge); })()";
    const bool evaluated =
        worker.EvaluateString(expression, &value, &error, 4500);
    worker.Close();
    if (!evaluated) {
      if (reported_errors->insert("eval:" + id).second) {
        LogApp("扩展角标求值失败 " + id + ": " + error);
      }
      continue;
    }

    ExtensionBadgeInfo info;
    info.extension_id = id;
    CefRefPtr<CefValue> parsed =
        CefParseJSON(value, JSON_PARSER_ALLOW_TRAILING_COMMAS);
    if (parsed != nullptr && parsed->GetType() == VTYPE_DICTIONARY) {
      CefRefPtr<CefDictionaryValue> fields = parsed->GetDictionary();
      info.text = fields->GetString("t").ToString();
      info.icon_data_url = fields->GetString("i").ToString();
      info.answered = fields->GetBool("ok");
      CefRefPtr<CefListValue> requests = fields->GetList("s");
      if (requests) {
        for (size_t j = 0; j < requests->GetSize(); ++j) {
          const std::string url = requests->GetString(j).ToString();
          if (ExtensionIdFromUrl(url) == id) info.side_panel_urls.push_back(url);
        }
      }
      CefRefPtr<CefListValue> color = fields->GetList("c");
      if (color != nullptr && color->GetSize() >= 3) {
        info.red = ClampChannel(color->GetInt(0));
        info.green = ClampChannel(color->GetInt(1));
        info.blue = ClampChannel(color->GetInt(2));
      }
    }

    // 同一个扩展可能挂着好几个可读 target（MV3 的 SW 之外还有 offscreen 这类
    // 后台页），一个扩展回两条就成了「谁排在最后谁说了算」，而后台页读不到
    // action 状态、必是空角标。按扩展合并成一条：只有报 ok 的那一路能定角标
    // 和图标，读不到的那一路照样贡献侧栏请求（它可能就是 sidePanel.open 的
    // 调用方）。
    ExtensionBadgeInfo* slot = nullptr;
    for (ExtensionBadgeInfo& existing : badges) {
      if (existing.extension_id == id) {
        slot = &existing;
        break;
      }
    }
    if (slot == nullptr) {
      badges.push_back(std::move(info));
      continue;
    }
    if (info.answered) {
      if (!slot->answered || slot->text.empty()) {
        slot->text = info.text;
        slot->red = info.red;
        slot->green = info.green;
        slot->blue = info.blue;
      }
      if (slot->icon_data_url.empty()) {
        slot->icon_data_url = info.icon_data_url;
      }
      slot->answered = true;
    }
    slot->side_panel_urls.insert(slot->side_panel_urls.end(),
                                 info.side_panel_urls.begin(),
                                 info.side_panel_urls.end());
  }
  return badges;
}

}  // namespace

namespace {

// ---- 事前注入（停在下标处）用的小工具 ----

CefRefPtr<CefDictionaryValue> JsonObject(const std::string& text) {
  CefRefPtr<CefValue> value =
      CefParseJSON(text, JSON_PARSER_ALLOW_TRAILING_COMMAS);
  return value != nullptr && value->GetType() == VTYPE_DICTIONARY
             ? value->GetDictionary()
             : nullptr;
}

// CefDictionaryValue → 命令的 params 文本。转义交给 CEF：记录器整段是带换行和
// 引号的 JS，手拼字符串迟早把命令拆坏（已经踩过一次 R"js" 定界符）。
std::string ParamsJson(CefRefPtr<CefDictionaryValue> params) {
  CefRefPtr<CefValue> value = CefValue::Create();
  value->SetDictionary(params);
  return CefWriteJSON(value, JSON_WRITER_DEFAULT).ToString();
}

// `{"id":N,"result":{...}}` 里 result 下面某个键的字符串。
std::string ResultFieldString(const std::string& frame, const std::string& key) {
  CefRefPtr<CefDictionaryValue> event = JsonObject(frame);
  CefRefPtr<CefDictionaryValue> result =
      event == nullptr ? nullptr : event->GetDictionary("result");
  return result == nullptr ? std::string() : result->GetString(key).ToString();
}

// 求值响应的返回值：`{"id":N,"result":{"result":{"value":"ok"}}}`。
std::string ResultValueString(const std::string& frame) {
  CefRefPtr<CefDictionaryValue> event = JsonObject(frame);
  CefRefPtr<CefDictionaryValue> outer =
      event == nullptr ? nullptr : event->GetDictionary("result");
  CefRefPtr<CefDictionaryValue> inner =
      outer == nullptr ? nullptr : outer->GetDictionary("result");
  return inner == nullptr ? std::string() : inner->GetString("value").ToString();
}

// 到 deadline 还剩多少毫秒，封顶 cap。0 = 已经没时间了。
int SliceMs(ULONGLONG deadline, int cap) {
  const ULONGLONG now = ::GetTickCount64();
  if (now >= deadline) {
    return 0;
  }
  const unsigned long long left = deadline - now;
  return left > static_cast<unsigned long long>(cap)
             ? cap
             : static_cast<int>(left);
}

bool IsStopped(HANDLE stop_event) {
  return stop_event != nullptr &&
         ::WaitForSingleObject(stop_event, 0) == WAIT_OBJECT_0;
}

// 扩展的「后台」在内核里有两种形状：MV3 的 service worker 和 MV2 的
// background page。装卸垫片 / 记录器要盯的是这两路，界面页（popup、面板）不算。
bool IsBackgroundType(const std::string& type) {
  return type == "service_worker" || type == "background_page";
}

// manifest 里既没有 background、也没有 action 类的键时，这个扩展不可能在启动
// 那一笔写图标，就别让装载线程白等一轮 attachedToTarget。
//
// 只在**确定不需要**时才返回假：文件读不到、JSON 看不懂都算「需要」，宁可白等
// 一次超时，也别把该接的图标漏掉。
bool ManifestMayWriteIcon(const std::string& folder) {
  const std::wstring directory = CefString(folder).ToWString();
  if (directory.empty()) {
    return true;
  }
  std::wstring path = directory;
  if (path.back() != L'\\' && path.back() != L'/') {
    path += L'\\';
  }
  path += L"manifest.json";

  HANDLE file = ::CreateFileW(path.c_str(), GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    return true;
  }
  LARGE_INTEGER size = {};
  ::GetFileSizeEx(file, &size);
  std::string text;
  constexpr long long kLimit = 1 << 20;  // 一百万行以上的 manifest 不存在，读它干嘛
  const long long want =
      size.QuadPart < kLimit ? size.QuadPart : kLimit;
  text.resize(static_cast<size_t>(want));
  DWORD got = 0;
  const bool read_ok =
      want > 0 &&
      ::ReadFile(file, text.data(), static_cast<DWORD>(want), &got, nullptr) &&
      got > 0;
  ::CloseHandle(file);
  if (!read_ok) {
    return true;
  }
  text.resize(got);
  // manifest 带 UTF-8 BOM 时 CefParseJSON 会当垃圾字符报错，先摘掉。
  if (text.compare(0, 3, "\xEF\xBB\xBF") == 0) {
    text.erase(0, 3);
  }
  CefRefPtr<CefDictionaryValue> manifest = JsonObject(text);
  if (manifest == nullptr) {
    return true;
  }
  const bool has_background = manifest->HasKey("background");
  const bool has_action = manifest->HasKey("action") ||
                          manifest->HasKey("browser_action") ||
                          manifest->HasKey("page_action");
  return has_background && has_action;
}

// 「放行到第一句」之后等 Debugger.paused 的预算。停住是内核本地的动作，正常
// 是几毫秒；给到 2.5 秒是为了盖住启动期被别的 target 排队拖慢的那一下。
constexpr int kPauseBudgetMs = 2500;

// 等这个 session 停在第一句之前，回来时给它第一个栈帧的 id。
// 空串 = 没停住（超时 / 被叫停 / 事件形状不对）。
std::string WaitForLineZeroFrame(BrowserCdp* cdp,
                                 const std::string& session_id,
                                 ULONGLONG deadline,
                                 HANDLE stop_event,
                                 std::string* error) {
  for (;;) {
    if (IsStopped(stop_event)) {
      *error = "装载被叫停";
      return std::string();
    }
    const int wait_ms = SliceMs(deadline, 4000);
    if (wait_ms <= 0) {
      *error = "没等到扩展停在第一行";
      return std::string();
    }
    std::string frame;
    if (!cdp->WaitForEvent("Debugger.paused", &frame, error, wait_ms)) {
      return std::string();
    }
    CefRefPtr<CefDictionaryValue> event = JsonObject(frame);
    if (event == nullptr) {
      continue;
    }
    // flattened session 把 sessionId 放在事件的**顶层**，不在 params 里。
    if (event->GetString("sessionId").ToString() != session_id) {
      continue;
    }
    CefRefPtr<CefDictionaryValue> params = event->GetDictionary("params");
    CefRefPtr<CefListValue> frames =
        params == nullptr ? nullptr : params->GetList("callFrames");
    if (frames == nullptr || frames->GetSize() == 0) {
      *error = "Debugger.paused 里没有可用的栈帧";
      return std::string();
    }
    CefRefPtr<CefDictionaryValue> first = frames->GetDictionary(0);
    if (first == nullptr) {
      *error = "Debugger.paused 的栈帧读不出";
      return std::string();
    }
    return first->GetString("callFrameId").ToString();
  }
}

// 放行 + 拆断点。不管前面走到哪一步都要调：扩展的 service worker 被按在第一行
// 不动，那个扩展就整个瘫了——比图标丢了严重得多。
//
// resume 在没有暂停时是一条错误响应（"not paused"），这里当噪音忽略；
// disable 放最后，它顺手把内核里这个 session 的调试状态清掉。
void ReleaseFirstLinePause(BrowserCdp* cdp,
                           const std::string& session_id,
                           const std::string& breakpoint_id) {
  std::string ignored;
  cdp->Call("Debugger.resume", "{}", nullptr, &ignored, 1500, &session_id);
  if (!breakpoint_id.empty()) {
    CefRefPtr<CefDictionaryValue> remove = CefDictionaryValue::Create();
    remove->SetString("breakpointId", breakpoint_id);
    cdp->Call("Debugger.removeBreakpoint", ParamsJson(remove), nullptr, &ignored,
              1500, &session_id);
  }
  cdp->Call("Debugger.disable", "{}", nullptr, &ignored, 1500, &session_id);
}

// 认领这个扩展的后台 target。别的（网页标签页、别的扩展的后台）一看到就放行——
// 按住它们不是我们的事，多留一秒就多卡一秒。
//
// 只接**真被按住**的那条（`waitingForDebugger`）。内核没按住就意味着它已经在跑，
// 这时候下断点等不到任何 `Debugger.paused`，白等一整个预算；立刻返回假，让调用方
// 马上去走后补那一路。
//
// 返回假 = 窗口内没等到（这个扩展根本没有后台 / 内核没按住 / 被叫停 / 事件流断了）。
bool ClaimBackgroundAttach(BrowserCdp* cdp,
                           const std::string& extension_id,
                           ULONGLONG deadline,
                           HANDLE stop_event,
                           std::string* session_id,
                           std::string* target_url,
                           std::string* error) {
  for (;;) {
    if (IsStopped(stop_event)) {
      *error = "装载被叫停";
      return false;
    }
    const int wait_ms = SliceMs(deadline, 4000);
    if (wait_ms <= 0) {
      *error = "没等到扩展的后台出生";
      return false;
    }
    std::string frame;
    if (!cdp->WaitForEvent("Target.attachedToTarget", &frame, error, wait_ms)) {
      return false;
    }
    CefRefPtr<CefDictionaryValue> event = JsonObject(frame);
    CefRefPtr<CefDictionaryValue> params =
        event == nullptr ? nullptr : event->GetDictionary("params");
    CefRefPtr<CefDictionaryValue> info =
        params == nullptr ? nullptr : params->GetDictionary("targetInfo");
    if (info == nullptr) {
      continue;
    }
    const std::string candidate = params->GetString("sessionId").ToString();
    if (candidate.empty()) {
      continue;
    }
    const std::string url = info->GetString("url").ToString();
    const std::string type = info->GetString("type").ToString();
    if (!IsBackgroundType(type) || ExtensionIdFromUrl(url) != extension_id) {
      std::string ignored;
      cdp->Call("Runtime.runIfWaitingForDebugger", "{}", nullptr, &ignored, 2000,
                &candidate);
      continue;
    }
    // 这个扩展的后台出生了。把它的出生方式记下来：内核查住 = 我们能注入；
    // 没查住 = 它已经在跑，只能事后补。这行是两次实测（2026-11-02 图标探针
    // 四轮里挂两轮，报 `等待 Debugger.paused 超时`）唯一能把两种情况分开的证据。
    const bool held = params->GetBool("waitingForDebugger");
    LogApp("扩展后台出生 " + extension_id + " type=" + type +
           " 按住=" + (held ? "是" : "否") + " url=" + url);
    if (!held) {
      *error = "内核没有按住这个后台，它已经在跑";
      return false;
    }
    *session_id = candidate;
    *target_url = url;
    return true;
  }
}

// 对已经按在第一句之前的那个 session：下断点 → 放行 → 停住 → 在它自己的栈帧里
// 跑 |js| → 放行走人。返回求值的答案（字符串），空串 = 没装上，原因在 |error|。
//
// |pause_budget_ms| 是「等它停在第一句」这一段的预算，**不要**把调用方等出生那份
// deadline 传进来：那是两个互不相干的时刻。启动期外壳同时在开窗口、建标签页，认领
// 循环得逐个放行，出生能吃掉整个窗口——共用的那次实测 4 轮里挂 1 轮，报
// `等待 Debugger.paused 超时`（2026-11-02 图标探针）。
//
// 任何一步砸了都照样走到 ReleaseFirstLinePause：扩展的后台被按在第一句不动，
// 那个扩展就整个瘫了——比垫片没装上严重得多。
std::string InjectAtFirstLine(BrowserCdp* cdp,
                              const std::string& session_id,
                              const std::string& target_url,
                              const std::string& js,
                              int pause_budget_ms,
                              HANDLE stop_event,
                              std::string* error) {
  const ULONGLONG pause_deadline =
      ::GetTickCount64() + static_cast<ULONGLONG>(pause_budget_ms);
  std::string breakpoint_id;
  std::string answer;
  do {
    std::string result;
    if (!cdp->Call("Debugger.enable", "{}", &result, error, 3000, &session_id)) {
      break;
    }

    CefRefPtr<CefDictionaryValue> breakpoint = CefDictionaryValue::Create();
    breakpoint->SetString("url", target_url);
    breakpoint->SetInt("lineNumber", 0);
    if (!cdp->Call("Debugger.setBreakpointByUrl", ParamsJson(breakpoint), &result,
                   error, 3000, &session_id)) {
      break;
    }
    breakpoint_id = ResultFieldString(result, "breakpointId");

    if (!cdp->Call("Runtime.runIfWaitingForDebugger", "{}", nullptr, error, 3000,
                   &session_id)) {
      break;
    }

    const std::string call_frame_id = WaitForLineZeroFrame(
        cdp, session_id, pause_deadline, stop_event, error);
    if (call_frame_id.empty()) {
      break;
    }

    CefRefPtr<CefDictionaryValue> evaluate = CefDictionaryValue::Create();
    evaluate->SetString("callFrameId", call_frame_id);
    evaluate->SetString("expression", js);
    evaluate->SetBool("returnByValue", true);
    // 注意：worker 停在断点上时 `Runtime.evaluate` 是不答话的（整个 isolate 冻着），
    // 只有 evaluateOnCallFrame 能在这一帧里跑东西。
    if (!cdp->Call("Debugger.evaluateOnCallFrame", ParamsJson(evaluate), &result,
                   error, 3000, &session_id)) {
      break;
    }
    answer = ResultValueString(result);
  } while (false);

  ReleaseFirstLinePause(cdp, session_id, breakpoint_id);
  return answer;
}

// 这个扩展有没有**已经活着**的后台。返回 targetId，空串 = 没有（后台睡着或
// 根本没有后台）——那不算错误，走「按在第一句之前」那一路。
std::string FindLiveBackground(BrowserCdp* cdp,
                               const std::string& extension_id,
                               std::string* error) {
  std::string result;
  if (!cdp->Call("Target.getTargets", "{}", &result, error, 3000)) {
    return std::string();
  }
  CefRefPtr<CefDictionaryValue> frame = JsonObject(result);
  CefRefPtr<CefDictionaryValue> root =
      frame == nullptr ? nullptr : frame->GetDictionary("result");
  CefRefPtr<CefListValue> targets =
      root == nullptr ? nullptr : root->GetList("targetInfos");
  if (targets == nullptr) {
    *error = "Target.getTargets 返回了看不懂的列表";
    return std::string();
  }
  for (size_t i = 0; i < targets->GetSize(); ++i) {
    CefRefPtr<CefDictionaryValue> target = targets->GetDictionary(i);
    if (target == nullptr) {
      continue;
    }
    if (!IsBackgroundType(target->GetString("type").ToString())) {
      continue;
    }
    if (ExtensionIdFromUrl(target->GetString("url").ToString()) !=
        extension_id) {
      continue;
    }
    return target->GetString("targetId").ToString();
  }
  return std::string();
}

// 后台活着就直接投。走 `Target.attachToTarget` 而不是它那条
// `webSocketDebuggerUrl`：装载线程自己攥着一条 browser 级 WS，实测这时候再给
// 同一个 target 单开一条 page WS 是不答话的（probe_sw_first_query.py，
// 2026-11-01），扁平化 session 才是这条路。
bool InjectIntoLiveBackground(BrowserCdp* cdp,
                              const std::string& target_id,
                              const std::string& js,
                              std::string* answer,
                              std::string* error) {
  CefRefPtr<CefDictionaryValue> attach = CefDictionaryValue::Create();
  attach->SetString("targetId", target_id);
  attach->SetBool("flatten", true);
  std::string result;
  if (!cdp->Call("Target.attachToTarget", ParamsJson(attach), &result, error,
                 3000)) {
    return false;
  }
  const std::string session_id = ResultFieldString(result, "sessionId");
  if (session_id.empty()) {
    *error = "Target.attachToTarget 没给 sessionId";
    return false;
  }

  CefRefPtr<CefDictionaryValue> evaluate = CefDictionaryValue::Create();
  evaluate->SetString("expression", js);
  evaluate->SetBool("awaitPromise", true);
  evaluate->SetBool("returnByValue", true);
  const bool evaluated = cdp->Call("Runtime.evaluate", ParamsJson(evaluate),
                                   &result, error, 5000, &session_id);

  // 用完就松手：留着一条 attached session 等于一直占着那个后台的调试状态。
  std::string ignored;
  CefRefPtr<CefDictionaryValue> detach = CefDictionaryValue::Create();
  detach->SetString("targetId", target_id);
  detach->SetString("sessionId", session_id);
  cdp->Call("Target.detachFromTarget", ParamsJson(detach), nullptr, &ignored,
            2000);
  if (!evaluated) {
    return false;
  }
  *answer = ResultValueString(result);
  return true;
}

// 垫片本身是一段同步的 IIFE（见 page_script.cc 的 kExtensionUiShimTemplate），
// 所以能在第一句之前当场装好。外面套一层把哨兵读回来：
//   'true'      = 装上了（或早就装上了）
//   'entered'   = 已经在跑，但还在等 chrome.tabs 挂上来
//   其余            = 没装上（'no-tabs-api' / 'failed' / 'undefined'）
std::string UiShimExpression(const std::string& current_page_url) {
  return "(() => { try { " + BuildExtensionUiShimScript(current_page_url) +
         " } catch (e) {} return String(globalThis.__grancypherExtUiShimmed);"
         " })()";
}

}  // namespace

bool BeginStartupHold(BrowserCdp* cdp, std::string* error) {
  if (cdp == nullptr || !cdp->connected()) {
    *error = "内核调试端点未连接";
    return false;
  }
  // 之后每个新出生的 target 都停在第一句之前等放行。flatten 是要的：不 flatten
  // 就得为那个 worker 再连一条 WS，而我们要的恰好是「在它自己的 session 里、
  // 用这条已经连着的 browser WS」下断点和求值。
  return cdp->Call(
      "Target.setAutoAttach",
      "{\"autoAttach\":true,\"waitForDebuggerOnStart\":true,\"flatten\":true}",
      nullptr, error);
}

bool PatchIconRecorderBeforeStart(BrowserCdp* cdp,
                                  const std::string& extension_id,
                                  const std::string& folder,
                                  HANDLE stop_event,
                                  std::string* error,
                                  int timeout_ms) {
  if (cdp == nullptr || !cdp->connected()) {
    *error = "内核调试端点未连接";
    return false;
  }
  if (!ManifestMayWriteIcon(folder)) {
    // 没有 background 或没有 action，就没有「启动那一笔图标写入」可记，兜底那
    // 一路也是白跑。当作已经处理完，别让调用方再补一次补丁。
    return true;
  }
  const ULONGLONG deadline =
      ::GetTickCount64() + static_cast<ULONGLONG>(timeout_ms);

  std::string session_id;
  std::string worker_url;
  if (!ClaimBackgroundAttach(cdp, extension_id, deadline, stop_event,
                             &session_id, &worker_url, error)) {
    return false;
  }

  // 实测（probe_sw_pause.py）：停住这一拍 `chrome.action` 已经装好，而扩展自己的
  // 第一句还没跑——正是接住第一笔 setIcon 的那扇门。
  std::string reason;
  const std::string value = InjectAtFirstLine(cdp, session_id, worker_url,
                                              kIconRecorder, kPauseBudgetMs,
                                              stop_event, &reason);
  if (value == "ok") {
    LogApp("扩展图标记录器已抢先就位 " + extension_id);
    return true;
  }
  if (value == "unsupported") {
    // 这个后台确实没有 action / storage，不用兜底再试一次。
    LogApp("扩展后台没有 action/storage，不需要图标记录器 " + extension_id);
    return true;
  }
  *error = value.empty() ? (reason.empty() ? "记录器没装上" : reason)
                         : ("记录器回答：" + value);
  return false;
}

bool EnsureExtensionUiShim(BrowserCdp* cdp,
                           const std::string& ui_page_url,
                           const std::string& current_page_url,
                           HANDLE stop_event,
                           std::string* error,
                           int hold_timeout_ms) {
  if (cdp == nullptr || !cdp->connected()) {
    *error = "内核调试端点未连接";
    return false;
  }
  const std::string extension_id = ExtensionIdFromUrl(ui_page_url);
  if (extension_id.empty()) {
    *error = "界面页 URL 里读不出扩展 id";
    return false;
  }
  const std::string shim = UiShimExpression(current_page_url);

  // 1) 后台活着：直接投，不用按住房间。它醒来的那一拍确实已经过去了，但菜单是
  //    弹窗打开之后才生成的，投在投之后照样改得到这一份。
  std::string live_error;
  const std::string live_target =
      FindLiveBackground(cdp, extension_id, &live_error);
  if (!live_target.empty()) {
    std::string answer;
    if (!InjectIntoLiveBackground(cdp, live_target, shim, &answer, &live_error)) {
      *error = live_error;
      return false;
    }
    if (answer != "true") {
      *error = "垫片回答：" + answer;
      return false;
    }
    LogApp("扩展后台垫片已就位 " + extension_id);
    return true;
  }

  // 2) 后台睡了（MV3 三十秒就停）。叫醒它的那一刻才是关键：它睁眼第一句就是
  //    `chrome.tabs.query({active, lastFocusedWindow})`，而轮询最快也要一秒以后
  //    才碰到它。那一拍内核答的是「弹窗自己那个标签页」——外壳把 popup 也做成
  //    了一个内核窗口，它在标签页模型里就是一个抢走活动位的页面——菜单上于是
  //    写「没有访问此页面的权限」。
  //
  //    这一路要让内核把新出生的 target 按在第一句之前，认领这个扩展的后台、投好
  //    垫片再放行。实测（probe_sw_first_query.py，2026-11-01）：改得到唤醒后的
  //    第一次查询，代价 86ms；不按住的对照组复现症状。
  if (!BeginStartupHold(cdp, error)) {
    return false;
  }
  const ULONGLONG deadline =
      ::GetTickCount64() + static_cast<ULONGLONG>(hold_timeout_ms);
  std::string session_id;
  std::string target_url;
  const bool claimed =
      ClaimBackgroundAttach(cdp, extension_id, deadline, stop_event, &session_id,
                            &target_url, error);
  std::string answer;
  if (claimed) {
    std::string reason;
    answer = InjectAtFirstLine(cdp, session_id, target_url, shim,
                               kPauseBudgetMs, stop_event, &reason);
    if (answer.empty()) {
      *error = reason;
    }
  }
  FinishStartupHold(cdp);
  if (!claimed) {
    return false;
  }
  if (answer != "true") {
    if (error->empty()) {
      *error = "垫片回答：" + (answer.empty() ? std::string("(空)") : answer);
    }
    return false;
  }
  LogApp("扩展后台垫片抢在第一句之前就位 " + extension_id);
  return true;
}

void FinishStartupHold(BrowserCdp* cdp) {
  if (cdp == nullptr || !cdp->connected()) {
    return;
  }
  std::string error;
  // 先把还攥在手里的 target 放开：认领循环只处理它当时看得到的那些，晚几百毫秒
  // 出生的（下一个扩展的后台、刚点开的新标签页）只能在这里补。顺序不能倒——
  // 先关 autoAttach 再放行的话，中间出生的那一个就没人管了。
  // 读到一次安静（100ms 内没新事件）就走，不给装载线程添固定延时。
  const ULONGLONG until = ::GetTickCount64() + 400;
  std::set<std::string> released;
  while (::GetTickCount64() < until) {
    std::string frame;
    if (!cdp->WaitForEvent("Target.attachedToTarget", &frame, &error, 100)) {
      break;
    }
    CefRefPtr<CefDictionaryValue> event = JsonObject(frame);
    CefRefPtr<CefDictionaryValue> params =
        event == nullptr ? nullptr : event->GetDictionary("params");
    const std::string session_id =
        params == nullptr ? std::string() : params->GetString("sessionId").ToString();
    if (session_id.empty() || !released.insert(session_id).second) {
      continue;
    }
    cdp->Call("Runtime.runIfWaitingForDebugger", "{}", nullptr, &error, 1500,
              &session_id);
  }
  // 关掉「一出生就按住」。三条都得带上，少一条内核就不收（实测 2026-11-02，
  // CEF 156）：只给 `autoAttach:false` 报 `mandatory field missing
  // waitForDebuggerOnStart`，带上它但不 flatten 报 `Only flatten protocol is
  // supported with browser level auto-attach`。这一步不能省，也没省的道理：
  // 漏掉它，之后每个新出生的 target——包括 `browser_ui` 那种系统弹窗——都会
  // 停在第一行等一个再也不会来的放行。
  if (!cdp->Call("Target.setAutoAttach",
                 "{\"autoAttach\":false,\"waitForDebuggerOnStart\":false,"
                 "\"flatten\":true}",
                 nullptr, &error, 2000)) {
    LogApp("解除扩展启动暂停失败: " + error);
  }
}

bool PatchExtensionIconRecorder(int port,
                                const std::string& extension_id,
                                HANDLE stop_event,
                                int timeout_ms) {
  const ULONGLONG deadline = ::GetTickCount64() + timeout_ms;
  std::set<std::string> tried;
  while (::GetTickCount64() < deadline) {
    if (::WaitForSingleObject(stop_event, 0) == WAIT_OBJECT_0) {
      return false;
    }
    std::string body;
    std::string error;
    if (BrowserCdp::HttpGet(port, "/json/list", &body, &error, 1200)) {
      CefRefPtr<CefValue> root =
          CefParseJSON(body, JSON_PARSER_ALLOW_TRAILING_COMMAS);
      if (root != nullptr && root->GetType() == VTYPE_LIST) {
        CefRefPtr<CefListValue> targets = root->GetList();
        for (size_t i = 0; i < targets->GetSize(); ++i) {
          CefRefPtr<CefDictionaryValue> target = targets->GetDictionary(i);
          if (target == nullptr) {
            continue;
          }
          // 只盯后台那两路：装载这一刻扩展页面（popup / 选项页）还不存在，而
          // 第一笔图标正是后台写的。页面那一路交给轮询。
          const std::string type = target->GetString("type").ToString();
          if (type != "service_worker" && type != "background_page") {
            continue;
          }
          if (ExtensionIdFromUrl(target->GetString("url").ToString()) !=
              extension_id) {
            continue;
          }
          const std::string path = PathFromWsUrl(
              target->GetString("webSocketDebuggerUrl").ToString());
          if (path.empty() || !tried.insert(path).second) {
            continue;
          }
          BrowserCdp worker;
          std::string value;
          if (!worker.ConnectPath(port, path, &error, 1500)) {
            continue;
          }
          const bool evaluated =
              worker.EvaluateString(kIconRecorder, &value, &error, 2000);
          worker.Close();
          if (evaluated && value == "ok") {
            LogApp("扩展图标记录器已就位 " + extension_id);
            return true;
          }
        }
      }
    }
    ::Sleep(40);
  }
  return false;
}

ExtensionBadgeWatcher::~ExtensionBadgeWatcher() {
  Stop();
}

void ExtensionBadgeWatcher::Start(int debug_port,
                                  std::vector<std::string> extension_ids,
                                  Callback callback,
                                  int interval_ms,
                                  std::map<std::string, std::string> side_panel_paths) {
  Stop();
  if (debug_port <= 0 || extension_ids.empty() || !callback) {
    return;
  }
  port_ = debug_port;
  extension_ids_ = std::move(extension_ids);
  side_panel_paths_ = std::move(side_panel_paths);
  callback_ = std::move(callback);
  interval_ms_ = std::max(interval_ms, 500);

  stop_event_ = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
  wake_event_ = ::CreateEventW(nullptr, FALSE, FALSE, nullptr);
  if (stop_event_ == nullptr || wake_event_ == nullptr) {
    LogApp("创建扩展角标停止事件失败");
    if (stop_event_ != nullptr) {
      ::CloseHandle(stop_event_);
      stop_event_ = nullptr;
    }
    if (wake_event_ != nullptr) {
      ::CloseHandle(wake_event_);
      wake_event_ = nullptr;
    }
    return;
  }
  burst_rounds_ = 0;
  thread_ = ::CreateThread(nullptr, 0, &ExtensionBadgeWatcher::ThreadProc, this,
                           0, nullptr);
  if (thread_ == nullptr) {
    ::CloseHandle(stop_event_);
    stop_event_ = nullptr;
    ::CloseHandle(wake_event_);
    wake_event_ = nullptr;
    LogApp("创建扩展角标线程失败");
    return;
  }
  LogApp("扩展角标轮询已启动（" + std::to_string(extension_ids_.size()) +
         " 个扩展）");
}

void ExtensionBadgeWatcher::Stop() {
  if (stop_event_ != nullptr) {
    ::SetEvent(stop_event_);
  }
  if (thread_ != nullptr) {
    // 这里等的是工作线程，而它的 CDP 请求要回 UI 线程应答——Stop() 正是在
    // UI 线程上被调（1.5 秒的扩展同步里、窗口 Release 里）。所以线程必须
    // 能被叫停：Run() 给本线程装了打断事件，socket 等待最多一个切片
    // （100ms）就返回。等超过 100ms 说明上面这个前提破了，记下来。
    const ULONGLONG began = ::GetTickCount64();
    ::WaitForSingleObject(thread_, 2000);
    const ULONGLONG waited = ::GetTickCount64() - began;
    if (waited > 100) {
      LogApp("扩展角标线程收尾用了 " + std::to_string(waited) + "ms");
    }
    ::CloseHandle(thread_);
    thread_ = nullptr;
  }
  if (stop_event_ != nullptr) {
    ::CloseHandle(stop_event_);
    stop_event_ = nullptr;
  }
  if (wake_event_ != nullptr) {
    ::CloseHandle(wake_event_);
    wake_event_ = nullptr;
  }
  callback_ = nullptr;
  extension_ids_.clear();
  side_panel_paths_.clear();
}

bool ExtensionBadgeWatcher::KickNow() {
  if (thread_ == nullptr || wake_event_ == nullptr) {
    return false;
  }
  burst_rounds_ = kBurstRounds;
  ::SetEvent(wake_event_);
  return true;
}

DWORD WINAPI ExtensionBadgeWatcher::ThreadProc(void* param) {
  static_cast<ExtensionBadgeWatcher*>(param)->Run();
  return 0;
}

void ExtensionBadgeWatcher::Run() {
  // 让本线程的所有 CDP 等待都能被 stop_event_ 叫醒（见 browser_cdp.h）。
  SetCdpInterruptEvent(stop_event_);
  std::map<std::string, ExtensionBadgeInfo> delivered;
  while (::WaitForSingleObject(stop_event_, 0) == WAIT_TIMEOUT) {
    const ULONGLONG started = ::GetTickCount64();
    std::vector<ExtensionBadgeInfo> badges =
        PollOnce(port_, extension_ids_, side_panel_paths_, stop_event_,
                 &reported_errors_);
    FilterUnchangedExtensionBadges(badges, delivered);
    if (!badges.empty() &&
        ::WaitForSingleObject(stop_event_, 0) == WAIT_TIMEOUT && callback_) {
      callback_(std::move(badges));
    }
    const int burst = burst_rounds_ > 0 ? burst_rounds_.fetch_sub(1) : 0;
    const int gap_ms = burst > 0 ? kBurstGapMs : interval_ms_;
    const ULONGLONG elapsed = ::GetTickCount64() - started;
    const DWORD remain = elapsed < static_cast<ULONGLONG>(gap_ms)
                             ? static_cast<DWORD>(gap_ms - elapsed)
                             : 0;
    // 睡这一觉同时盯着两个事件：stop 收尾，wake 是 KickNow() 踢一脚，
    // 踢了就不等完剩余时间，下一轮马上开始。
    HANDLE handles[2] = {stop_event_, wake_event_};
    ::WaitForMultipleObjects(2, handles, FALSE, remain);
  }
}

}  // namespace grancypher
