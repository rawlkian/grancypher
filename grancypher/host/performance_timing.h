// Copyright 2026 Grancypher. All rights reserved.

#ifndef GRANCYPHER_HOST_PERFORMANCE_TIMING_H_
#define GRANCYPHER_HOST_PERFORMANCE_TIMING_H_

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <utility>

#include "host_log.h"

namespace grancypher {

// Opt in through the existing runtime or debug log settings. Bucket in whole
// milliseconds to keep recording cheap even on the 4 ms CEF pump.
class PerformanceTiming {
 public:
  using Clock = std::chrono::steady_clock;

  explicit PerformanceTiming(const char* name) : name_(name) {}

  void Record(Clock::time_point start, Clock::time_point end) {
    const auto us =
        std::chrono::duration_cast<std::chrono::microseconds>(end - start).count();
    const auto ms = (us + 999) / 1000;
    ++buckets_[std::min<int64_t>(ms, buckets_.size() - 1)];
    ++count_;
    max_us_ = std::max<int64_t>(max_us_, us);
    over_16_ms_ += us > 16000;
    over_32_ms_ += us > 32000;
    if (report_start_ == Clock::time_point{}) report_start_ = start;
    if (end - report_start_ >= std::chrono::seconds(5)) {
      Report();
      report_start_ = end;
    }
  }

  void Report() {
    if (!count_) return;
    LogIfEnabled("perf", [&] {
      return std::string(name_) + " samples=" + std::to_string(count_) +
             " p95_ms=" + Percentile(95) + " p99_ms=" + Percentile(99) +
             " max_us=" + std::to_string(max_us_) +
             " over_16ms=" + std::to_string(over_16_ms_) +
             " over_32ms=" + std::to_string(over_32_ms_);
    });
    buckets_.fill(0);
    count_ = 0;
    max_us_ = 0;
    over_16_ms_ = 0;
    over_32_ms_ = 0;
  }

  template <class Callback>
  void Measure(Callback&& callback) {
    if (!HostLogEnabled()) {
      std::forward<Callback>(callback)();
      return;
    }
    const auto start = Clock::now();
    std::forward<Callback>(callback)();
    Record(start, Clock::now());
  }

 private:
  std::string Percentile(unsigned percentile) const {
    const auto target = (count_ * percentile + 99) / 100;
    uint64_t seen = 0;
    for (size_t index = 0; index + 1 < buckets_.size(); ++index) {
      seen += buckets_[index];
      if (seen >= target) return std::to_string(index);
    }
    return ">254";
  }

  const char* name_;
  Clock::time_point report_start_;
  std::array<uint64_t, 256> buckets_{};
  uint64_t count_ = 0;
  int64_t max_us_ = 0;
  uint64_t over_16_ms_ = 0;
  uint64_t over_32_ms_ = 0;
};

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_PERFORMANCE_TIMING_H_
