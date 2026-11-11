// Copyright 2026 Grancypher. All rights reserved.
//
// 游戏区自适应的纯计算部分。
//
// 抽出来是因为窗口/CEF 那一半没法在树外跑单测，而**差值怎么算**恰恰是旧版
// 踩过最多坑的地方：单窗格漏掉副窗格、把新测量和旧视口混在一起、每次 1px
// 的浮动都跟着改窗口……这些小错误都能用纯函数固定住。
//
// 单位约定：所有宽度都是 **DIP**（Qt 的逻辑像素），来自页面的两个值先按
// 「窗格 DIP 宽 / 页面 CSS 视口宽」换算，不在这里做 DPI 缩放。

#ifndef GRANCYPHER_HOST_GAME_FIT_MATH_H_
#define GRANCYPHER_HOST_GAME_FIT_MATH_H_

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace grancypher {

// 一个可见窗格的测量结果。
struct GamePaneFitInput {
  // 页面量到的游戏画布宽度（CSS px）。
  double content_css = 0.0;
  // 同一时刻的 window.innerWidth（CSS px）。
  double viewport_css = 0.0;
  // 这个窗格在外壳里的 DIP 宽度（Qt 的 width() 或旧版 ActualWidth）。
  double pane_width_dip = 0.0;
};

// 单个窗格需要补多少 DIP：把「内容比视口宽出的那一点」按当前窗格宽度换算。
//
// 正常 DPI 下 CSS px 和 DIP 是 1:1，留着比例是为了页面缩放不为 1 时也算对。
inline double PaneCorrectionDip(const GamePaneFitInput& pane) {
  if (pane.viewport_css <= 0.0 || pane.pane_width_dip <= 0.0) {
    return 0.0;
  }
  return (pane.content_css - pane.viewport_css) * pane.pane_width_dip /
         pane.viewport_css;
}

struct GameFitResult {
  // 所有窗格差值之和。窗口宽度的目标增量。
  double correction_dip = 0.0;
  int visible_panes = 0;
  int target_width_dip = 0;
  bool should_resize = false;
};

// 旧版 MainWindow.ResizeToKnownGameWidths 的计算部分。
//
// |panes| 只包含**可见**窗格；单窗格时就是主窗格，双视图时是两栏。
inline GameFitResult ComputeGameFit(const GamePaneFitInput* panes,
                                    int count,
                                    int current_width_dip) {
  GameFitResult result;
  int target = current_width_dip;
  for (int i = 0; i < count; ++i) {
    if (panes[i].pane_width_dip <= 0.0) {
      continue;
    }
    ++result.visible_panes;
    const double correction = PaneCorrectionDip(panes[i]);
    result.correction_dip += correction;
    // Each pane must fit independently after converting to whole DIP.
    target += static_cast<int>(std::ceil(correction));
  }

  target = std::clamp(target, 180, 4096);
  result.target_width_dip = target;

  // Keep the shrink dead zone to avoid oscillation. Even small deficits
  // can clip the game and need to grow the window.
  result.should_resize =
      target > current_width_dip || current_width_dip - target >= 3;
  return result;
}

// 一次「缩小」的事前记录。裁切到底裁掉的是右边空白还是游戏画面，只有在新
// 宽度上重新量一次画布才知道，所以要留着这三个数等下一次测量来对账。
struct GameShrinkProbe {
  // 缩小前的窗口宽（DIP）。
  int before_width_dip = 0;
  // 实际缩小到的窗口宽（DIP）。
  int after_width_dip = 0;
  // 缩小那一刻量到的画布宽（CSS px），裁切就是照着它做的。
  double content_css_before = 0.0;
  // 有一次缩小等着对账。
  bool pending = false;
};

enum class GameShrinkVerdict {
  // 没有等着对账的缩小，或这次测量对不上（窗口被别人改过）。
  kNothingPending,
  // 画布没怎么动：裁掉的是空白，裁切能收敛。
  kConverged,
  // 画布跟着窗口一起变窄：每裁一次目标就更小，收敛不了。
  kCanvasFollowsViewport,
};

// GBF 的画布宽度是按视口重排的，不是一块固定画布。用户日志里量到过
// 1448→641（画布 595）之后又 641→367（画布 321）：视口每缩一次，画布就跟着
// 小一次，差值永远是负的，窗口一路缩到 180 的下限才停——主页看起来就只剩立绘。
// 所以缩完之后拿新宽度上的测量对一次账，掉得多就判定这是视口耦合的布局。
//
// 阈值：8 CSS px 是 GBF 重排的舍入余量（回报本身已经按 1px 过滤过），再往上
// 还要超过被裁掉宽度的 10% 才算。595→321 那种一次掉 274 的，怎么都逃不掉。
inline GameShrinkVerdict ClassifyShrink(const GameShrinkProbe& probe,
                                        int current_width_dip,
                                        double content_css) {
  if (!probe.pending) {
    return GameShrinkVerdict::kNothingPending;
  }
  const int removed = probe.before_width_dip - probe.after_width_dip;
  if (removed <= 0) {
    return GameShrinkVerdict::kNothingPending;
  }
  // 宽度对不上说明中间有人改过窗口（用户拖动、侧栏预留），这次不作数。
  if (std::abs(current_width_dip - probe.after_width_dip) > 6) {
    return GameShrinkVerdict::kNothingPending;
  }
  const double lost = probe.content_css_before - content_css;
  if (lost > std::max(8.0, static_cast<double>(removed) * 0.1)) {
    return GameShrinkVerdict::kCanvasFollowsViewport;
  }
  return GameShrinkVerdict::kConverged;
}

// 双视图时每一栏自己的目标宽度。
//
// 每栏独立向上取整，和 ComputeGameFit 的整窗目标保持一致。
inline bool ComputeSplitWidths(int left_dip,
                               int right_dip,
                               double left_correction_dip,
                               double right_correction_dip,
                               int* left_target,
                               int* right_target) {
  if (left_dip <= 0 || right_dip <= 0) {
    return false;
  }
  *left_target = left_dip + static_cast<int>(std::ceil(left_correction_dip));
  *right_target = right_dip + static_cast<int>(std::ceil(right_correction_dip));
  return true;
}

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_GAME_FIT_MATH_H_
