// Copyright 2026 Grancypher. All rights reserved.
//
// 树外编译垫片：testing/gtest/include/gtest/gtest.h。
//
// 为什么自己写而不是拉真 gtest：本机没有 Chromium 树，拉 gtest 要再走一遍
// 网络；更重要的是 core 的单测只用到 9 个宏，自己实现能把"断言失败时的
// 行为"完全暴露在眼前。
//
// 展开方式刻意与真 gtest 同构，因为**语法**必须一致，否则被测代码写得出
// 来的东西垫片吃不下：
//
//   EXPECT_TRUE(x) << msg;
//   -> switch (0) case 0: default:
//        if (AssertionResult(!(!(x)))) ;
//        else AssertHelper(NONFATAL, ...) = MessageStream() << msg;
//
// 这里 `<<` 的优先级高于 `=`，所以 msg 先拼进 MessageStream，再整体交给
// AssertHelper::operator= 去报告。ASSERT_* 只比 EXPECT_* 多一个 `return`
// 前缀——`operator=` 返回 void，所以 `return <void 表达式>;` 在 void 函数里
// 合法，这正是 gtest 让 ASSERT 能中止测试的手法。
//
// 与真 gtest 的差异：
//   * 不做 --gtest_filter / 参数化 / 死亡测试 / XML 输出 / 计时。
//   * EXPECT_EQ 会把两侧按值拷贝一份（真 gtest 用 const& 加延迟求值）。
//     测试里的比较对象都是小值类型，这个代价可以接受；但**不能**用来比较
//     不可拷贝的类型。
//   * 失败信息格式近似，不是逐字节一致。

#ifndef GC_SHIM_TESTING_GTEST_GTEST_H_
#define GC_SHIM_TESTING_GTEST_GTEST_H_

#include <cmath>
#include <cstdio>
#include <sstream>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace testing {

extern int g_failures;
extern int g_assertion_failures;
extern int g_tests_run;

void ReportFailure(const char* file, int line, const std::string& message);

// ---------------------------------------------------------------------------
// 值的可打印化
// ---------------------------------------------------------------------------

template <typename T>
std::string Describe(const T& value) {
  if constexpr (std::is_same_v<T, bool>) {
    return value ? "true" : "false";
  } else if constexpr (std::is_same_v<T, std::string>) {
    return value;
  } else if constexpr (std::is_same_v<T, std::string_view>) {
    return std::string(value);
  } else if constexpr (std::is_convertible_v<T, std::string>) {
    return std::string(value);
  } else if constexpr (std::is_arithmetic_v<T>) {
    std::ostringstream oss;
    oss << value;
    return oss.str();
  } else if constexpr (std::is_enum_v<T>) {
    return std::to_string(static_cast<long long>(value));
  } else {
    return "<unprintable>";
  }
}

// ---------------------------------------------------------------------------
// MessageStream：承接 `<< msg` 拼出来的附加说明
// ---------------------------------------------------------------------------

class MessageStream {
 public:
  MessageStream() = default;

  template <typename T>
  MessageStream& operator<<(const T& value) {
    text_ += Describe(value);
    return *this;
  }

  const std::string& text() const { return text_; }

 private:
  std::string text_;
};

// ---------------------------------------------------------------------------
// AssertionResult：只负责"真假"，不负责报告
// ---------------------------------------------------------------------------

class AssertionResult {
 public:
  explicit AssertionResult(bool success) : success_(success) {}
  explicit operator bool() const { return success_; }
  bool ok() const { return success_; }

 private:
  bool success_;
};

enum Severity { NONFATAL, FATAL };

// ---------------------------------------------------------------------------
// AssertHelper：真正报告的地方
//
// operator= 返回 void —— 这是 ASSERT_* 能写成 `return AssertHelper(...) = ...`
// 的前提。
// ---------------------------------------------------------------------------

class AssertHelper {
 public:
  AssertHelper(Severity severity,
               const char* file,
               int line,
               std::string message)
      : severity_(severity),
        file_(file),
        line_(line),
        message_(std::move(message)) {}

