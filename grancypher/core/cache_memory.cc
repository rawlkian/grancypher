// Copyright 2026 Grancypher. All rights reserved.

#include "grancypher/core/cache_memory.h"

#include <algorithm>
#include <utility>

namespace grancypher {
namespace {

int64_t LimitFromMiB(int limit_mib) {
  if (limit_mib != 32 && limit_mib != 64 && limit_mib != 128) {
    limit_mib = 64;
  }
  return static_cast<int64_t>(limit_mib) * 1024 * 1024;
}

}  // namespace

void ResourceMemoryCache::Configure(bool enabled, int limit_mib) {
  std::lock_guard<std::mutex> lock(gate_);
  const int64_t limit = LimitFromMiB(limit_mib);
  if (enabled_ == enabled && limit_ == limit) {
    return;
  }
  enabled_ = enabled;
  limit_ = limit;
  ++epoch_;
  ClearEntriesLocked();
}

bool ResourceMemoryCache::enabled() const {
  std::lock_guard<std::mutex> lock(gate_);
  return enabled_;
}

std::optional<int64_t> ResourceMemoryCache::AdmissionEpoch(
    int64_t length) const {
  std::lock_guard<std::mutex> lock(gate_);
  if (!enabled_ || length <= 0 || length > kMaximumItemBytes) {
    return std::nullopt;
  }
  return epoch_;
}

std::shared_ptr<const std::string> ResourceMemoryCache::Get(
    const std::string& key,
    const std::string& sha,
    bool count_hit) {
  std::lock_guard<std::mutex> lock(gate_);
  if (!enabled_) {
    return nullptr;
  }
  const auto found = entries_.find(key);
  if (found == entries_.end()) {
    return nullptr;
  }
  Entry& entry = found->second;
  if (entry.sha != sha) {
    RemoveLocked(key);
    return nullptr;
  }
  if (entry.protected_segment) {
    protected_.splice(protected_.begin(), protected_, entry.node);
  } else {
    protected_.splice(protected_.begin(), probation_, entry.node);
    entry.protected_segment = true;
    protected_bytes_ += static_cast<int64_t>(entry.bytes->size());
  }
  DemoteProtectedLocked();
  if (count_hit) {
    ++hits_;
  }
  return entry.bytes;
}

bool ResourceMemoryCache::Contains(const std::string& key,
                                   const std::string& sha) const {
  std::lock_guard<std::mutex> lock(gate_);
  if (!enabled_) {
    return false;
  }
  const auto found = entries_.find(key);
  return found != entries_.end() && found->second.sha == sha;
}

void ResourceMemoryCache::Add(const std::string& key,
                              const std::string& sha,
                              std::shared_ptr<const std::string> bytes,
                              int64_t epoch) {
  std::lock_guard<std::mutex> lock(gate_);
  if (!enabled_ || epoch != epoch_ || !bytes || bytes->empty() ||
      static_cast<int64_t>(bytes->size()) > kMaximumItemBytes) {
    return;
  }
  RemoveLocked(key);
  const int64_t size = static_cast<int64_t>(bytes->size());
  while (bytes_ + size > limit_) {
    std::string victim;
    if (!probation_.empty()) {
      victim = probation_.back();
    } else if (!protected_.empty()) {
      victim = protected_.back();
    } else {
      break;
    }
    RemoveLocked(victim);
  }
  probation_.push_front(key);
  Entry entry;
  entry.bytes = std::move(bytes);
  entry.sha = sha;
  entry.node = probation_.begin();
  entry.protected_segment = false;
  entries_.emplace(key, std::move(entry));
  bytes_ += size;
}

void ResourceMemoryCache::Remove(const std::string& key) {
  std::lock_guard<std::mutex> lock(gate_);
  RemoveLocked(key);
}

void ResourceMemoryCache::Clear() {
  std::lock_guard<std::mutex> lock(gate_);
  ++epoch_;
  ClearEntriesLocked();
}

MemoryCacheStatistics ResourceMemoryCache::GetStatistics() const {
  std::lock_guard<std::mutex> lock(gate_);
  MemoryCacheStatistics stats;
  stats.enabled = enabled_;
  stats.bytes = bytes_;
  stats.limit_bytes = limit_;
  stats.entries = static_cast<int>(entries_.size());
  stats.hits = hits_;
  return stats;
}

void ResourceMemoryCache::RemoveLocked(const std::string& key) {
  const auto found = entries_.find(key);
  if (found == entries_.end()) {
    return;
  }
  Entry& entry = found->second;
  const int64_t size = static_cast<int64_t>(entry.bytes->size());
  if (entry.protected_segment) {
    protected_.erase(entry.node);
    protected_bytes_ -= size;
  } else {
    probation_.erase(entry.node);
  }
  bytes_ -= size;
  entries_.erase(found);
}

void ResourceMemoryCache::ClearEntriesLocked() {
  entries_.clear();
  probation_.clear();
  protected_.clear();
  bytes_ = 0;
  protected_bytes_ = 0;
}

void ResourceMemoryCache::DemoteProtectedLocked() {
  while (protected_bytes_ > limit_ * 3 / 4 && !protected_.empty()) {
    const std::string key = protected_.back();
    protected_.pop_back();
    const auto found = entries_.find(key);
    if (found == entries_.end()) {
      continue;
    }
    Entry& entry = found->second;
    entry.protected_segment = false;
    protected_bytes_ -= static_cast<int64_t>(entry.bytes->size());
    probation_.push_front(key);
    entry.node = probation_.begin();
  }
}

}  // namespace grancypher
