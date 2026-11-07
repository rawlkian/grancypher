// Copyright 2026 Grancypher. All rights reserved.

#include "grancypher/host/browser_data.h"

#include <memory>
#include <utility>
#include <vector>

#include "include/cef_values.h"

#include "grancypher/host/cef_host.h"
#include "grancypher/host/devtools_channel.h"
#include "grancypher/host/host_log.h"
#include "grancypher/host/managed_cache.h"

namespace grancypher {
namespace {

// 旧版主页就是游戏站点。站点数据按来源清，这里固定带上它。
constexpr char kGameOrigin[] = "https://game.granbluefantasy.jp";

// "https://host/path" → "https://host"。解析失败返回空串。
std::string OriginOf(const std::string& url) {
  const size_t scheme = url.find("://");
  if (scheme == std::string::npos) {
    return std::string();
  }
  const size_t path = url.find('/', scheme + 3);
  return path == std::string::npos ? url : url.substr(0, path);
}

// 一步：拿到结果回调也算它的职责。回调保证被调一次。
using StepResult = std::function<void(bool ok, std::string error)>;
using Step = std::function<void(StepResult)>;

// 顺序执行一串步骤。任何一步失败都记下来但继续往下走——缓存清不掉不该
// 拦住清 Cookies。全部走完再回报，失败项拼进 detail。
void RunSteps(std::vector<std::pair<std::string, Step>> steps,
              std::function<void(bool, const std::string&)> done) {
  struct State {
    std::vector<std::pair<std::string, Step>> steps;
    size_t index = 0;
    std::string errors;
    std::function<void(bool, const std::string&)> done;
  };
  auto state = std::make_shared<State>();
  state->steps = std::move(steps);
  state->done = std::move(done);

  auto advance = std::make_shared<std::function<void()>>();
  *advance = [state, advance] {
    if (state->index >= state->steps.size()) {
      state->done(state->errors.empty(), state->errors);
      return;
    }
    auto& entry = state->steps[state->index++];
    entry.second([state, advance, label = entry.first](bool ok,
                                                       std::string error) {
      if (!ok) {
        if (!state->errors.empty()) {
          state->errors += "；";
        }
        state->errors += label + "失败：" + error;
      }
      (*advance)();
    });
  };
  (*advance)();
}

// 发一条 CDP 命令。通道不可用时直接走失败回调，不会静默卡住。
void SendCdp(const std::string& method,
             CefRefPtr<CefDictionaryValue> params,
             StepResult callback) {
  DevToolsChannel* channel = CdpChannel();
  if (channel == nullptr || !channel->attached()) {
    callback(false, "内核还没就绪");
    return;
  }
  const int id = channel->Send(
      method, params,
      [method, callback](bool ok, const std::string& json) {
        if (ok) {
          callback(true, std::string());
          return;
        }
        LogApp("CDP " + method + " 失败: " + json);
        callback(false, json.empty() ? std::string("命令被拒绝") : json);
      });
  if (id == 0) {
    callback(false, "命令没有发出去");
  }
}

}  // namespace

void ClearBrowserData(BrowserDataScope scope,
                      std::function<void(bool ok, const std::string& detail)>
                          done) {
  std::vector<std::pair<std::string, Step>> steps;

  if (scope == BrowserDataScope::kCache || scope == BrowserDataScope::kAll) {
    steps.emplace_back("清除缓存", [](StepResult cb) {
      SendCdp("Network.clearBrowserCache", nullptr, std::move(cb));
    });
    // 托管资源缓存是独立的目录，CDP 的 Network.clearBrowserCache 不碰它。
    // 同步删除是刻意的：这一步要做完才能说「缓存已清空」。
    steps.emplace_back("清除托管资源缓存", [](StepResult cb) {
      ClearManagedCache();
      cb(true, std::string());
    });
  }
  if (scope == BrowserDataScope::kCookies || scope == BrowserDataScope::kAll) {
    steps.emplace_back("清除 Cookies", [](StepResult cb) {
      SendCdp("Network.clearBrowserCookies", nullptr, std::move(cb));
    });
  }
  if (scope == BrowserDataScope::kAll) {
    std::vector<std::string> origins{kGameOrigin};
    if (CefRefPtr<CefBrowser> browser = CurrentBrowser()) {
      if (browser->GetMainFrame() != nullptr) {
        const std::string origin =
            OriginOf(browser->GetMainFrame()->GetURL().ToString());
        if (!origin.empty() && origin != kGameOrigin) {
          origins.push_back(origin);
        }
      }
    }
    for (const std::string& origin : origins) {
      steps.emplace_back("清除站点数据 " + origin,
                         [origin](StepResult cb) {
                           CefRefPtr<CefDictionaryValue> params =
                               CefDictionaryValue::Create();
                           params->SetString("origin", origin);
                           params->SetString("storageTypes", "all");
                           SendCdp("Storage.clearDataForOrigin", params,
                                   std::move(cb));
                         });
    }
  }

  RunSteps(std::move(steps), std::move(done));
}

}  // namespace grancypher