  void operator=(const MessageStream& extra) const {
    std::string full = message_;
    if (!extra.text().empty()) {
      full += "  [" + extra.text() + "]";
    }
    ReportFailure(file_, line_, full);
    if (severity_ == FATAL) {
      ++g_fatal_failures;
    }
  }

  static int g_fatal_failures;

 private:
  Severity severity_;
  const char* file_;
  int line_;
  std::string message_;
};

// ---------------------------------------------------------------------------
// 相等比较：把两侧按值抓下来，避免 `const auto&` 绑到临时量后悬垂
// ---------------------------------------------------------------------------

template <typename A, typename B>
struct EqCheck {
  A lhs;
  B rhs;

  bool ok() const { return lhs == rhs; }

  std::string message(const char* a_text, const char* b_text) const {
    return std::string("EXPECT_EQ(") + a_text + ", " + b_text +
           ") failed: lhs=" + Describe(lhs) + " rhs=" + Describe(rhs);
  }
};

template <typename A, typename B>
EqCheck<A, B> MakeEqCheck(A lhs, B rhs) {
  return EqCheck<A, B>{std::move(lhs), std::move(rhs)};
}

template <typename A, typename B>
struct NeCheck {
  A lhs;
  B rhs;

  bool ok() const { return !(lhs == rhs); }

  std::string message(const char* a_text, const char* b_text) const {
    return std::string("EXPECT_NE(") + a_text + ", " + b_text +
           ") failed: both=" + Describe(lhs);
  }
};

template <typename A, typename B>
NeCheck<A, B> MakeNeCheck(A lhs, B rhs) {
  return NeCheck<A, B>{std::move(lhs), std::move(rhs)};
}

template <typename A, typename B>
struct LeCheck {
  A lhs;
  B rhs;

  bool ok() const { return lhs <= rhs; }

  std::string message(const char* a_text, const char* b_text) const {
    return std::string("EXPECT_LE(") + a_text + ", " + b_text +
           ") failed: lhs=" + Describe(lhs) + " rhs=" + Describe(rhs);
  }
};

template <typename A, typename B>
LeCheck<A, B> MakeLeCheck(A lhs, B rhs) {
  return LeCheck<A, B>{std::move(lhs), std::move(rhs)};
}

struct DoubleCheck {
  double lhs;
  double rhs;

  bool ok() const { return std::fabs(lhs - rhs) <= 1e-12; }

  std::string message(const char* a_text, const char* b_text) const {
    return std::string("EXPECT_DOUBLE_EQ(") + a_text + ", " + b_text +
           ") failed: lhs=" + Describe(lhs) + " rhs=" + Describe(rhs);
  }
};

// ---------------------------------------------------------------------------
// Test / 注册表
// ---------------------------------------------------------------------------

class Test {
 public:
  virtual ~Test() = default;
  virtual void SetUp() {}
  virtual void TearDown() {}
};

using TestBodyFn = void (*)();

struct TestInfo {
  const char* suite;
  const char* name;
  TestBodyFn body;
};

std::vector<TestInfo>& Registry();

struct Registrar {
  Registrar(const char* suite, const char* name, TestBodyFn body) {
    Registry().push_back(TestInfo{suite, name, body});
  }
};

int RunAllTests();

}  // namespace testing

// ---------------------------------------------------------------------------
// 宏
// ---------------------------------------------------------------------------

#define GC_TEST_CONCAT_INNER(a, b) a##b
#define GC_TEST_CONCAT(a, b) GC_TEST_CONCAT_INNER(a, b)

// 让 `if (...) ASSERT_XXX(...)` 不会把 else 抢走（与 gtest 同一手法）。
#define GC_AMBIGUOUS_ELSE_BLOCKER switch (0) case 0: default:

// ---------------------------------------------------------------------------
// TEST
// ---------------------------------------------------------------------------

