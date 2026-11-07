// A12 双视图自适应的纯计算测试。
//
// 窗口/CEF 那一半只能在真实程序里跑，但旧版踩过的坑（只算主窗格、把两栏
// 差值相加却让分隔条平均分、1px 抖动、死区算错窗格数）全在 game_fit_math.h
// 里，可以直接固定住。

#include "grancypher/host/game_fit_math.h"

#include <cmath>

#include "testing/gtest/include/gtest/gtest.h"

namespace grancypher {
namespace {

GamePaneFitInput Pane(double content, double viewport, double width) {
  GamePaneFitInput pane;
  pane.content_css = content;
  pane.viewport_css = viewport;
  pane.pane_width_dip = width;
  return pane;
}

bool Near(double value, double expected) {
  return std::fabs(value - expected) < 1e-6;
}

TEST(GameFitMathTest, SinglePaneShrinksByItsOwnDeficit) {
  const GamePaneFitInput panes[] = {Pane(/*content=*/480, /*viewport=*/860,
                                         /*width=*/380)};
  const GameFitResult fit = ComputeGameFit(panes, 1, /*current=*/1000, false);

  EXPECT_TRUE(Near(PaneCorrectionDip(panes[0]), -167.906976744186));
  EXPECT_EQ(fit.visible_panes, 1);
  EXPECT_EQ(fit.target_width_dip, 832);
  EXPECT_TRUE(fit.should_resize);
}

TEST(GameFitMathTest, SplitViewSumsBothPaneCorrections) {
  const GamePaneFitInput panes[] = {
      Pane(480, 800, 400),
      Pane(480, 900, 400),
  };
  const GameFitResult fit = ComputeGameFit(panes, 2, 1000, false);

  EXPECT_TRUE(Near(PaneCorrectionDip(panes[0]), -160.0));
  EXPECT_TRUE(Near(PaneCorrectionDip(panes[1]), -186.666666666667));
  EXPECT_TRUE(Near(fit.correction_dip, -346.666666666667));
  EXPECT_EQ(fit.visible_panes, 2);
  EXPECT_EQ(fit.target_width_dip, 653);
  EXPECT_TRUE(fit.should_resize);
}

TEST(GameFitMathTest, GrowthDeadZoneScalesWithVisiblePanes) {
  // 每栏只多出 10 DIP：单栏在 16 DIP 内，双栏在 32 DIP 内，都不该动窗口。
  const GamePaneFitInput single[] = {Pane(410, 400, 400)};
  const GameFitResult one = ComputeGameFit(single, 1, 1000, false);
  EXPECT_FALSE(one.should_resize);
  EXPECT_EQ(one.target_width_dip, 1010);

  const GamePaneFitInput split[] = {Pane(410, 400, 400), Pane(410, 400, 400)};
  const GameFitResult two = ComputeGameFit(split, 2, 1000, false);
  EXPECT_TRUE(Near(two.correction_dip, 20.0));
  EXPECT_FALSE(two.should_resize);

  // 手动适配不受死区限制。
  const GameFitResult forced = ComputeGameFit(single, 1, 1000, true);
  EXPECT_TRUE(forced.should_resize);
  EXPECT_EQ(forced.target_width_dip, 1010);
}

TEST(GameFitMathTest, ShrinkingIsNotSubjectToDeadZone) {
  // 缩小本来就是「裁掉多余空白」，死区只限制「往大长一点点」。
  const GamePaneFitInput panes[] = {Pane(390, 400, 400)};
  const GameFitResult fit = ComputeGameFit(panes, 1, 1000, false);
  EXPECT_TRUE(fit.should_resize);
  EXPECT_EQ(fit.target_width_dip, 990);
}

TEST(GameFitMathTest, TargetIsClampedToLegacyRange) {
  const GamePaneFitInput huge[] = {Pane(1200, 160, 800)};
  EXPECT_EQ(ComputeGameFit(huge, 1, 900, false).target_width_dip, 4096);

  const GamePaneFitInput tiny[] = {Pane(160, 1200, 1200)};
  EXPECT_EQ(ComputeGameFit(tiny, 1, 900, false).target_width_dip, 180);
}

TEST(GameFitMathTest, ZeroWidthPanesDoNotCountAsVisible) {
  const GamePaneFitInput panes[] = {Pane(480, 860, 380), Pane(480, 860, 0)};
  const GameFitResult fit = ComputeGameFit(panes, 2, 1000, false);
  EXPECT_EQ(fit.visible_panes, 1);
  EXPECT_TRUE(Near(fit.correction_dip, -167.906976744186));
}

TEST(GameFitMathTest, SplitWidthsApplyEachPaneDeficit) {
  int left = 0;
  int right = 0;
  ASSERT_TRUE(ComputeSplitWidths(400, 400, /*left_correction=*/-160.0,
                                 /*total_correction=*/-347.0, &left, &right));
  EXPECT_EQ(left, 240);
  EXPECT_EQ(right, 213);
  // 两栏目标合起来就是窗口宽度的增量。
  EXPECT_EQ(left + right, 800 - 347);
}

TEST(GameFitMathTest, SplitWidthsStillAdjustWhenCorrectionsCancelOut) {
  int left = 0;
  int right = 0;
  ASSERT_TRUE(ComputeSplitWidths(400, 400, /*left_correction=*/50.0,
                                 /*total_correction=*/0.0, &left, &right));
  EXPECT_EQ(left, 450);
  EXPECT_EQ(right, 350);
}

TEST(GameFitMathTest, SplitWidthsRejectMissingPane) {
  int left = 0;
  int right = 0;
  EXPECT_FALSE(ComputeSplitWidths(400, 0, 0.0, 0.0, &left, &right));
}

GameShrinkProbe Probe(int before, int after, double content) {
  GameShrinkProbe probe;
  probe.before_width_dip = before;
  probe.after_width_dip = after;
  probe.content_css_before = content;
  probe.pending = true;
  return probe;
}

TEST(GameShrinkProbeTest, UserLogRunawayIsFlagged) {
  // 用户日志原样：1448→641 照着画布 595 裁，裁完再量只剩 321。
  EXPECT_EQ(ClassifyShrink(Probe(1448, 641, 595.0), 641, 321.0),
            GameShrinkVerdict::kCanvasFollowsViewport);
  // 第二次缩小同一条链：641→367（画布 321），接着量又小一截。
  EXPECT_EQ(ClassifyShrink(Probe(641, 367, 321.0), 367, 180.0),
            GameShrinkVerdict::kCanvasFollowsViewport);
}

TEST(GameShrinkProbeTest, FixedCanvasCropConverges) {
  // 裁掉 807 DIP 的空白，画布纹丝不动：这是裁切该有的样子。
  EXPECT_EQ(ClassifyShrink(Probe(1448, 641, 595.0), 641, 595.0),
            GameShrinkVerdict::kConverged);
  // 重排带来的几 px 舍入不算跟着变窄。
  EXPECT_EQ(ClassifyShrink(Probe(1448, 641, 595.0), 641, 589.0),
            GameShrinkVerdict::kConverged);
}

TEST(GameShrinkProbeTest, SmallCropUsesTheEightPixelFloor) {
  // 只裁 10 DIP：比例阈值会算出 1 px，得靠 8 px 的舍入余量兜住。
  EXPECT_EQ(ClassifyShrink(Probe(1000, 990, 900.0), 990, 895.0),
            GameShrinkVerdict::kConverged);
  EXPECT_EQ(ClassifyShrink(Probe(1000, 990, 900.0), 990, 885.0),
            GameShrinkVerdict::kCanvasFollowsViewport);
}

TEST(GameShrinkProbeTest, MeasurementAtTheWrongWidthIsInconclusive) {
  // resize 还没落地（或被最小宽度顶回去），这次测量不能用来对账。
  EXPECT_EQ(ClassifyShrink(Probe(1448, 641, 595.0), 1448, 321.0),
            GameShrinkVerdict::kNothingPending);
  // 中间被用户拖动或侧栏预留改过宽度，同样作废。
  EXPECT_EQ(ClassifyShrink(Probe(1448, 641, 595.0), 900, 595.0),
            GameShrinkVerdict::kNothingPending);
}

TEST(GameShrinkProbeTest, NothingPendingOrNotAShrink) {
  GameShrinkProbe none;
  EXPECT_EQ(ClassifyShrink(none, 641, 321.0),
            GameShrinkVerdict::kNothingPending);
  // 记录本身是往大长的（不该发生，但别拿它当缩小来否决裁切）。
  EXPECT_EQ(ClassifyShrink(Probe(600, 800, 595.0), 800, 300.0),
            GameShrinkVerdict::kNothingPending);
}

}  // namespace
}  // namespace grancypher