#define TEST(suite, name)                                                  \
  static void GC_TEST_CONCAT(gc_test_, GC_TEST_CONCAT(suite, name))();     \
  static ::testing::Registrar GC_TEST_CONCAT(                              \
      gc_reg_, GC_TEST_CONCAT(suite, name))(                               \
      #suite, #name,                                                       \
      &GC_TEST_CONCAT(gc_test_, GC_TEST_CONCAT(suite, name)));             \
  static void GC_TEST_CONCAT(gc_test_, GC_TEST_CONCAT(suite, name))()

// ---------------------------------------------------------------------------
// TEST_F
//
// 派生类里加两个 public 转发函数，因为 fixture 的 SetUp/TearDown 通常是
// protected，外部的 runner 调不到。
// ---------------------------------------------------------------------------

#define TEST_F(fixture, name)                                              \
  class GC_TEST_CONCAT(gc_fix_, GC_TEST_CONCAT(fixture, name))             \
      : public fixture {                                                   \
   public:                                                                 \
    void TestBody();                                                       \
    void GcRunSetUp() { this->SetUp(); }                                   \
    void GcRunTearDown() { this->TearDown(); }                             \
  };                                                                       \
  static void GC_TEST_CONCAT(gc_run_, GC_TEST_CONCAT(fixture, name))();    \
  static ::testing::Registrar GC_TEST_CONCAT(                              \
      gc_reg_, GC_TEST_CONCAT(fixture, name))(                             \
      #fixture, #name,                                                     \
      &GC_TEST_CONCAT(gc_run_, GC_TEST_CONCAT(fixture, name)));            \
  static void GC_TEST_CONCAT(gc_run_, GC_TEST_CONCAT(fixture, name))() {   \
    GC_TEST_CONCAT(gc_fix_, GC_TEST_CONCAT(fixture, name)) gc_instance;    \
    gc_instance.GcRunSetUp();                                              \
    gc_instance.TestBody();                                                \
    gc_instance.GcRunTearDown();                                           \
  }                                                                        \
  void GC_TEST_CONCAT(gc_fix_,                                             \
                      GC_TEST_CONCAT(fixture, name))::TestBody()

// ---------------------------------------------------------------------------
// 布尔断言
// ---------------------------------------------------------------------------

#define EXPECT_TRUE(condition)                                             \
  GC_AMBIGUOUS_ELSE_BLOCKER                                                \
  if (::testing::AssertionResult gc_ar_{static_cast<bool>(condition)};     \
      gc_ar_.ok())                                                         \
    ;                                                                      \
  else                                                                     \
    ::testing::AssertHelper(::testing::NONFATAL, __FILE__, __LINE__,       \
                            "EXPECT_TRUE(" #condition ") failed") =        \
        ::testing::MessageStream()

#define EXPECT_FALSE(condition)                                            \
  GC_AMBIGUOUS_ELSE_BLOCKER                                                \
  if (::testing::AssertionResult gc_ar_{!static_cast<bool>(condition)};    \
      gc_ar_.ok())                                                         \
    ;                                                                      \
  else                                                                     \
    ::testing::AssertHelper(::testing::NONFATAL, __FILE__, __LINE__,       \
                            "EXPECT_FALSE(" #condition ") failed") =       \
        ::testing::MessageStream()

#define ASSERT_TRUE(condition)                                             \
  GC_AMBIGUOUS_ELSE_BLOCKER                                                \
  if (::testing::AssertionResult gc_ar_{static_cast<bool>(condition)};     \
      gc_ar_.ok())                                                         \
    ;                                                                      \
  else                                                                     \
    return ::testing::AssertHelper(::testing::FATAL, __FILE__, __LINE__,   \
                                   "ASSERT_TRUE(" #condition              \
                                   ") failed") =                           \
        ::testing::MessageStream()

#define ASSERT_FALSE(condition)                                            \
  GC_AMBIGUOUS_ELSE_BLOCKER                                                \
  if (::testing::AssertionResult gc_ar_{!static_cast<bool>(condition)};    \
      gc_ar_.ok())                                                         \
    ;                                                                      \
  else                                                                     \
    return ::testing::AssertHelper(::testing::FATAL, __FILE__, __LINE__,   \
                                   "ASSERT_FALSE(" #condition             \
                                   ") failed") =                           \
        ::testing::MessageStream()

// ---------------------------------------------------------------------------
// 相等断言
// ---------------------------------------------------------------------------

#define EXPECT_EQ(a, b)                                                    \
  GC_AMBIGUOUS_ELSE_BLOCKER                                                \
  if (const auto gc_eq_ = ::testing::MakeEqCheck((a), (b)); gc_eq_.ok())   \
    ;                                                                      \
  else                                                                     \
    ::testing::AssertHelper(::testing::NONFATAL, __FILE__, __LINE__,       \
                            gc_eq_.message(#a, #b)) =                      \
        ::testing::MessageStream()

#define ASSERT_EQ(a, b)                                                    \
  GC_AMBIGUOUS_ELSE_BLOCKER                                                \
  if (const auto gc_eq_ = ::testing::MakeEqCheck((a), (b)); gc_eq_.ok())   \
    ;                                                                      \
  else                                                                     \
    return ::testing::AssertHelper(::testing::FATAL, __FILE__, __LINE__,   \
                                   gc_eq_.message(#a, #b)) =               \
        ::testing::MessageStream()

#define EXPECT_NE(a, b)                                                    \
  GC_AMBIGUOUS_ELSE_BLOCKER                                                \
  if (const auto gc_ne_ = ::testing::MakeNeCheck((a), (b)); gc_ne_.ok())   \
    ;                                                                      \
  else                                                                     \
    ::testing::AssertHelper(::testing::NONFATAL, __FILE__, __LINE__,       \
                            gc_ne_.message(#a, #b)) =                      \
        ::testing::MessageStream()

#define ASSERT_NE(a, b)                                                    \
  GC_AMBIGUOUS_ELSE_BLOCKER                                                \
  if (const auto gc_ne_ = ::testing::MakeNeCheck((a), (b)); gc_ne_.ok())   \
    ;                                                                      \
  else                                                                     \
    return ::testing::AssertHelper(::testing::FATAL, __FILE__, __LINE__,   \
                                   gc_ne_.message(#a, #b)) =               \
        ::testing::MessageStream()

#define EXPECT_LE(a, b)                                                    \
  GC_AMBIGUOUS_ELSE_BLOCKER                                                \
  if (const auto gc_le_ = ::testing::MakeLeCheck((a), (b)); gc_le_.ok())   \
    ;                                                                      \
  else                                                                     \
    ::testing::AssertHelper(::testing::NONFATAL, __FILE__, __LINE__,       \
                            gc_le_.message(#a, #b)) =                      \
        ::testing::MessageStream()

#define ASSERT_LE(a, b)                                                    \
  GC_AMBIGUOUS_ELSE_BLOCKER                                                \
  if (const auto gc_le_ = ::testing::MakeLeCheck((a), (b)); gc_le_.ok())   \
    ;                                                                      \
  else                                                                     \
    return ::testing::AssertHelper(::testing::FATAL, __FILE__, __LINE__,   \
                                   gc_le_.message(#a, #b)) =               \
        ::testing::MessageStream()

#define EXPECT_DOUBLE_EQ(a, b)                                             \
  GC_AMBIGUOUS_ELSE_BLOCKER                                                \
  if (const ::testing::DoubleCheck gc_dq_{static_cast<double>(a),          \
                                          static_cast<double>(b)};         \
      gc_dq_.ok())                                                         \
    ;                                                                      \
  else                                                                     \
    ::testing::AssertHelper(::testing::NONFATAL, __FILE__, __LINE__,       \
                            gc_dq_.message(#a, #b)) =                      \
        ::testing::MessageStream()

#define EXPECT_STREQ(a, b)                                                 \
  EXPECT_EQ(std::string(a), std::string(b))

#define RUN_ALL_TESTS() ::testing::RunAllTests()

#endif  // GC_SHIM_TESTING_GTEST_GTEST_H_
