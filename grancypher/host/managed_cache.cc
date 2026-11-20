// Copyright 2026 Grancypher. All rights reserved.

#include "grancypher/host/managed_cache.h"

#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/values.h"

#include "include/cef_urlrequest.h"

#include "grancypher/core/cache_content.h"
#include "grancypher/core/cache_dependency.h"
#include "grancypher/core/cache_memory.h"
#include "grancypher/core/cache_policy.h"
#include "grancypher/core/cache_range.h"
#include "grancypher/core/cache_versions.h"
#include "grancypher/host/host_log.h"
#include "grancypher/host/performance_timing.h"

namespace grancypher {
namespace {

namespace fs = std::filesystem;

constexpr char kManagedDirectory[] = "ManagedResources";
constexpr char kGenerationFile[] = ".cache-generation";
constexpr char kWriteLockFile[] = ".cache-write.lock";
constexpr char kStatsFile[] = "cache-host-stats.json";
constexpr char kPagesFile[] = "cache-host-pages.json";
constexpr int64_t kSevenDaysMs = 7LL * 24 * 60 * 60 * 1000;
constexpr int64_t kPrefetchBudgetBytes = 4LL * 1024 * 1024;
// 采集器收尾之后，最多再等多久请求结束信号。等不到就作废这条采集：待决期间
// 整份正文还压在内存里，不能让它悬着。
constexpr int64_t kPendingCaptureTimeoutMs = 20LL * 1000;
// 页面感知的槽位总数。每个外壳窗口占两格（主 / 副窗格），和 cef_host
// 的 kMaxShellWindows = 16 对应；槽位号 = 窗口槽 * 2 + 窗格。
constexpr int kPaneSlots = 32;

int64_t NowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

int64_t FileTimeToMs(const FILETIME& time) {
  ULARGE_INTEGER value;
  value.LowPart = time.dwLowDateTime;
  value.HighPart = time.dwHighDateTime;
  // 100 ns since 1601-01-01 → ms since 1970-01-01.
  return static_cast<int64_t>(value.QuadPart / 10000ULL) - 11644473600000LL;
}

int64_t FileLastWriteMs(const fs::path& path) {
  WIN32_FILE_ATTRIBUTE_DATA data = {};
  if (!::GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) {
    return 0;
  }
  return FileTimeToMs(data.ftLastWriteTime);
}

bool IsReparsePoint(const fs::path& path) {
  const DWORD attributes = ::GetFileAttributesW(path.c_str());
  return attributes != INVALID_FILE_ATTRIBUTES &&
         (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
}

std::wstring LowerWide(std::wstring text) {
  for (wchar_t& c : text) {
    c = static_cast<wchar_t>(std::towlower(c));
  }
  return text;
}

bool PathEquals(const fs::path& left, const fs::path& right) {
  return LowerWide(left.wstring()) == LowerWide(right.wstring());
}

bool IsHexKey(const std::string& key) {
  if (key.size() != 64) {
    return false;
  }
  for (char c : key) {
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
      return false;
    }
  }
  return true;
}

// sidecar 里读回来的正文摘要。旧版 C# 用 Convert.ToHexString()，是大写的；
// 新写的用 IsHexKey 那套小写。摘要只用来和落盘正文重新算的 sha 比对，而所有
// 比对都走 EqualsNoCase，所以这里必须大小写都认——否则旧缓存一被命中就被当成
// 无效条目删掉（旧版「同一份缓存目录直接复用」的约定也就没了）。
bool IsHexDigest(const std::string& digest) {
  if (digest.size() != 64) {
    return false;
  }
  for (char c : digest) {
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
          (c >= 'A' && c <= 'F'))) {
      return false;
    }
  }
  return true;
}

std::string Sha256Hex(const void* data, size_t size) {
  BCRYPT_ALG_HANDLE algorithm = nullptr;
  if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr,
                                  0) != 0) {
    return std::string();
  }
  DWORD object_size = 0;
  DWORD hash_size = 0;
  DWORD written = 0;
  if (BCryptGetProperty(algorithm, BCRYPT_OBJECT_LENGTH,
                        reinterpret_cast<PUCHAR>(&object_size),
                        sizeof(object_size), &written, 0) != 0 ||
      BCryptGetProperty(algorithm, BCRYPT_HASH_LENGTH,
                        reinterpret_cast<PUCHAR>(&hash_size),
                        sizeof(hash_size), &written, 0) != 0) {
    BCryptCloseAlgorithmProvider(algorithm, 0);
    return std::string();
  }
  std::vector<uint8_t> object(object_size);
  BCRYPT_HASH_HANDLE hash = nullptr;
  std::string result;
  if (BCryptCreateHash(algorithm, &hash, object.data(), object_size, nullptr,
                       0, 0) == 0) {
    const auto* bytes = static_cast<const uint8_t*>(data);
    if (size == 0 || BCryptHashData(hash, const_cast<PUCHAR>(bytes),
                                    static_cast<ULONG>(size), 0) == 0) {
      std::vector<uint8_t> digest(hash_size);
      if (BCryptFinishHash(hash, digest.data(), hash_size, 0) == 0) {
        static constexpr char kHex[] = "0123456789abcdef";
        result.reserve(hash_size * 2);
        for (uint8_t byte : digest) {
          result.push_back(kHex[byte >> 4]);
          result.push_back(kHex[byte & 0x0F]);
        }
      }
    }
    BCryptDestroyHash(hash);
  }
  BCryptCloseAlgorithmProvider(algorithm, 0);
  return result;
}

std::string Sha256Hex(const std::string& bytes) {
  return Sha256Hex(bytes.data(), bytes.size());
}

std::string CacheKey(const std::string& url) {
  return Sha256Hex(url.data(), url.size());
}

std::string LowerAscii(std::string text) {
  for (char& c : text) {
    if (c >= 'A' && c <= 'Z') {
      c = static_cast<char>(c - 'A' + 'a');
    }
  }
  return text;
}

bool EqualsNoCase(const std::string& a, const std::string& b) {
  return a.size() == b.size() && LowerAscii(a) == LowerAscii(b);
}

bool IsMediaUrl(const std::string& url) {
  const std::string category = DescribeCacheResource(url).category;
  return category == "audio" || category == "video";
}

std::string RandomHex(int bytes) {
  std::vector<uint8_t> data(static_cast<size_t>(bytes));
  if (BCryptGenRandom(nullptr, data.data(), static_cast<ULONG>(data.size()),
                      BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
    std::random_device device;
    std::mt19937_64 generator((static_cast<uint64_t>(device()) << 32) ^
                              device());
    for (uint8_t& byte : data) {
      byte = static_cast<uint8_t>(generator() & 0xFF);
    }
  }
  static constexpr char kHex[] = "0123456789abcdef";
  std::string text;
  text.reserve(data.size() * 2);
  for (uint8_t byte : data) {
    text.push_back(kHex[byte >> 4]);
    text.push_back(kHex[byte & 0x0F]);
  }
  return text;
}

bool ReadWholeFile(const fs::path& path, std::string* out) {
  std::ifstream input(path, std::ios::binary);
  if (!input) {
    return false;
  }
  input.seekg(0, std::ios::end);
  const std::streamoff size = input.tellg();
  if (size < 0) {
    return false;
  }
  input.seekg(0, std::ios::beg);
  out->resize(static_cast<size_t>(size));
  if (size > 0) {
    input.read(out->data(), size);
  }
  return input.good() || input.eof();
}

bool WriteWholeFileAtomic(const fs::path& path, const void* data, size_t size,
                          bool overwrite) {
  std::error_code ec;
  fs::create_directories(path.parent_path(), ec);
  if (ec) {
    return false;
  }
  fs::path temporary = path;
  temporary += L"." + std::to_wstring(::GetCurrentProcessId()) + L"." +
               std::to_wstring(NowMs()) + L".tmp";
  {
    std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
    if (!output) {
      return false;
    }
    if (size > 0) {
      output.write(static_cast<const char*>(data),
                   static_cast<std::streamsize>(size));
    }
    output.flush();
    if (!output.good()) {
      output.close();
      fs::remove(temporary, ec);
      return false;
    }
  }
  DWORD flags = MOVEFILE_WRITE_THROUGH;
  if (overwrite) {
    flags |= MOVEFILE_REPLACE_EXISTING;
  }
  if (!::MoveFileExW(temporary.c_str(), path.c_str(), flags)) {
    fs::remove(temporary, ec);
    return false;
  }
  return true;
}

bool WriteTextFile(const fs::path& path, const std::string& text) {
  return WriteWholeFileAtomic(path, text.data(), text.size(), true);
}

bool ReadAt(HANDLE file, int64_t offset, void* out, size_t size,
            size_t* read_out) {
  LARGE_INTEGER position;
  position.QuadPart = offset;
  if (!::SetFilePointerEx(file, position, nullptr, FILE_BEGIN)) {
    return false;
  }
  size_t done = 0;
  while (done < size) {
    const DWORD want = static_cast<DWORD>(
        std::min<size_t>(size - done, 1024 * 1024));
    DWORD got = 0;
    if (!::ReadFile(file, static_cast<char*>(out) + done, want, &got, nullptr)) {
      return false;
    }
    if (got == 0) {
      break;
    }
    done += got;
  }
  if (read_out != nullptr) {
    *read_out = done;
  }
  return true;
}

void TouchFileTime(HANDLE file) {
  SYSTEMTIME now = {};
  ::GetSystemTime(&now);
  FILETIME stamp = {};
  if (::SystemTimeToFileTime(&now, &stamp)) {
    ::SetFileTime(file, nullptr, nullptr, &stamp);
  }
}

// ---------------------------------------------------------------------------
// sidecar 元数据
// ---------------------------------------------------------------------------

struct CacheMetadata {
  std::string url;
  std::string content_type;
  std::string allow_origin;
  std::string expose_headers;
  std::string sha256;
  std::string stored_at;
  int64_t length = 0;
};

bool ReadMetadata(const fs::path& path, CacheMetadata* metadata) {
  std::string text;
  if (!ReadWholeFile(path, &text)) {
    return false;
  }
  const auto value = base::JSONReader::Read(text, base::JSON_PARSE_RFC);
  if (!value || !value->is_dict()) {
    return false;
  }
  const base::Value::Dict& dict = value->GetDict();
  const std::string* url = dict.FindString("Url");
  const std::string* content_type = dict.FindString("ContentType");
  const std::string* sha = dict.FindString("Sha256");
  const std::string* stored = dict.FindString("StoredAt");
  const std::optional<int> length = dict.FindInt("Length");
  if (url == nullptr || content_type == nullptr || sha == nullptr ||
      stored == nullptr || !length || *length <= 0 ||
      sha->size() != 64) {
    return false;
  }
  metadata->url = *url;
  metadata->content_type = *content_type;
  const std::string* allow = dict.FindString("AllowOrigin");
  const std::string* expose = dict.FindString("ExposeHeaders");
  metadata->allow_origin = allow ? *allow : std::string();
  metadata->expose_headers = expose ? *expose : std::string();
  metadata->sha256 = LowerAscii(*sha);
  metadata->stored_at = *stored;
  metadata->length = *length;
  return true;
}

bool WriteMetadata(const fs::path& path, const CacheMetadata& metadata) {
  base::Value::Dict dict;
  dict.Set("Url", metadata.url);
  dict.Set("ContentType", metadata.content_type);
  dict.Set("AllowOrigin", metadata.allow_origin);
  dict.Set("ExposeHeaders", metadata.expose_headers);
  dict.Set("Length", static_cast<int>(metadata.length));
  dict.Set("Sha256", metadata.sha256);
  dict.Set("StoredAt", metadata.stored_at);
  std::string text;
  if (!base::JSONWriter::Write(dict, &text)) {
    return false;
  }
  return WriteTextFile(path, text);
}

std::string IsoNow() {
  SYSTEMTIME utc = {};
  ::GetSystemTime(&utc);
  char buffer[40] = {};
  ::snprintf(buffer, sizeof(buffer), "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ",
             static_cast<int>(utc.wYear), static_cast<int>(utc.wMonth),
             static_cast<int>(utc.wDay), static_cast<int>(utc.wHour),
             static_cast<int>(utc.wMinute), static_cast<int>(utc.wSecond),
             static_cast<int>(utc.wMilliseconds));
  return buffer;
}

int64_t ReadNumber(const base::Value::Dict& dict, const char* key) {
  if (const std::optional<int> integer = dict.FindInt(key)) {
    return *integer;
  }
  if (const std::optional<double> real = dict.FindDouble(key)) {
    return static_cast<int64_t>(*real);
  }
  return 0;
}

bool ParseInt64(const std::string& text, int64_t* value) {
  if (text.empty()) {
    return false;
  }
  size_t index = 0;
  bool negative = false;
  if (text[0] == '-') {
    negative = true;
    index = 1;
  }
  if (index >= text.size()) {
    return false;
  }
  int64_t parsed = 0;
  for (; index < text.size(); ++index) {
    const char c = text[index];
    if (c < '0' || c > '9') {
      return false;
    }
    const int digit = c - '0';
    if (parsed > (INT64_MAX - digit) / 10) {
      return false;
    }
    parsed = parsed * 10 + digit;
  }
  *value = negative ? -parsed : parsed;
  return true;
}

bool HasHeaderValue(const CefResponse::HeaderMap& headers,
                    const char* name,
                    std::string* value) {
  for (const auto& item : headers) {
    if (EqualsNoCase(item.first.ToString(), name)) {
      if (value != nullptr) {
        *value = item.second.ToString();
      }
      return !item.second.empty();
    }
  }
  if (value != nullptr) {
    value->clear();
  }
  return false;
}

std::string RequestHeader(CefRefPtr<CefRequest> request, const char* name) {
  CefRequest::HeaderMap headers;
  request->GetHeaderMap(headers);
  std::string value;
  HasHeaderValue(headers, name, &value);
  return value;
}

std::string ResponseHeader(CefRefPtr<CefResponse> response,
                           const char* name) {
  CefResponse::HeaderMap headers;
  response->GetHeaderMap(headers);
  std::string value;
  HasHeaderValue(headers, name, &value);
  return value;
}

int64_t ResponseContentLength(const CefResponse::HeaderMap& headers) {
  std::string value;
  if (!HasHeaderValue(headers, "Content-Length", &value)) {
    return -1;
  }
  int64_t length = 0;
  return ParseInt64(value, &length) && length >= 0 ? length : -1;
}

bool HasConditionalHeaders(const CefRequest::HeaderMap& headers) {
  static constexpr const char* kNames[] = {
      "If-Range", "If-Match", "If-None-Match", "If-Modified-Since",
      "If-Unmodified-Since"};
  for (const char* name : kNames) {
    std::string value;
    if (HasHeaderValue(headers, name, &value) && !value.empty()) {
      return true;
    }
  }
  return false;
}

bool HeaderRequestsNoStore(const CefResponse::HeaderMap& headers) {
  std::string value;
  if (!HasHeaderValue(headers, "Cache-Control", &value)) {
    return false;
  }
  const std::string lower = LowerAscii(value);
  return lower.find("no-store") != std::string::npos ||
         lower.find("private") != std::string::npos;
}

bool RequestIsEligible(CefRefPtr<CefRequest> request,
                       bool allow_range,
                       std::string* url) {
  if (!request) {
    return false;
  }
  if (!EqualsNoCase(request->GetMethod().ToString(), "GET")) {
    return false;
  }
  const std::string address = request->GetURL().ToString();
  if (address.empty() || address.size() > 2048 ||
      !IsCacheableResourceUrl(address)) {
    return false;
  }
  CefRequest::HeaderMap headers;
  request->GetHeaderMap(headers);
  if (!allow_range) {
    std::string range;
    if (HasHeaderValue(headers, "Range", &range) && !range.empty()) {
      return false;
    }
  }
  for (const char* sensitive : {"Authorization", "Cookie"}) {
    std::string value;
    if (HasHeaderValue(headers, sensitive, &value) && !value.empty()) {
      return false;
    }
  }
  if (HasConditionalHeaders(headers)) {
    return false;
  }
  if (url != nullptr) {
    *url = address;
  }
  return true;
}

// ---------------------------------------------------------------------------
// 页面学习模型
// ---------------------------------------------------------------------------

struct PageResource {
  std::string url;
  std::string sha256;
  int64_t length = 0;
  int64_t last_seen_ms = 0;
};

struct PageTransition {
  int seen = 0;
  int64_t last_seen_ms = 0;
};

struct PageModel {
  std::map<std::string, std::map<std::string, PageResource>> resources;
  std::map<std::string, PageTransition> transitions;  // "from\x1fto"
  bool dirty = false;
};

std::string TransitionKey(const std::string& from, const std::string& to) {
  return from + "\x1f" + to;
}

bool SplitTransitionKey(const std::string& key,
                        std::string* from,
                        std::string* to) {
  const size_t separator = key.find('\x1f');
  if (separator == std::string::npos) {
    return false;
  }
  *from = key.substr(0, separator);
  *to = key.substr(separator + 1);
  return true;
}

// ---------------------------------------------------------------------------
// 数据载体
// ---------------------------------------------------------------------------

struct HitData {
  std::string url;
  std::string key;
  std::string content_type;
  std::string allow_origin;
  std::string expose_headers;
  std::string sha256;
  int64_t total_length = 0;
  CacheByteRange range;
  std::shared_ptr<const std::string> memory;
  HANDLE body = INVALID_HANDLE_VALUE;
};

// 跨实例下载租约：HANDLE 随 shared_ptr 一起释放。
struct LeaseHandle {
  HANDLE handle = INVALID_HANDLE_VALUE;
  ~LeaseHandle() {
    if (handle != INVALID_HANDLE_VALUE) {
      ::CloseHandle(handle);
    }
  }
};

struct DownloadJob {
  enum class Kind { kMedia, kPrefetch, kDependency };
  std::string url;
  std::string key;
  Kind kind = Kind::kMedia;
  int64_t expected_length = 0;  // 0 = unknown
  std::string expected_sha;
  uint64_t generation = 0;
  std::string shared_generation;
  uint64_t session_epoch = 0;
  int64_t page_epoch = 0;
};

struct CommitRequest {
  std::string url;
  std::string key;
  std::string content_type;
  std::string allow_origin;
  std::string expose_headers;
  std::string sha256;
  std::string page;
  std::vector<uint8_t> body;
  uint64_t generation = 0;
  std::string shared_generation;
  uint64_t session_epoch = 0;
  bool overwrite = false;
  bool from_download = false;
  bool prefetch = false;
  bool dependency = false;
  std::shared_ptr<LeaseHandle> lease;
};

// 一次抓取的可变状态。CEF 在 IO 线程回调 Filter() 往 body 里追加，正文又是在
// 后台回写线程取走的，所以 body 和下面几个标志必须一起上锁。没有锁的时候，
// 进战斗那种一口气拉几十个资源的量会让 insert 和取走撞在同一个 vector 上，
// 现场就是回写线程 free 时的堆损坏，或者 IO 线程 insert 时的写访问违例。
// 其余字段在 BeginCapture 发布给两个线程之前就写完，之后只读，不用锁。
struct CaptureState {
  std::string url;
  std::string key;
  std::string content_type;
  std::string allow_origin;
  std::string expose_headers;
  std::string page;
  int64_t expected_length = 0;
  // 线上是否带 Content-Encoding。压缩响应的 received 记的是压缩后的字节，和
  // 采集到的解压正文不同口径，判定时不能拿来对账。
  bool wire_bytes_comparable = true;
  uint64_t generation = 0;
  std::string shared_generation;
  uint64_t session_epoch = 0;
  // 采集器先收尾、请求结束还没到时，这条挂在待决表里等。只在 capture_mutex_
  // 下面读写，用来兜住「结束回调永远不来」的病态情况。
  int64_t pending_since_ms = 0;

  // 按 Content-Length 先留好空间，省掉第一批数据到位时的重新分配。
  void Reserve(size_t count) {
    std::lock_guard<std::mutex> lock(mu_);
    body_.reserve(count);
  }

  // IO 线程追加正文。已经作废、或者已经取走，就一律丢掉。
  void Append(const uint8_t* bytes, size_t count) {
    std::lock_guard<std::mutex> lock(mu_);
    if (taken_ || cancelled_ || failed_) {
      return;
    }
    if (body_.size() + count >
        static_cast<size_t>(kManagedCacheMaximumEntrySize)) {
      failed_ = true;
      body_.clear();
      body_.shrink_to_fit();
      return;
    }
    body_.insert(body_.end(), bytes, bytes + count);
  }

  // 回写线程一次性取走正文。作废过的抓取在这里变成空正文，调用方就会丢掉它。
  std::vector<uint8_t> TakeBody() {
    std::lock_guard<std::mutex> lock(mu_);
    taken_ = true;
    if (cancelled_ || failed_) {
      body_.clear();
    }
    std::vector<uint8_t> taken;
    taken.swap(body_);
    return taken;
  }

  bool dropped() const {
    std::lock_guard<std::mutex> lock(mu_);
    return cancelled_ || failed_;
  }

  // 已经收到的字节数。判定日志要拿它和 Content-Length 对，拒收时这是唯一线索。
  size_t Size() const {
    std::lock_guard<std::mutex> lock(mu_);
    return body_.size();
  }

  void Cancel() {
    std::lock_guard<std::mutex> lock(mu_);
    cancelled_ = true;
  }

  void MarkFinished() {
    std::lock_guard<std::mutex> lock(mu_);
    finished_ = true;
  }

  // 「这条采集能不能入库」由两路信号到齐后判定，但**只有 load 那一路有投票权**：
  //
  //   tap  —— 过滤器被释放。它只报告「我这份正文已经定型了」，不再对完整性下
  //            结论。实测它两个方向都会说错（harness/tools/
  //            probe_managed_cache_chunked.py 的日志）：正文正好是输出缓冲整数倍
  //            时（exact-multiple，131072 字节）它把唯一的空输入回调当成「倒
  //            输出」，说没收尾；服务器半路掐断连接时（aborted，200 KiB 只送到
  //            212992 字节）它照样收到一次收尾回调，说收到了。所以这个字段只
  //            进日志，不参与判定。
  //   load —— CEF 报的请求结束状态 + 它实际收到的字节数。状态不是 UR_SUCCESS
  //            就是没跑完；字节对不上就是采集掉了东西（上一版截断缺陷的形状：
  //            正文只留 64 KiB，页面却收到了 600 KiB）。两笔账一起看，坏条目
  //            进不来，好条目也不会被猜错的感觉误伤。
  //
  // 带 Content-Encoding 时过滤器拿到的是解压后的正文，而 received 记的是线上
  // 压缩后的字节（实测 gzip 那份：采集=600033 请求实收=204940），两个数没有
  // 可比性，所以 wire_bytes_comparable 为假时只按 Content-Length 对账。
  //
  // 两路到的先后不固定，所以谁后到谁下结论；ClaimDecision 只认第一次，重复的
  // 结束回调不会把已经入库的条目再判一遍。
  void NoteTap(bool complete) {
    std::lock_guard<std::mutex> lock(mu_);
    tap_done_ = true;
    tap_complete_ = complete;
  }

  void NoteLoadResult(bool ok, int status, int64_t received) {
    std::lock_guard<std::mutex> lock(mu_);
    load_done_ = true;
    load_ok_ = ok;
    load_status_ = status;
    load_received_ = received;
  }

  // 判定日志要还原「两路信号各自说了什么」，所以这里只读取，不改状态。
  bool tap_complete() const {
    std::lock_guard<std::mutex> lock(mu_);
    return tap_complete_;
  }

  int load_status() const {
    std::lock_guard<std::mutex> lock(mu_);
    return load_status_;
  }

  int64_t load_received() const {
    std::lock_guard<std::mutex> lock(mu_);
    return load_received_;
  }

  // -1 = 还没到齐（或已经判过），0 = 到齐了但不能入库，1 = 到齐了且完整。
  int ClaimDecision() {
    std::lock_guard<std::mutex> lock(mu_);
    if (decided_ || !tap_done_ || !load_done_) {
      return -1;
    }
    decided_ = true;
    if (!load_ok_) {
      return 0;
    }
    if (expected_length > 0 &&
        static_cast<long long>(body_.size()) != expected_length) {
      return 0;
    }
    if (wire_bytes_comparable && load_received_ >= 0 &&
        static_cast<long long>(body_.size()) != load_received_) {
      return 0;
    }
    return 1;
  }

 private:
  mutable std::mutex mu_;
  std::vector<uint8_t> body_;
  bool taken_ = false;
  bool finished_ = false;
  bool cancelled_ = false;
  bool failed_ = false;
  bool tap_done_ = false;
  bool tap_complete_ = false;
  bool load_done_ = false;
  bool load_ok_ = false;
  int load_status_ = 0;
  int64_t load_received_ = -1;
  bool decided_ = false;
};

class ManagedCacheService;

// 后台回写线程：正文写入、体检、清理都在这里顺序执行，避免和 CEF 的
// IO 线程抢文件锁。
class WriteWorker {
 public:
  void Start() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (thread_.joinable()) {
      return;
    }
    stopping_ = false;
    thread_ = std::thread([this] { Run(); });
  }
  void Stop() {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      stopping_ = true;
    }
    cv_.notify_all();
    if (thread_.joinable()) {
      thread_.join();
    }
    std::lock_guard<std::mutex> lock(mutex_);
    jobs_.clear();
  }
  void Post(std::function<void()> job) {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (stopping_) {
        return;
      }
      jobs_.push_back(std::move(job));
    }
    cv_.notify_one();
  }

 private:
  void Run() {
    for (;;) {
      std::function<void()> job;
      {
        std::unique_lock<std::mutex> lock(mutex_);
        cv_.wait(lock, [this] { return stopping_ || !jobs_.empty(); });
        if (stopping_ && jobs_.empty()) {
          return;
        }
        job = std::move(jobs_.front());
        jobs_.pop_front();
      }
      try {
        job();
      } catch (...) {
      }
    }
  }

  std::mutex mutex_;
  std::condition_variable cv_;
  std::deque<std::function<void()>> jobs_;
  std::thread thread_;
  bool stopping_ = true;
};

class ManagedCacheService {
 public:
  explicit ManagedCacheService(ManagedCacheConfig config)
      : config_(std::move(config)) {}
  ~ManagedCacheService() { Shutdown(); }

  void Start();
  void Shutdown();
  void Reconfigure(const ManagedCacheConfig& config);

  bool started() const { return started_.load(); }
  bool enabled() const { return enabled_.load(); }
  const ManagedCacheConfig& config() const { return config_; }

  bool RequestIsRefreshWindow() {
    return NowMs() < refresh_until_ms_.load();
  }
  void BeginRefresh() {
    refresh_until_ms_.store(NowMs() + 30 * 1000);
  }

  ManagedCacheStatistics SessionStatistics() const {
    ManagedCacheStatistics stats;
    stats.hits = session_hits_.load();
    stats.misses = session_misses_.load();
    stats.writes = session_writes_.load();
    stats.bytes_written = session_bytes_written_.load();
    stats.bytes_served = session_bytes_served_.load();
    stats.invalid_entries = session_invalid_.load();
    stats.low_space_events = session_low_space_.load();
    return stats;
  }
  ManagedCacheStatistics CumulativeStatistics() const {
    ManagedCacheStatistics stats;
    stats.hits = cumulative_hits_.load();
    stats.misses = cumulative_misses_.load();
    stats.writes = cumulative_writes_.load();
    stats.bytes_written = cumulative_bytes_written_.load();
    stats.bytes_served = cumulative_bytes_served_.load();
    stats.invalid_entries = cumulative_invalid_.load();
    stats.low_space_events = cumulative_low_space_.load();
    return stats;
  }

  fs::path Root() { return root_; }
  const fs::path& RootRef() const { return root_; }
  fs::path BodyPath(const std::string& key) const {
    if (key.size() < 2) {
      return root_ / key;
    }
    return root_ / key.substr(0, 2) / (key + ".body");
  }
  fs::path MetadataPath(const std::string& key) const {
    if (key.size() < 2) {
      return root_ / key;
    }
    return root_ / key.substr(0, 2) / (key + ".json");
  }

  std::string ReadSharedGeneration();
  bool CheckGeneration(uint64_t generation, const std::string& shared);

  ManagedCacheDiskSpace CheckWriteAvailability();
  void InvalidateDiskAvailability() {
    std::lock_guard<std::mutex> lock(disk_mutex_);
    disk_expires_ms_ = 0;
  }

  void NoteForegroundRequest() {
    foreground_until_ms_.store(NowMs() + 750);
  }
  void NoteLowSpace();
  bool ForegroundBusy() {
    const int64_t now = NowMs();
    if (now < foreground_until_ms_.load()) {
      return true;
    }
    for (int pane = 0; pane < kPaneSlots; ++pane) {
      if (now < pane_load_until_ms_[pane].load()) {
        return true;
      }
    }
    return false;
  }
  void NoteNavigation(int pane, bool starting) {
    if (pane < 0 || pane >= kPaneSlots) {
      return;
    }
    pane_load_until_ms_[pane].store(starting ? NowMs() + 15 * 1000 : 0);
    NoteForegroundRequest();
  }

  void SetPaneActive(int pane, bool active);
  void ObserveAddress(int pane, const std::string& url);
  bool AnyPaneActive() {
    for (int pane = 0; pane < kPaneSlots; ++pane) {
      if (pane_active_[pane].load()) {
        return true;
      }
    }
    return false;
  }
  bool PageSafetyBlocked();
  bool PageAwarenessEnabled() const {
    return page_prefetch_enabled_.load() || dependency_prefetch_enabled_.load();
  }
  std::string CurrentPage();

  void ObservePageResource(const std::string& url,
                           int64_t length,
                           const std::string& sha);
  void ObserveDependencySource(const std::string& url, int64_t length);

  // hit / capture
  bool TryOpenHit(const std::string& url,
                  const std::string& range_header,
                  HitData* hit,
                  bool* bypass);
  std::shared_ptr<CaptureState> BeginCapture(const std::string& url,
                                             const std::string& content_type,
                                             const std::string& allow_origin,
                                             const std::string& expose_headers,
                                             int64_t expected_length,
                                             bool compressed);
  void FinishCapture(const std::shared_ptr<CaptureState>& capture);
  // 采集的两个定稿信号。两个都到齐才会落盘，所以任意一路都能只记录不结论。
  // 第二路带原始 cef_urlrequest_status_t：判定日志要按它区分「服务器掐断」和
  // 「结束回调丢了」，只看 bool 分不出来。
  void NoteCaptureTap(const std::shared_ptr<CaptureState>& capture,
                      bool tap_complete);
  void NoteCaptureComplete(const std::string& url, int status,
                         int64_t received_content_length);
  void CancelCaptureFlights();
  void QueueMediaCompletion(const std::string& url);

  void QueuePrefetchDownload(const std::string& url,
                             const std::string& key,
                             int64_t length,
                             const std::string& sha);
  void QueueDependencyDownload(const std::string& url);

  void Tick();
  void PersistStats();
  void PersistPages();
  void LoadStats();
  void LoadPages();

  ManagedCacheDashboard Dashboard(bool refresh);
  ManagedCacheHealthSnapshot HealthCheck();
  void Clear();
  ManagedCacheCleanupPreview VersionPreview();
  ManagedCacheCleanupResult DeleteVersions(
      const ManagedCacheCleanupPreview& preview,
      const std::vector<std::string>& versions);

  void StartDownloads();
  void FinishDownload(const DownloadJob& job,
                      std::vector<uint8_t> body,
                      CefRefPtr<CefResponse> response,
                      bool ok,
                      bool too_large,
                      uint64_t session_epoch,
                      std::shared_ptr<LeaseHandle> lease);
  void DeferRetry(const std::string& key, int64_t delay_ms);
  ManagedCacheDownloadStatistics DownloadStatistics();
  ManagedCachePrefetchStatistics PrefetchStatistics();

 private:
  friend class DownloadClient;
  friend class ManagedCacheResourceHandler;
  friend class ManagedCacheCaptureFilter;

  void EnqueueCommit(CommitRequest request);
  bool CommitOnWorker(CommitRequest request);
  void RunPrefetchPlan();
  void RunDependencyScan();
  void LoadPagesLocked(const std::string& text);
  std::string SerializePagesLocked();
  void ScanEntries(std::vector<CacheEntryInfo>* entries);
  HANDLE AcquireDirectoryLock();
  void WriteGenerationFile();
  void ResetPageState();
  void InvalidatePrefetchPlans();
  void InvalidateDependencyPlans();
  bool IsPrefetchCurrent(int64_t epoch);

  void NoteMiss();
  void NoteHit(int64_t served_bytes);
  void NoteInvalid();
  void NoteWrite(int64_t bytes);

  // 待决采集：两个信号都到齐时由后到的那一路调用，落盘或作废只做一次。
  void DecideCapture(const std::shared_ptr<CaptureState>& capture);
  // 请求结束信号迟迟不到时，把挂在待决表里的采集清掉（宁可不入库）。
  void SweepPendingCaptures();

  void QueueBackgroundDownload(const std::string& url,
                               DownloadJob::Kind kind,
                               int64_t expected_length,
                               const std::string& expected_sha);

  ManagedCacheConfig config_;
  std::atomic<bool> started_{false};
  std::atomic<bool> enabled_{false};
  std::atomic<bool> shutting_down_{false};
  fs::path root_;
  WriteWorker worker_;
  std::atomic<uint64_t> generation_{0};
  std::atomic<uint64_t> session_epoch_{0};
  std::atomic<int64_t> refresh_until_ms_{0};
  std::atomic<int64_t> foreground_until_ms_{0};

  std::atomic<int64_t> session_hits_{0};
  std::atomic<int64_t> session_misses_{0};
  std::atomic<int64_t> session_writes_{0};
  std::atomic<int64_t> session_bytes_written_{0};
  std::atomic<int64_t> session_bytes_served_{0};
  std::atomic<int64_t> session_invalid_{0};
  std::atomic<int64_t> session_low_space_{0};

  std::atomic<int64_t> cumulative_hits_{0};
  std::atomic<int64_t> cumulative_misses_{0};
  std::atomic<int64_t> cumulative_writes_{0};
  std::atomic<int64_t> cumulative_bytes_written_{0};
  std::atomic<int64_t> cumulative_bytes_served_{0};
  std::atomic<int64_t> cumulative_invalid_{0};
  std::atomic<int64_t> cumulative_low_space_{0};
  std::atomic<bool> stats_dirty_{false};
  std::atomic<bool> pages_dirty_{false};

  ManagedCacheHealthSnapshot health_;
  std::mutex health_mutex_;

  // 内存热缓存。与旧版一样只收 <= 1 MiB 的非音视频资源。
  ResourceMemoryCache memory_cache_;
  std::mutex memory_generation_mutex_;
  std::string memory_shared_generation_;

  std::mutex disk_mutex_;
  ManagedCacheDiskSpace disk_availability_;
  int64_t disk_expires_ms_ = 0;

  // 目录维护锁：提交、体检、清理、统计。命中读取不拿这把锁。
  std::mutex maintenance_mutex_;

  PageModel pages_;
  std::mutex pages_mutex_;

  std::atomic<int64_t> pane_load_until_ms_[kPaneSlots];
  std::atomic<bool> pane_active_[kPaneSlots];
  std::string pane_url_[kPaneSlots];
  std::string pane_category_[kPaneSlots];
  std::string prefetch_page_;
  std::mutex page_state_mutex_;
  std::atomic<int64_t> last_page_epoch_{0};

  std::mutex capture_mutex_;
  std::map<std::string, std::weak_ptr<CaptureState>> captures_;
  // 采集器已经收尾、还等请求结束信号的抓取。这里握着 shared_ptr，所以
  // captures_ 那份 weak_ptr 在等待期间仍然锁得到；定稿或超时都会立刻移出去。
  std::map<std::string, std::shared_ptr<CaptureState>> pending_captures_;

  std::atomic<bool> page_prefetch_enabled_{false};
  std::atomic<bool> dependency_prefetch_enabled_{false};
  std::atomic<bool> background_paused_{false};

  std::atomic<int64_t> prefetch_warmed_{0};
  std::atomic<int64_t> prefetch_downloaded_{0};
  std::atomic<int64_t> dependency_scanned_{0};
  std::atomic<int64_t> dependency_found_{0};
  std::atomic<int64_t> dependency_downloaded_{0};
  std::string predicted_page_;
  std::mutex predicted_mutex_;
  std::mutex prefetch_mutex_;
  std::set<std::string> prefetch_scheduled_;
  int64_t last_prefetch_ms_ = 0;
  int64_t last_stats_ms_ = 0;
  int64_t last_pages_ms_ = 0;
  std::atomic<bool> prefetch_queued_{false};

  // 依赖扫描队列。
  std::mutex dependency_mutex_;
  std::map<std::string, int64_t> dependency_sources_;
  std::set<std::string> dependency_seen_sources_;
  std::deque<std::string> dependency_candidates_;
  std::set<std::string> dependency_seen_targets_;

  // 后台下载。
  std::mutex download_mutex_;
  std::deque<DownloadJob> download_queue_;
  std::set<std::string> download_pending_;
  std::map<std::string, int64_t> download_retry_;
  int download_active_ = 0;
  int64_t download_start_after_ms_ = 0;
  CefRefPtr<CefURLRequest> active_download_request_;
  std::atomic<int64_t> background_bytes_{0};
  std::atomic<int64_t> foreground_merged_{0};
  std::atomic<int64_t> background_merged_{0};

  // 仪表盘聚合缓存。
  std::mutex aggregate_mutex_;
  bool aggregate_valid_ = false;
  bool aggregate_dirty_ = true;
  std::vector<CacheEntryInfo> aggregate_entries_;
  int64_t aggregate_file_count_ = 0;
  int64_t aggregate_total_bytes_ = 0;
};

// ---------------------------------------------------------------------------
// 生命周期
// ---------------------------------------------------------------------------

void ManagedCacheService::Start() {
  std::lock_guard<std::mutex> maintenance(maintenance_mutex_);
  started_.store(true);
  shutting_down_.store(false);
  session_epoch_++;
  generation_.store(0);
  refresh_until_ms_.store(0);
  enabled_.store(false);
  background_paused_.store(config_.background_paused);
  page_prefetch_enabled_.store(config_.page_prefetch_enabled);
  dependency_prefetch_enabled_.store(config_.dependency_prefetch_enabled);
  memory_cache_.Configure(config_.memory_enabled, config_.memory_limit_mib);
  {
    std::lock_guard<std::mutex> lock(memory_generation_mutex_);
    memory_shared_generation_.clear();
  }

  for (int pane = 0; pane < kPaneSlots; ++pane) {
    pane_load_until_ms_[pane].store(0);
    pane_active_[pane].store(pane == 0);
  }
  {
    std::lock_guard<std::mutex> lock(page_state_mutex_);
    for (int pane = 0; pane < kPaneSlots; ++pane) {
      pane_url_[pane].clear();
      pane_category_[pane] = "none";
    }
    prefetch_page_ = "none";
  }
  last_page_epoch_.store(0);
  {
    std::lock_guard<std::mutex> lock(download_mutex_);
    download_queue_.clear();
    download_pending_.clear();
    download_retry_.clear();
    download_active_ = 0;
    download_start_after_ms_ = 0;
    active_download_request_ = nullptr;
  }
  {
    std::lock_guard<std::mutex> lock(dependency_mutex_);
    dependency_sources_.clear();
    dependency_seen_sources_.clear();
    dependency_candidates_.clear();
    dependency_seen_targets_.clear();
  }
  {
    std::lock_guard<std::mutex> lock(prefetch_mutex_);
    prefetch_scheduled_.clear();
  }
  {
    std::lock_guard<std::mutex> lock(predicted_mutex_);
    predicted_page_.clear();
  }

  root_.clear();
  if (!config_.cache_directory.empty()) {
    root_ = fs::path(config_.cache_directory) / kManagedDirectory;
    std::error_code ec;
    fs::create_directories(root_, ec);
    if (ec) {
      LogApp("托管缓存目录不可用: " + ec.message());
    }
  }

  LoadStats();
  LoadPages();
  stats_dirty_.store(false);
  pages_dirty_.store(false);
  aggregate_valid_ = false;
  aggregate_dirty_ = true;
  last_prefetch_ms_ = NowMs();
  last_stats_ms_ = last_prefetch_ms_;
  last_pages_ms_ = last_prefetch_ms_;
  prefetch_queued_.store(false);
  shutting_down_.store(false);
  enabled_.store(config_.enabled && !root_.empty());
  worker_.Start();
  if (enabled_.load()) {
    LogApp("托管缓存已启用: " + Narrow(root_.wstring()));
  } else if (!config_.enabled) {
    LogApp("托管缓存已关闭");
  }
}

void ManagedCacheService::Shutdown() {
  // started_ 要等落盘之后再清：PersistStats/PersistPages 用它判断服务是否
  // 已经配置好。先清掉会让最后一批统计永远写不出去。
  const bool was_started = started_.load();
  enabled_.store(false);
  shutting_down_.store(true);
  session_epoch_++;
  CefRefPtr<CefURLRequest> request;
  {
    std::lock_guard<std::mutex> lock(download_mutex_);
    request = active_download_request_;
    active_download_request_ = nullptr;
    download_active_ = 0;
    download_queue_.clear();
    download_pending_.clear();
  }
  if (request) {
    request->Cancel();
  }
  CancelCaptureFlights();
  // 先排空回写线程，最后一批提交也会计入统计；然后再落盘，避免关机前
  // 刚写完的条目在统计里丢一次。
  worker_.Stop();
  if (was_started) {
    PersistStats();
    PersistPages();
  }
  started_.store(false);
}

void ManagedCacheService::Reconfigure(const ManagedCacheConfig& config) {
  if (!started_.load()) {
    config_ = config;
    Start();
    return;
  }
  const bool directory_changed =
      LowerWide(config.cache_directory) != LowerWide(config_.cache_directory);
  if (directory_changed) {
    Shutdown();
    config_ = config;
    Start();
    return;
  }
  config_ = config;
  enabled_.store(config.enabled && !root_.empty());
  background_paused_.store(config.background_paused);
  page_prefetch_enabled_.store(config.page_prefetch_enabled);
  dependency_prefetch_enabled_.store(config.dependency_prefetch_enabled);
  memory_cache_.Configure(config.memory_enabled, config.memory_limit_mib);
  InvalidateDiskAvailability();
  aggregate_dirty_ = true;
  if (!config.enabled) {
    memory_cache_.Clear();
    CefRefPtr<CefURLRequest> request;
    {
      std::lock_guard<std::mutex> lock(download_mutex_);
      request = active_download_request_;
      active_download_request_ = nullptr;
      download_active_ = 0;
      download_queue_.clear();
      download_pending_.clear();
    }
    if (request) {
      request->Cancel();
    }
    CancelCaptureFlights();
  }
  if (!config.page_prefetch_enabled) {
    InvalidatePrefetchPlans();
  }
  if (!config.dependency_prefetch_enabled) {
    InvalidateDependencyPlans();
  }
}

// ---------------------------------------------------------------------------
// 统计与磁盘可用性
// ---------------------------------------------------------------------------

void ManagedCacheService::NoteMiss() {
  session_misses_.fetch_add(1);
  cumulative_misses_.fetch_add(1);
  stats_dirty_.store(true);
}

void ManagedCacheService::NoteHit(int64_t served_bytes) {
  session_hits_.fetch_add(1);
  cumulative_hits_.fetch_add(1);
  session_bytes_served_.fetch_add(served_bytes);
  cumulative_bytes_served_.fetch_add(served_bytes);
  stats_dirty_.store(true);
}

void ManagedCacheService::NoteInvalid() {
  session_invalid_.fetch_add(1);
  cumulative_invalid_.fetch_add(1);
  stats_dirty_.store(true);
}

void ManagedCacheService::NoteLowSpace() {
  session_low_space_.fetch_add(1);
  cumulative_low_space_.fetch_add(1);
  stats_dirty_.store(true);
}

void ManagedCacheService::NoteWrite(int64_t bytes) {
  session_writes_.fetch_add(1);
  cumulative_writes_.fetch_add(1);
  session_bytes_written_.fetch_add(bytes);
  cumulative_bytes_written_.fetch_add(bytes);
  stats_dirty_.store(true);
}

ManagedCacheDiskSpace ManagedCacheService::CheckWriteAvailability() {
  std::lock_guard<std::mutex> lock(disk_mutex_);
  const int64_t now = NowMs();
  if (disk_expires_ms_ != 0 && now < disk_expires_ms_) {
    return disk_availability_;
  }
  ManagedCacheDiskSpace availability;
  availability.minimum_free_bytes = kManagedCacheMinimumFreeSpace;
  if (!root_.empty()) {
    std::error_code ec;
    fs::create_directories(root_, ec);
    ULARGE_INTEGER free_bytes = {};
    ULARGE_INTEGER total_bytes = {};
    if (!ec &&
        ::GetDiskFreeSpaceExW(root_.c_str(), &free_bytes, &total_bytes,
                              nullptr)) {
      availability.measurement_available = true;
      availability.available_bytes =
          static_cast<int64_t>(free_bytes.QuadPart);
      availability.total_bytes = static_cast<int64_t>(total_bytes.QuadPart);
      availability.can_write =
          availability.available_bytes >= kManagedCacheMinimumFreeSpace;
    }
  }
  // 读不到容量时不能因此挡住一个本来正常的缓存；旧版同样放行。
  if (!availability.measurement_available) {
    availability.can_write = true;
    availability.available_bytes = -1;
    availability.total_bytes = -1;
  }
  disk_availability_ = availability;
  disk_expires_ms_ = now + 10 * 1000;
  return availability;
}

std::string ManagedCacheService::ReadSharedGeneration() {
  if (root_.empty()) {
    return std::string();
  }
  std::string text;
  if (!ReadWholeFile(root_ / kGenerationFile, &text)) {
    return std::string();
  }
  while (!text.empty() && (text.back() == '\r' || text.back() == '\n')) {
    text.pop_back();
  }
  return text;
}

bool ManagedCacheService::CheckGeneration(uint64_t generation,
                                          const std::string& shared) {
  return generation == generation_.load() &&
         EqualsNoCase(shared, ReadSharedGeneration());
}

void ManagedCacheService::WriteGenerationFile() {
  if (root_.empty()) {
    return;
  }
  std::error_code ec;
  fs::create_directories(root_, ec);
  WriteTextFile(root_ / kGenerationFile, RandomHex(16));
}

// ---------------------------------------------------------------------------
// 持久化：累计统计与页面模型
// ---------------------------------------------------------------------------

void ManagedCacheService::LoadStats() {
  cumulative_hits_.store(0);
  cumulative_misses_.store(0);
  cumulative_writes_.store(0);
  cumulative_bytes_written_.store(0);
  cumulative_bytes_served_.store(0);
  cumulative_invalid_.store(0);
  cumulative_low_space_.store(0);
  {
    std::lock_guard<std::mutex> lock(health_mutex_);
    health_ = ManagedCacheHealthSnapshot();
  }
  if (root_.empty()) {
    return;
  }
  std::string text;
  if (!ReadWholeFile(root_ / kStatsFile, &text)) {
    return;
  }
  const auto value = base::JSONReader::Read(text, base::JSON_PARSE_RFC);
  if (!value || !value->is_dict()) {
    return;
  }
  const base::Value::Dict& dict = value->GetDict();
  cumulative_hits_.store(ReadNumber(dict, "Hits"));
  cumulative_misses_.store(ReadNumber(dict, "Misses"));
  cumulative_writes_.store(ReadNumber(dict, "Writes"));
  cumulative_bytes_written_.store(ReadNumber(dict, "BytesWritten"));
  cumulative_bytes_served_.store(ReadNumber(dict, "BytesServed"));
  cumulative_invalid_.store(ReadNumber(dict, "InvalidEntries"));
  cumulative_low_space_.store(ReadNumber(dict, "LowSpaceEvents"));
  ManagedCacheHealthSnapshot health;
  health.checked_at_ms = ReadNumber(dict, "HealthCheckedAt");
  health.checked_entries = ReadNumber(dict, "HealthCheckedEntries");
  health.removed_entries = ReadNumber(dict, "HealthRemovedEntries");
  health.removed_bytes = ReadNumber(dict, "HealthRemovedBytes");
  health.valid = health.checked_at_ms > 0;
  {
    std::lock_guard<std::mutex> lock(health_mutex_);
    health_ = health;
  }
}

void ManagedCacheService::PersistStats() {
  if (root_.empty() || !started_.load()) {
    return;
  }
  stats_dirty_.store(false);
  base::Value::Dict dict;
  dict.Set("Hits", static_cast<double>(cumulative_hits_.load()));
  dict.Set("Misses", static_cast<double>(cumulative_misses_.load()));
  dict.Set("Writes", static_cast<double>(cumulative_writes_.load()));
  dict.Set("BytesWritten",
           static_cast<double>(cumulative_bytes_written_.load()));
  dict.Set("BytesServed",
           static_cast<double>(cumulative_bytes_served_.load()));
  dict.Set("InvalidEntries",
           static_cast<double>(cumulative_invalid_.load()));
  dict.Set("LowSpaceEvents",
           static_cast<double>(cumulative_low_space_.load()));
  ManagedCacheHealthSnapshot health;
  {
    std::lock_guard<std::mutex> lock(health_mutex_);
    health = health_;
  }
  dict.Set("HealthCheckedAt", static_cast<double>(health.checked_at_ms));
  dict.Set("HealthCheckedEntries",
           static_cast<double>(health.checked_entries));
  dict.Set("HealthRemovedEntries",
           static_cast<double>(health.removed_entries));
  dict.Set("HealthRemovedBytes", static_cast<double>(health.removed_bytes));
  std::string text;
  if (!base::JSONWriter::Write(dict, &text) ||
      !WriteTextFile(root_ / kStatsFile, text)) {
    stats_dirty_.store(true);
  }
}

void ManagedCacheService::LoadPages() {
  std::lock_guard<std::mutex> lock(pages_mutex_);
  pages_ = PageModel();
  pages_dirty_.store(false);
  if (root_.empty()) {
    return;
  }
  std::string text;
  if (!ReadWholeFile(root_ / kPagesFile, &text)) {
    return;
  }
  LoadPagesLocked(text);
}

void ManagedCacheService::LoadPagesLocked(const std::string& text) {
  const auto value = base::JSONReader::Read(text, base::JSON_PARSE_RFC);
  if (!value || !value->is_dict()) {
    return;
  }
  const base::Value::Dict& root = value->GetDict();
  const int64_t now = NowMs();
  if (const base::Value::Dict* resources = root.FindDict("Resources")) {
    for (const auto& page_item : *resources) {
      const base::Value::Dict* items = page_item.second.is_dict()
                                          ? &page_item.second.GetDict()
                                          : nullptr;
      if (items == nullptr) {
        continue;
      }
      for (const auto& item : *items) {
        const base::Value::Dict* record =
            item.second.is_dict() ? &item.second.GetDict() : nullptr;
        if (record == nullptr) {
          continue;
        }
        const std::string* url = record->FindString("Url");
        const std::string* sha = record->FindString("Sha256");
        const std::optional<int> length = record->FindInt("Length");
        if (url == nullptr || sha == nullptr || !length || *length <= 0) {
          continue;
        }
        PageResource resource;
        resource.url = *url;
        resource.sha256 = LowerAscii(*sha);
        resource.length = *length;
        resource.last_seen_ms = ReadNumber(*record, "LastSeen");
        if (resource.last_seen_ms <= 0) {
          resource.last_seen_ms = now;
        }
        pages_.resources[page_item.first][item.first] = std::move(resource);
      }
    }
  }
  if (const base::Value::List* transitions = root.FindList("Transitions")) {
    for (const base::Value& item : *transitions) {
      if (!item.is_dict()) {
        continue;
      }
      const base::Value::Dict& record = item.GetDict();
      const std::string* from = record.FindString("From");
      const std::string* to = record.FindString("To");
      if (from == nullptr || to == nullptr) {
        continue;
      }
      PageTransition transition;
      transition.seen = static_cast<int>(ReadNumber(record, "Seen"));
      transition.last_seen_ms = ReadNumber(record, "LastSeen");
      if (transition.seen <= 0 || transition.last_seen_ms <= 0) {
        continue;
      }
      pages_.transitions[TransitionKey(*from, *to)] = transition;
    }
  }
  pages_.dirty = false;
}

std::string ManagedCacheService::SerializePagesLocked() {
  base::Value::Dict resources;
  for (const auto& page_item : pages_.resources) {
    base::Value::Dict items;
    for (const auto& item : page_item.second) {
      base::Value::Dict record;
      record.Set("Url", item.second.url);
      record.Set("Sha256", item.second.sha256);
      record.Set("Length", static_cast<int>(item.second.length));
      record.Set("LastSeen",
                 static_cast<double>(item.second.last_seen_ms));
      items.Set(item.first, std::move(record));
    }
    resources.Set(page_item.first, std::move(items));
  }
  base::Value::List transitions;
  for (const auto& item : pages_.transitions) {
    std::string from;
    std::string to;
    if (!SplitTransitionKey(item.first, &from, &to)) {
      continue;
    }
    base::Value::Dict record;
    record.Set("From", from);
    record.Set("To", to);
    record.Set("Seen", item.second.seen);
    record.Set("LastSeen",
               static_cast<double>(item.second.last_seen_ms));
    transitions.Append(std::move(record));
  }
  base::Value::Dict root;
  root.Set("Version", 1);
  root.Set("Resources", std::move(resources));
  root.Set("Transitions", std::move(transitions));
  std::string text;
  base::JSONWriter::Write(root, &text);
  return text;
}

void ManagedCacheService::PersistPages() {
  if (root_.empty() || !started_.load()) {
    return;
  }
  pages_dirty_.store(false);
  std::string text;
  {
    std::lock_guard<std::mutex> lock(pages_mutex_);
    pages_.dirty = false;
    text = SerializePagesLocked();
  }
  if (!WriteTextFile(root_ / kPagesFile, text)) {
    pages_dirty_.store(true);
  }
}

// ---------------------------------------------------------------------------
// 页面感知与预取计划
// ---------------------------------------------------------------------------

void ManagedCacheService::InvalidatePrefetchPlans() {
  last_page_epoch_.fetch_add(1);
  {
    std::lock_guard<std::mutex> lock(predicted_mutex_);
    predicted_page_.clear();
  }
  {
    std::lock_guard<std::mutex> lock(prefetch_mutex_);
    prefetch_scheduled_.clear();
  }
}

void ManagedCacheService::InvalidateDependencyPlans() {
  std::lock_guard<std::mutex> lock(dependency_mutex_);
  dependency_sources_.clear();
  dependency_seen_sources_.clear();
  dependency_candidates_.clear();
  dependency_seen_targets_.clear();
}

void ManagedCacheService::SetPaneActive(int pane, bool active) {
  if (pane < 0 || pane >= kPaneSlots) {
    return;
  }
  std::string url;
  {
    std::lock_guard<std::mutex> lock(page_state_mutex_);
    if (pane_active_[pane].load() == active) {
      return;
    }
    pane_active_[pane].store(active);
    if (!active) {
      std::string page = "none";
      for (int index = 0; index < kPaneSlots; ++index) {
        if (pane_active_[index].load()) {
          page = pane_category_[index];
          break;
        }
      }
      prefetch_page_ = page;
    } else {
      pane_category_[pane] = "none";
      url = pane_url_[pane];
    }
  }
  InvalidatePrefetchPlans();
  if (!active) {
    InvalidateDependencyPlans();
    return;
  }
  NoteForegroundRequest();
  if (PageAwarenessEnabled()) {
    ObserveAddress(pane, url);
  }
}

void ManagedCacheService::ObserveAddress(int pane, const std::string& url) {
  if (pane < 0 || pane >= kPaneSlots) {
    return;
  }
  const std::string name =
      CachePageCategoryName(ClassifyGamePage(url));
  std::string previous;
  {
    std::lock_guard<std::mutex> lock(page_state_mutex_);
    pane_url_[pane] = url;
    if (!PageAwarenessEnabled()) {
      pane_category_[pane] = name;
      return;
    }
    if (!pane_active_[pane].load()) {
      pane_category_[pane] = name;
      return;
    }
    if (pane_category_[pane] == name) {
      return;
    }
    previous = pane_category_[pane];
    pane_category_[pane] = name;
    prefetch_page_ = name;
  }
  InvalidatePrefetchPlans();
  InvalidateDependencyPlans();
  NoteForegroundRequest();
  const CachePageCategory previous_category =
      CachePageCategoryFromName(previous);
  const CachePageCategory category = CachePageCategoryFromName(name);
  if (page_prefetch_enabled_.load() && IsLearnablePage(previous_category) &&
      IsLearnablePage(category) && previous != name) {
    std::lock_guard<std::mutex> lock(pages_mutex_);
    PageTransition& transition =
        pages_.transitions[TransitionKey(previous, name)];
    transition.seen = std::min(1000, transition.seen + 1);
    transition.last_seen_ms = NowMs();
    pages_.dirty = true;
    pages_dirty_.store(true);
  }
}

bool ManagedCacheService::PageSafetyBlocked() {
  if (!PageAwarenessEnabled()) {
    return false;
  }
  std::lock_guard<std::mutex> lock(page_state_mutex_);
  for (int pane = 0; pane < kPaneSlots; ++pane) {
    if (pane_active_[pane].load() && pane_category_[pane] == "blocked") {
      return true;
    }
  }
  return false;
}

std::string ManagedCacheService::CurrentPage() {
  std::lock_guard<std::mutex> lock(page_state_mutex_);
  return prefetch_page_;
}

bool ManagedCacheService::IsPrefetchCurrent(int64_t epoch) {
  if (!enabled_.load() || !page_prefetch_enabled_.load() ||
      epoch != last_page_epoch_.load()) {
    return false;
  }
  std::string page;
  {
    std::lock_guard<std::mutex> lock(page_state_mutex_);
    page = prefetch_page_;
  }
  return IsLearnablePage(CachePageCategoryFromName(page)) &&
         !PageSafetyBlocked();
}

void ManagedCacheService::ObservePageResource(const std::string& url,
                                              int64_t length,
                                              const std::string& sha) {
  if (!page_prefetch_enabled_.load() || length <= 0 ||
      length > kManagedCacheMaximumPrefetchBytes || url.size() > 2048 ||
      !IsCacheableResourceUrl(url) || IsMediaUrl(url)) {
    return;
  }
  std::string page;
  {
    std::lock_guard<std::mutex> lock(page_state_mutex_);
    page = prefetch_page_;
  }
  if (!IsLearnablePage(CachePageCategoryFromName(page))) {
    return;
  }
  const std::string key = CacheKey(url);
  {
    std::lock_guard<std::mutex> lock(pages_mutex_);
    auto& items = pages_.resources[page];
    PageResource resource;
    resource.url = url;
    resource.sha256 = LowerAscii(sha);
    resource.length = length;
    resource.last_seen_ms = NowMs();
    items[key] = std::move(resource);
    // 每页最多保留 256 条，超出时按最近使用淘汰到 128 条；和旧版索引
    // 的 LIMIT 128 保持同样的量级。
    if (items.size() > 256) {
      std::vector<std::pair<int64_t, std::string>> order;
      order.reserve(items.size());
      for (const auto& entry : items) {
        order.emplace_back(entry.second.last_seen_ms, entry.first);
      }
      std::sort(order.begin(), order.end());
      const size_t remove = items.size() - 128;
      for (size_t index = 0; index < remove; ++index) {
        items.erase(order[index].second);
      }
    }
    pages_.dirty = true;
    pages_dirty_.store(true);
  }
}

void ManagedCacheService::ObserveDependencySource(const std::string& url,
                                                  int64_t length) {
  if (!dependency_prefetch_enabled_.load() ||
      !IsCacheDependencySource(url) || length <= 0 ||
      length > kMaximumCacheDependencySourceBytes) {
    return;
  }
  std::lock_guard<std::mutex> lock(dependency_mutex_);
  if (dependency_seen_sources_.size() >= 512) {
    dependency_seen_sources_.clear();
  }
  if (!dependency_seen_sources_.insert(url).second) {
    return;
  }
  dependency_sources_[url] = length;
  if (dependency_candidates_.size() < 512) {
    dependency_candidates_.push_back(url);
  }
}

void ManagedCacheService::RunPrefetchPlan() {
  if (!enabled_.load() || !page_prefetch_enabled_.load() ||
      background_paused_.load() || ForegroundBusy() ||
      PageSafetyBlocked()) {
    return;
  }
  const int64_t epoch = last_page_epoch_.load();
  std::string page;
  {
    std::lock_guard<std::mutex> lock(page_state_mutex_);
    page = prefetch_page_;
  }
  if (!IsLearnablePage(CachePageCategoryFromName(page))) {
    return;
  }
  const int64_t cutoff = NowMs() - kSevenDaysMs;
  std::string next;
  std::vector<PageResource> resources;
  {
    std::lock_guard<std::mutex> lock(pages_mutex_);
    int best_seen = 0;
    int64_t best_last = 0;
    for (const auto& item : pages_.transitions) {
      std::string from;
      std::string to;
      if (!SplitTransitionKey(item.first, &from, &to) || from != page ||
          item.second.seen < 2 || item.second.last_seen_ms <= cutoff ||
          !IsLearnablePage(CachePageCategoryFromName(to))) {
        continue;
      }
      if (item.second.seen > best_seen ||
          (item.second.seen == best_seen &&
           item.second.last_seen_ms > best_last)) {
        best_seen = item.second.seen;
        best_last = item.second.last_seen_ms;
        next = to;
      }
    }
    if (!next.empty()) {
      const auto found = pages_.resources.find(next);
      if (found != pages_.resources.end()) {
        for (const auto& item : found->second) {
          if (item.second.last_seen_ms > cutoff) {
            resources.push_back(item.second);
          }
        }
      }
    }
  }
  {
    std::lock_guard<std::mutex> lock(predicted_mutex_);
    predicted_page_ = next;
  }
  if (next.empty()) {
    return;
  }
  std::sort(resources.begin(), resources.end(),
            [](const PageResource& left, const PageResource& right) {
              return left.last_seen_ms > right.last_seen_ms;
            });
  int64_t budget = kPrefetchBudgetBytes;
  size_t taken = 0;
  for (const PageResource& resource : resources) {
    if (taken >= 8 || !IsPrefetchCurrent(epoch) ||
        background_paused_.load() || ForegroundBusy()) {
      return;
    }
    if (resource.length <= 0 ||
        resource.length > kManagedCacheMaximumPrefetchBytes ||
        resource.url.size() > 2048 ||
        !IsCacheableResourceUrl(resource.url) ||
        IsMediaUrl(resource.url) || resource.length > budget) {
      continue;
    }
    const std::string key = CacheKey(resource.url);
    {
      std::lock_guard<std::mutex> lock(prefetch_mutex_);
      if (!prefetch_scheduled_.insert(key).second) {
        continue;
      }
    }
    budget -= resource.length;
    ++taken;
    const fs::path body = BodyPath(key);
    const fs::path metadata = MetadataPath(key);
    std::error_code ec;
    if (!fs::exists(body, ec) || !fs::exists(metadata, ec)) {
      QueuePrefetchDownload(resource.url, key, resource.length,
                            resource.sha256);
      continue;
    }
    const std::optional<int64_t> admission =
        memory_cache_.AdmissionEpoch(resource.length);
    if (!admission || memory_cache_.Contains(key, resource.sha256)) {
      continue;
    }
    CacheMetadata info;
    if (!ReadMetadata(metadata, &info) || info.url != resource.url ||
        !EqualsNoCase(info.sha256, resource.sha256) ||
        info.length != resource.length) {
      continue;
    }
    HANDLE file = ::CreateFileW(
        body.c_str(), GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
      continue;
    }
    std::string bytes;
    bytes.resize(static_cast<size_t>(resource.length));
    size_t read = 0;
    const bool loaded =
        ReadAt(file, 0, bytes.data(), bytes.size(), &read) &&
        read == bytes.size();
    ::CloseHandle(file);
    if (!loaded) {
      continue;
    }
    const auto* prefix = reinterpret_cast<const uint8_t*>(bytes.data());
    if (!IsValidCacheContent(resource.url, info.content_type, prefix,
                             std::min<size_t>(512, bytes.size()),
                             resource.length) ||
        !EqualsNoCase(Sha256Hex(bytes), resource.sha256) ||
        !IsPrefetchCurrent(epoch)) {
      continue;
    }
    auto shared = std::make_shared<const std::string>(std::move(bytes));
    memory_cache_.Add(key, resource.sha256, shared, *admission);
    if (memory_cache_.Contains(key, resource.sha256)) {
      prefetch_warmed_.fetch_add(1);
    }
  }
}

void ManagedCacheService::RunDependencyScan() {
  if (!enabled_.load() || !dependency_prefetch_enabled_.load() ||
      PageSafetyBlocked() || background_paused_.load() ||
      ForegroundBusy()) {
    return;
  }
  std::vector<std::string> sources;
  {
    std::lock_guard<std::mutex> lock(dependency_mutex_);
    while (sources.size() < 4 && !dependency_candidates_.empty()) {
      sources.push_back(dependency_candidates_.front());
      dependency_candidates_.pop_front();
    }
  }
  for (const std::string& source : sources) {
    if (!IsCacheDependencySource(source)) {
      continue;
    }
    const std::string key = CacheKey(source);
    const fs::path body = BodyPath(key);
    const fs::path metadata = MetadataPath(key);
    std::error_code ec;
    if (!fs::exists(body, ec) || !fs::exists(metadata, ec)) {
      continue;
    }
    CacheMetadata info;
    if (!ReadMetadata(metadata, &info) || info.url != source ||
        info.length <= 0 ||
        info.length > kMaximumCacheDependencySourceBytes) {
      continue;
    }
    HANDLE file = ::CreateFileW(
        body.c_str(), GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
      continue;
    }
    std::string text;
    text.resize(static_cast<size_t>(info.length));
    size_t read = 0;
    const bool loaded =
        ReadAt(file, 0, text.data(), text.size(), &read) &&
        read == text.size();
    ::CloseHandle(file);
    if (!loaded) {
      continue;
    }
    dependency_scanned_.fetch_add(1);
    const std::vector<std::string> references =
        ExtractCacheDependencies(source, text);
    int queued = 0;
    for (const std::string& reference : references) {
      if (queued >= 4) {
        break;
      }
      if (reference.size() > 2048 ||
          !IsCacheableResourceUrl(reference)) {
        continue;
      }
      const std::string target_key = CacheKey(reference);
      const fs::path target_body = BodyPath(target_key);
      const fs::path target_metadata = MetadataPath(target_key);
      std::error_code target_ec;
      if (fs::exists(target_body, target_ec) &&
          fs::exists(target_metadata, target_ec)) {
        continue;
      }
      {
        std::lock_guard<std::mutex> lock(dependency_mutex_);
        if (dependency_seen_targets_.size() >= 512) {
          dependency_seen_targets_.clear();
        }
        if (!dependency_seen_targets_.insert(reference).second) {
          continue;
        }
      }
      QueueDependencyDownload(reference);
      dependency_found_.fetch_add(1);
      ++queued;
    }
  }
}

// ---------------------------------------------------------------------------
// 命中
// ---------------------------------------------------------------------------

bool ManagedCacheService::TryOpenHit(const std::string& url,
                                     const std::string& range_header,
                                     HitData* hit,
                                     bool* bypass) {
  if (bypass != nullptr) {
    *bypass = false;
  }
  if (!enabled_.load() || hit == nullptr) {
    return false;
  }
  const std::string key = CacheKey(url);
  if (!IsHexKey(key)) {
    return false;
  }
  if (memory_cache_.enabled()) {
    const std::string shared = ReadSharedGeneration();
    std::lock_guard<std::mutex> lock(memory_generation_mutex_);
    if (memory_shared_generation_ != shared) {
      memory_cache_.Clear();
      memory_shared_generation_ = shared;
    }
  }
  const uint64_t memory_generation = generation_.load();
  const fs::path body_path = BodyPath(key);
  const fs::path metadata_path = MetadataPath(key);
  std::error_code ec;
  if (!fs::exists(body_path, ec) || !fs::exists(metadata_path, ec)) {
    memory_cache_.Remove(key);
    NoteMiss();
    return false;
  }
  CacheMetadata metadata;
  if (!ReadMetadata(metadata_path, &metadata) || metadata.url != url) {
    memory_cache_.Remove(key);
    std::error_code remove_ec;
    fs::remove(body_path, remove_ec);
    fs::remove(metadata_path, remove_ec);
    NoteMiss();
    NoteInvalid();
    return false;
  }
  const int64_t body_length = static_cast<int64_t>(fs::file_size(body_path, ec));
  if (ec || metadata.length <= 0 || body_length != metadata.length ||
      !IsHexDigest(metadata.sha256)) {
    memory_cache_.Remove(key);
    std::error_code remove_ec;
    fs::remove(body_path, remove_ec);
    fs::remove(metadata_path, remove_ec);
    NoteMiss();
    NoteInvalid();
    return false;
  }
  const CacheByteRange range = ParseCacheRange(range_header, metadata.length);
  if (range.kind == CacheRangeKind::kBypass) {
    if (bypass != nullptr) {
      *bypass = true;
    }
    return false;
  }

  HANDLE body = ::CreateFileW(
      body_path.c_str(), GENERIC_READ | FILE_WRITE_ATTRIBUTES,
      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
      OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN,
      nullptr);
  if (body == INVALID_HANDLE_VALUE) {
    body = ::CreateFileW(
        body_path.c_str(), GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN,
        nullptr);
  }
  if (body == INVALID_HANDLE_VALUE) {
    NoteMiss();
    return false;
  }

  std::shared_ptr<const std::string> memory;
  const bool ask_memory = range.kind == CacheRangeKind::kFull &&
                          !IsMediaUrl(metadata.url) &&
                          metadata.length <= ResourceMemoryCache::kMaximumItemBytes;
  if (ask_memory) {
    memory = memory_cache_.Get(key, metadata.sha256);
    if (!memory) {
      const std::optional<int64_t> admission =
          memory_cache_.AdmissionEpoch(metadata.length);
      if (admission) {
        std::string bytes;
        bytes.resize(static_cast<size_t>(metadata.length));
        size_t read = 0;
        if (ReadAt(body, 0, bytes.data(), bytes.size(), &read) &&
            read == bytes.size() && memory_generation == generation_.load()) {
          auto shared =
              std::make_shared<const std::string>(std::move(bytes));
          memory_cache_.Add(key, metadata.sha256, shared, *admission);
          if (memory_cache_.Contains(key, metadata.sha256)) {
            memory = shared;
          }
        }
      }
    }
  }

  int64_t served = 0;
  if (range.kind == CacheRangeKind::kFull) {
    served = metadata.length;
  } else if (range.kind == CacheRangeKind::kPartial) {
    served = range.length;
  }
  if (memory) {
    TouchFileTime(body);
    ::CloseHandle(body);
    body = INVALID_HANDLE_VALUE;
  }
  hit->url = metadata.url;
  hit->key = key;
  hit->content_type = metadata.content_type;
  hit->allow_origin = metadata.allow_origin;
  hit->expose_headers = metadata.expose_headers;
  hit->sha256 = metadata.sha256;
  hit->total_length = metadata.length;
  hit->range = range;
  hit->memory = std::move(memory);
  hit->body = body;
  NoteHit(served);
  if (AnyPaneActive()) {
    ObserveDependencySource(metadata.url, metadata.length);
  }
  ObservePageResource(metadata.url, metadata.length, metadata.sha256);
  return true;
}

// ---------------------------------------------------------------------------
// 捕获（网络回写）
// ---------------------------------------------------------------------------

std::shared_ptr<CaptureState> ManagedCacheService::BeginCapture(
    const std::string& url,
    const std::string& content_type,
    const std::string& allow_origin,
    const std::string& expose_headers,
    int64_t expected_length,
    bool compressed) {
  if (!enabled_.load()) {
    return nullptr;
  }
  const std::string key = CacheKey(url);
  std::lock_guard<std::mutex> lock(capture_mutex_);
  const auto found = captures_.find(key);
  if (found != captures_.end()) {
    if (auto existing = found->second.lock()) {
      foreground_merged_.fetch_add(1);
      return nullptr;
    }
    captures_.erase(found);
  }
  auto state = std::make_shared<CaptureState>();
  state->url = url;
  state->key = key;
  state->content_type = content_type;
  state->allow_origin = allow_origin;
  state->expose_headers = expose_headers;
  state->expected_length = expected_length;
  state->wire_bytes_comparable = !compressed;
  state->generation = generation_.load();
  state->shared_generation = ReadSharedGeneration();
  state->session_epoch = session_epoch_.load();
  std::string page;
  {
    std::lock_guard<std::mutex> page_lock(page_state_mutex_);
    page = prefetch_page_;
  }
  state->page = page;
  if (expected_length > 0 &&
      expected_length <= kManagedCacheMaximumEntrySize) {
    state->Reserve(static_cast<size_t>(expected_length));
  }
  captures_[key] = state;
  return state;
}

void ManagedCacheService::FinishCapture(
    const std::shared_ptr<CaptureState>& capture) {
  if (!capture || capture->dropped() || !enabled_.load()) {
    return;
  }
  {
    std::lock_guard<std::mutex> lock(capture_mutex_);
    const auto found = captures_.find(capture->key);
    // This function itself owns capture, so expired() can never be true here.
    // Only remove our own flight: a newer capture may already use the same key.
    if (found != captures_.end() && found->second.lock() == capture) {
      captures_.erase(found);
    }
  }
  if (capture->session_epoch != session_epoch_.load() ||
      !CheckGeneration(capture->generation, capture->shared_generation) ||
      shutting_down_.load()) {
    return;
  }
  // 从这里开始只用这份本地副本：正文一旦取走，IO 线程再往里写也写不进来了。
  std::vector<uint8_t> body = capture->TakeBody();
  if (body.empty() ||
      body.size() > static_cast<size_t>(kManagedCacheMaximumEntrySize)) {
    return;
  }
  // 完整性闸门。旧写法没有这一条：采集一旦被提前收尾，落盘长度、sha 与
  // sidecar 里的 Length 全都按这次采集自己算，自洽得刚好过掉命中校验、
  // 内容校验和体检——坏条目只能坏在页面上，统计里永远是 InvalidEntries: 0。
  // Content-Length 已知时（identity 编码）拿它当独立参照，对不上就丢。
  if (capture->expected_length > 0 &&
      static_cast<long long>(body.size()) != capture->expected_length) {
    NoteInvalid();
    return;
  }
  const auto* prefix = body.data();
  if (!IsValidCacheContent(capture->url, capture->content_type, prefix,
                           std::min<size_t>(512, body.size()),
                           static_cast<int64_t>(body.size()))) {
    return;
  }
  const std::string sha = Sha256Hex(body.data(), body.size());
  if (!IsHexKey(sha)) {
    return;
  }
  const fs::path body_path = BodyPath(capture->key);
  const fs::path metadata_path = MetadataPath(capture->key);
  std::error_code ec;
  const bool exists = fs::exists(body_path, ec) &&
                      fs::exists(metadata_path, ec);
  if (exists && !RequestIsRefreshWindow()) {
    return;
  }
  CommitRequest request;
  request.url = capture->url;
  request.key = capture->key;
  request.content_type = capture->content_type;
  request.allow_origin = capture->allow_origin;
  request.expose_headers = capture->expose_headers;
  request.sha256 = sha;
  request.page = capture->page;
  request.body = std::move(body);
  request.generation = capture->generation;
  request.shared_generation = capture->shared_generation;
  request.session_epoch = capture->session_epoch;
  request.overwrite = exists;
  EnqueueCommit(std::move(request));
}

void ManagedCacheService::CancelCaptureFlights() {
  std::lock_guard<std::mutex> lock(capture_mutex_);
  for (auto& item : captures_) {
    if (auto state = item.second.lock()) {
      state->Cancel();
    }
  }
  captures_.clear();
  for (auto& item : pending_captures_) {
    item.second->Cancel();
  }
  pending_captures_.clear();
}

// 采集信号一：过滤器被释放（IO 线程）。到这里这份正文从此不再变化，可以定稿
// 了——但「能不能入库」不由这里说。tap_complete 只是过滤器自己的感觉，实测两个
// 方向都会错（见 CaptureState 上那段注释），所以它只进日志，判定看请求结束那
// 一路的字节账。
void ManagedCacheService::NoteCaptureTap(
    const std::shared_ptr<CaptureState>& capture,
    bool tap_complete) {
  if (!capture) {
    return;
  }
  capture->NoteTap(tap_complete);
  {
    std::lock_guard<std::mutex> lock(capture_mutex_);
    capture->pending_since_ms = NowMs();
    pending_captures_[capture->key] = capture;
  }
  DecideCapture(capture);
}

// 采集信号二：CEF 报请求结束。这一路才是完整性的裁判：状态必须是 UR_SUCCESS，
// 它报的 received_content_length 还要和采集到的字节对上——正文只留一截、页面却
// 收到全部（本轮的截断缺陷）在这笔账上必然露出来。两个数都进判定日志，「结束
// 回调丢了」和「服务器掐断」得分得开。
void ManagedCacheService::NoteCaptureComplete(const std::string& url,
                                              int status,
                                              int64_t received_content_length) {
  if (!enabled_.load()) {
    return;
  }
  const std::string key = CacheKey(url);
  std::shared_ptr<CaptureState> capture;
  {
    std::lock_guard<std::mutex> lock(capture_mutex_);
    const auto pending = pending_captures_.find(key);
    if (pending != pending_captures_.end()) {
      capture = pending->second;
    } else {
      // 请求结束先于过滤器收尾：状态还挂在 captures_ 上（过滤器正拿着它）。
      const auto live = captures_.find(key);
      if (live != captures_.end()) {
        capture = live->second.lock();
      }
    }
  }
  if (!capture) {
    return;
  }
  capture->NoteLoadResult(status == UR_SUCCESS, status, received_content_length);
  DecideCapture(capture);
}

void ManagedCacheService::DecideCapture(
    const std::shared_ptr<CaptureState>& capture) {
  const int decision = capture->ClaimDecision();
  if (decision < 0) {
    return;
  }
  // 每次采集定稿记一行。这条日志是「为什么这条资源没进缓存」的唯一现场证据：
  // 拒收的方向是宁可漏命中，页面照常从网络加载，用户只会觉得缓存没生效，
  // 不会留下别的痕迹。
  LogApp("托管缓存采集定稿 " + std::string(decision ? "入库" : "拒收") + " " +
         capture->url + " 采集=" + std::to_string(capture->Size()) +
         " 预期=" + std::to_string(capture->expected_length) +
         " 过滤器收尾=" + (capture->tap_complete() ? "是" : "否") +
         " 请求状态=" + std::to_string(capture->load_status()) +
         " 请求实收=" + std::to_string(capture->load_received()) +
         " 字节可比=" + (capture->wire_bytes_comparable ? "是" : "否"));
  {
    std::lock_guard<std::mutex> lock(capture_mutex_);
    const auto pending = pending_captures_.find(capture->key);
    if (pending != pending_captures_.end() && pending->second == capture) {
      pending_captures_.erase(pending);
    }
  }
  if (decision == 0) {
    capture->Cancel();
    return;
  }
  capture->MarkFinished();
  // 定稿这一路在 IO 线程上（过滤器析构 / 结束回调），算 sha 和查文件都存在
  // 阻塞风险，仍旧丢给后台回写线程。
  worker_.Post([this, state = capture] { FinishCapture(state); });
}

void ManagedCacheService::SweepPendingCaptures() {
  const int64_t now = NowMs();
  std::vector<std::shared_ptr<CaptureState>> expired;
  {
    std::lock_guard<std::mutex> lock(capture_mutex_);
    // Rejected/cancelled captures do not pass through FinishCapture. Their weak
    // entries still retain the key and control block until explicitly erased.
    for (auto it = captures_.begin(); it != captures_.end();) {
      if (it->second.expired()) {
        it = captures_.erase(it);
      } else {
        ++it;
      }
    }
    for (auto it = pending_captures_.begin(); it != pending_captures_.end();) {
      const int64_t waited = now - it->second->pending_since_ms;
      // 待决期间正文还在内存里（单条上限 123 MiB），所以不能久等：结束回调
      // 丢了就让这条过期，反正方向是「宁可漏命中，也不入库坏条目」。
      if (waited >= kPendingCaptureTimeoutMs) {
        expired.push_back(it->second);
        it = pending_captures_.erase(it);
      } else {
        ++it;
      }
    }
  }
  for (const auto& capture : expired) {
    LogApp("托管缓存采集等不到请求结束，作废 " + capture->url +
           " 采集=" + std::to_string(capture->Size()));
    capture->Cancel();
  }
}

void ManagedCacheService::EnqueueCommit(CommitRequest request) {
  worker_.Post([this, request = std::move(request)]() mutable {
    CommitOnWorker(std::move(request));
  });
}

bool ManagedCacheService::CommitOnWorker(CommitRequest request) {
  if (!enabled_.load() || shutting_down_.load()) {
    return false;
  }
  std::unique_lock<std::mutex> maintenance(maintenance_mutex_);
  HANDLE lock = AcquireDirectoryLock();
  if (lock == INVALID_HANDLE_VALUE) {
    return false;
  }
  bool ok = false;
  const fs::path body_path = BodyPath(request.key);
  const fs::path metadata_path = MetadataPath(request.key);
  std::error_code ec;
  const bool exists = fs::exists(body_path, ec) &&
                      fs::exists(metadata_path, ec);
  do {
    if (request.session_epoch != session_epoch_.load() ||
        !CheckGeneration(request.generation,
                         request.shared_generation) ||
        shutting_down_.load()) {
      break;
    }
    if (exists && !request.overwrite) {
      if (request.from_download) {
        background_merged_.fetch_add(1);
      }
      ok = true;
      break;
    }
    const ManagedCacheDiskSpace availability = CheckWriteAvailability();
    if (!availability.can_write) {
      NoteLowSpace();
      break;
    }
    if (request.body.empty() ||
        request.body.size() >
            static_cast<size_t>(kManagedCacheMaximumEntrySize)) {
      break;
    }
    if (!WriteWholeFileAtomic(body_path, request.body.data(),
                              request.body.size(), true)) {
      break;
    }
    CacheMetadata metadata;
    metadata.url = request.url;
    metadata.content_type = request.content_type;
    metadata.allow_origin = request.allow_origin;
    metadata.expose_headers = request.expose_headers;
    metadata.sha256 = request.sha256;
    metadata.stored_at = IsoNow();
    metadata.length = static_cast<int64_t>(request.body.size());
    if (!WriteMetadata(metadata_path, metadata)) {
      std::error_code remove_ec;
      fs::remove(body_path, remove_ec);
      break;
    }
    NoteWrite(metadata.length);
    if (request.prefetch) {
      prefetch_downloaded_.fetch_add(1);
    }
    if (request.dependency) {
      dependency_downloaded_.fetch_add(1);
    }
    aggregate_dirty_ = true;
    ok = true;
    // 正文已经落地，页面学习与依赖扫描都只依赖 URL/长度/哈希。
    if (!request.page.empty()) {
      ObservePageResource(request.url, metadata.length, request.sha256);
    } else {
      ObservePageResource(request.url, metadata.length, request.sha256);
    }
    if (AnyPaneActive()) {
      ObserveDependencySource(request.url, metadata.length);
    }
  } while (false);
  if (!ok && request.from_download && request.session_epoch ==
                                          session_epoch_.load()) {
    DeferRetry(request.key, 60 * 1000);
  }
  ::CloseHandle(lock);
  return ok;
}

// ---------------------------------------------------------------------------
// 后台下载
// ---------------------------------------------------------------------------

void ManagedCacheService::QueueMediaCompletion(const std::string& url) {
  if (!IsMediaUrl(url)) {
    return;
  }
  QueueBackgroundDownload(url, DownloadJob::Kind::kMedia, 0, std::string());
}

void ManagedCacheService::QueuePrefetchDownload(const std::string& url,
                                                const std::string& key,
                                                int64_t length,
                                                const std::string& sha) {
  (void)key;
  QueueBackgroundDownload(url, DownloadJob::Kind::kPrefetch, length, sha);
}

void ManagedCacheService::QueueDependencyDownload(const std::string& url) {
  QueueBackgroundDownload(url, DownloadJob::Kind::kDependency, 0,
                          std::string());
}

void ManagedCacheService::QueueBackgroundDownload(
    const std::string& url,
    DownloadJob::Kind kind,
    int64_t expected_length,
    const std::string& expected_sha) {
  if (!enabled_.load() || shutting_down_.load() ||
      !IsCacheableResourceUrl(url) || url.size() > 2048) {
    return;
  }
  if (kind == DownloadJob::Kind::kMedia && !IsMediaUrl(url)) {
    return;
  }
  if (kind == DownloadJob::Kind::kPrefetch &&
      (!page_prefetch_enabled_.load() || PageSafetyBlocked())) {
    return;
  }
  if (kind == DownloadJob::Kind::kDependency &&
      (!dependency_prefetch_enabled_.load() || PageSafetyBlocked())) {
    return;
  }
  if (!CheckWriteAvailability().can_write) {
    NoteLowSpace();
    return;
  }
  const std::string key = CacheKey(url);
  std::error_code ec;
  if (fs::exists(BodyPath(key), ec) &&
      fs::exists(MetadataPath(key), ec)) {
    return;
  }
  DownloadJob job;
  job.url = url;
  job.key = key;
  job.kind = kind;
  job.expected_length = expected_length;
  job.expected_sha = expected_sha;
  job.generation = generation_.load();
  job.shared_generation = ReadSharedGeneration();
  job.session_epoch = session_epoch_.load();
  job.page_epoch = last_page_epoch_.load();
  std::lock_guard<std::mutex> lock(download_mutex_);
  const auto retry = download_retry_.find(key);
  if (retry != download_retry_.end() && retry->second > NowMs()) {
    return;
  }
  if (!download_pending_.insert(key).second) {
    background_merged_.fetch_add(1);
    return;
  }
  if (download_pending_.size() >
      static_cast<size_t>(kManagedCachePendingDownloads)) {
    download_pending_.erase(key);
    return;
  }
  download_queue_.push_back(std::move(job));
}

void ManagedCacheService::DeferRetry(const std::string& key,
                                     int64_t delay_ms) {
  std::lock_guard<std::mutex> lock(download_mutex_);
  if (download_retry_.size() >= 512) {
    auto oldest = download_retry_.begin();
    for (auto it = download_retry_.begin(); it != download_retry_.end(); ++it) {
      if (it->second < oldest->second) {
        oldest = it;
      }
    }
    download_retry_.erase(oldest);
  }
  download_retry_[key] = NowMs() + delay_ms;
}

// DownloadClient 定义在文件末尾（它要回调本类的 FinishDownload），
// 这里只留一个工厂声明，StartDownloads 需要它。
CefRefPtr<CefURLRequestClient> MakeDownloadClient(
    ManagedCacheService* service,
    DownloadJob job,
    std::shared_ptr<LeaseHandle> lease);

void ManagedCacheService::StartDownloads() {
  if (!enabled_.load() || shutting_down_.load() ||
      background_paused_.load() || ForegroundBusy() ||
      PageSafetyBlocked()) {
    return;
  }
  // A stale queue can contain many disk hits or retries. Leave the remainder
  // for the next tick so it cannot monopolize the browser UI thread.
  constexpr int kMaxJobsPerTick = 8;
  for (int examined = 0; examined < kMaxJobsPerTick; ++examined) {
    DownloadJob job;
    {
      std::lock_guard<std::mutex> lock(download_mutex_);
      if (download_active_ > 0 || download_queue_.empty()) {
        return;
      }
      const int64_t now = NowMs();
      if (now < download_start_after_ms_) {
        return;
      }
      job = std::move(download_queue_.front());
      download_queue_.pop_front();
      const auto retry = download_retry_.find(job.key);
      if (retry != download_retry_.end() && retry->second > now) {
        download_pending_.erase(job.key);
        continue;
      }
      download_retry_.erase(job.key);
      std::error_code ec;
      if (fs::exists(BodyPath(job.key), ec) &&
          fs::exists(MetadataPath(job.key), ec)) {
        download_pending_.erase(job.key);
        background_merged_.fetch_add(1);
        continue;
      }
    }
    if (job.kind == DownloadJob::Kind::kPrefetch &&
        !IsPrefetchCurrent(job.page_epoch)) {
      std::lock_guard<std::mutex> lock(download_mutex_);
      download_pending_.erase(job.key);
      continue;
    }
    if (job.kind == DownloadJob::Kind::kDependency &&
        (!dependency_prefetch_enabled_.load() || PageSafetyBlocked())) {
      std::lock_guard<std::mutex> lock(download_mutex_);
      download_pending_.erase(job.key);
      continue;
    }
    const fs::path directory = BodyPath(job.key).parent_path();
    std::error_code ec;
    fs::create_directories(directory, ec);
    auto lease = std::make_shared<LeaseHandle>();
    fs::path lease_path = BodyPath(job.key);
    lease_path += L".download.lock";
    lease->handle = ::CreateFileW(
        lease_path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
        OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (lease->handle == INVALID_HANDLE_VALUE) {
      std::lock_guard<std::mutex> lock(download_mutex_);
      download_queue_.push_front(std::move(job));
      download_start_after_ms_ = NowMs() + 1000;
      return;
    }
    CefRefPtr<CefRequest> request = CefRequest::Create();
    request->SetURL(job.url);
    request->SetMethod("GET");
    CefRequest::HeaderMap headers;
    headers.insert(std::make_pair(CefString("Accept-Encoding"),
                                  CefString("identity")));
    request->SetHeaderMap(headers);
    CefRefPtr<CefURLRequestClient> client =
        MakeDownloadClient(this, std::move(job), std::move(lease));
    CefRefPtr<CefURLRequest> url_request = CefURLRequest::Create(
        request, client,
        nullptr);
    if (!url_request) {
      std::lock_guard<std::mutex> lock(download_mutex_);
      download_queue_.push_front(std::move(job));
      download_start_after_ms_ = NowMs() + 1000;
      return;
    }
    {
      std::lock_guard<std::mutex> lock(download_mutex_);
      download_active_ = 1;
      active_download_request_ = url_request;
    }
    return;
  }
}

void ManagedCacheService::FinishDownload(
    const DownloadJob& job,
    std::vector<uint8_t> body,
    CefRefPtr<CefResponse> response,
    bool ok,
    bool too_large,
    uint64_t session_epoch,
    std::shared_ptr<LeaseHandle> lease) {
  {
    std::lock_guard<std::mutex> lock(download_mutex_);
    download_active_ = 0;
    active_download_request_ = nullptr;
    download_pending_.erase(job.key);
  }
  if (!enabled_.load() || shutting_down_.load() ||
      session_epoch != session_epoch_.load()) {
    return;
  }
  auto defer = [&](int64_t delay_ms) {
    if (job.session_epoch == session_epoch_.load()) {
      DeferRetry(job.key, delay_ms);
    }
  };
  if (!ok || too_large || !response) {
    defer(too_large ? 30 * 60 * 1000 : 60 * 1000);
    return;
  }
  CefResponse::HeaderMap headers;
  response->GetHeaderMap(headers);
  const int status = response->GetStatus();
  if (status != 200) {
    defer(status == 404 || status == 410 ? 24 * 60 * 60 * 1000
                                        : 5 * 60 * 1000);
    return;
  }
  std::string cookie;
  if (HasHeaderValue(headers, "Set-Cookie", &cookie) && !cookie.empty()) {
    defer(5 * 60 * 1000);
    return;
  }
  std::string content_range;
  if (HasHeaderValue(headers, "Content-Range", &content_range) &&
      !content_range.empty()) {
    defer(5 * 60 * 1000);
    return;
  }
  std::string content_encoding;
  if (HasHeaderValue(headers, "Content-Encoding", &content_encoding) &&
      !content_encoding.empty()) {
    defer(5 * 60 * 1000);
    return;
  }
  if (HeaderRequestsNoStore(headers)) {
    defer(5 * 60 * 1000);
    return;
  }
  const int64_t expected = ResponseContentLength(headers);
  if (expected <= 0) {
    return;
  }
  if (job.kind != DownloadJob::Kind::kMedia &&
      expected > kManagedCacheMaximumPrefetchBytes) {
    return;
  }
  if (expected > kManagedCacheMaximumEntrySize) {
    return;
  }
  // 声明长度与实际字节数必须一致；不一致按「数据无效」重试 30 分钟，
  // 与旧版 total != expected → InvalidDataException 的分支对齐。
  if (static_cast<int64_t>(body.size()) != expected) {
    defer(30 * 60 * 1000);
    return;
  }
  if (!CheckWriteAvailability().can_write) {
    NoteLowSpace();
    return;
  }
  const std::string content_type = ResponseHeader(response, "Content-Type");
  if (!IsValidCacheContent(job.url, content_type, body.data(),
                           std::min<size_t>(512, body.size()),
                           static_cast<int64_t>(body.size()))) {
    defer(30 * 60 * 1000);
    return;
  }
  const std::string sha = Sha256Hex(body.data(), body.size());
  if (!IsHexKey(sha)) {
    defer(30 * 60 * 1000);
    return;
  }
  if (job.kind == DownloadJob::Kind::kPrefetch &&
      (static_cast<int64_t>(body.size()) != job.expected_length ||
       !EqualsNoCase(sha, job.expected_sha))) {
    defer(30 * 60 * 1000);
    return;
  }
  if (job.session_epoch != session_epoch_.load() ||
      !CheckGeneration(job.generation, job.shared_generation)) {
    return;
  }
  CommitRequest request;
  request.url = job.url;
  request.key = job.key;
  request.content_type = content_type;
  request.allow_origin = ResponseHeader(response, "Access-Control-Allow-Origin");
  request.expose_headers =
      ResponseHeader(response, "Access-Control-Expose-Headers");
  request.sha256 = sha;
  request.body = std::move(body);
  request.generation = job.generation;
  request.shared_generation = job.shared_generation;
  request.session_epoch = job.session_epoch;
  request.overwrite = false;
  request.from_download = true;
  request.prefetch = job.kind == DownloadJob::Kind::kPrefetch;
  request.dependency = job.kind == DownloadJob::Kind::kDependency;
  request.lease = std::move(lease);
  EnqueueCommit(std::move(request));
}

ManagedCacheDownloadStatistics ManagedCacheService::DownloadStatistics() {
  ManagedCacheDownloadStatistics stats;
  std::lock_guard<std::mutex> lock(download_mutex_);
  const int64_t now = NowMs();
  for (auto it = download_retry_.begin(); it != download_retry_.end();) {
    if (it->second <= now) {
      it = download_retry_.erase(it);
    } else {
      ++it;
    }
  }
  stats.manually_paused = background_paused_.load();
  stats.foreground_busy = ForegroundBusy();
  stats.pending = static_cast<int>(download_pending_.size());
  stats.active = download_active_;
  stats.downloaded_bytes = background_bytes_.load();
  stats.foreground_merged = foreground_merged_.load();
  stats.background_merged = background_merged_.load();
  stats.deferred_resources = static_cast<int>(download_retry_.size());
  return stats;
}

ManagedCachePrefetchStatistics ManagedCacheService::PrefetchStatistics() {
  ManagedCachePrefetchStatistics stats;
  stats.enabled = page_prefetch_enabled_.load();
  stats.dependency_enabled = dependency_prefetch_enabled_.load();
  stats.page = CurrentPage();
  {
    std::lock_guard<std::mutex> lock(predicted_mutex_);
    stats.predicted_page = predicted_page_;
  }
  stats.safety_paused = PageSafetyBlocked();
  {
    std::lock_guard<std::mutex> lock(pages_mutex_);
    for (const auto& page : pages_.resources) {
      stats.learned_resources += static_cast<int64_t>(page.second.size());
    }
  }
  stats.warmed_resources = prefetch_warmed_.load();
  stats.downloaded_resources = prefetch_downloaded_.load();
  stats.scanned_sources = dependency_scanned_.load();
  stats.found_resources = dependency_found_.load();
  {
    std::lock_guard<std::mutex> lock(dependency_mutex_);
    stats.pending_references =
        static_cast<int>(dependency_candidates_.size());
  }
  return stats;
}

// ---------------------------------------------------------------------------
// 调度
// ---------------------------------------------------------------------------

void ManagedCacheService::Tick() {
  if (!started_.load() || !enabled_.load() || shutting_down_.load()) {
    return;
  }
  const int64_t now = NowMs();
  static thread_local PerformanceTiming downloads("cache_start_downloads");
  static thread_local PerformanceTiming captures("cache_sweep_captures");
  downloads.Measure([this] { StartDownloads(); });
  captures.Measure([this] { SweepPendingCaptures(); });
  if (now - last_prefetch_ms_ >= 5000 &&
      !prefetch_queued_.exchange(true)) {
    last_prefetch_ms_ = now;
    worker_.Post([this] {
      RunPrefetchPlan();
      RunDependencyScan();
      prefetch_queued_.store(false);
    });
  }
  if (stats_dirty_.load() && now - last_stats_ms_ >= 2000) {
    last_stats_ms_ = now;
    worker_.Post([this] { PersistStats(); });
  }
  if (pages_dirty_.load() && now - last_pages_ms_ >= 5000) {
    last_pages_ms_ = now;
    worker_.Post([this] { PersistPages(); });
  }
}

// ---------------------------------------------------------------------------
// 目录扫描 / 体检 / 清理
// ---------------------------------------------------------------------------

HANDLE ManagedCacheService::AcquireDirectoryLock() {
  if (root_.empty()) {
    return INVALID_HANDLE_VALUE;
  }
  std::error_code ec;
  fs::create_directories(root_, ec);
  const fs::path path = root_ / kWriteLockFile;
  const int64_t deadline = NowMs() + 30 * 1000;
  for (;;) {
    HANDLE handle = ::CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0,
                                  nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                                  nullptr);
    if (handle != INVALID_HANDLE_VALUE) {
      return handle;
    }
    if (NowMs() >= deadline) {
      return INVALID_HANDLE_VALUE;
    }
    ::Sleep(50);
  }
}

void ManagedCacheService::ScanEntries(std::vector<CacheEntryInfo>* entries) {
  entries->clear();
  if (root_.empty()) {
    return;
  }
  std::error_code ec;
  fs::recursive_directory_iterator iterator(
      root_, fs::directory_options::skip_permission_denied, ec);
  const fs::recursive_directory_iterator end;
  while (!ec && iterator != end) {
    const fs::directory_entry& entry = *iterator;
    std::error_code entry_ec;
    if (entry.is_regular_file(entry_ec)) {
      const fs::path path = entry.path();
      const std::string key = path.stem().string();
      const std::string extension = LowerAscii(path.extension().string());
      if (extension == ".json" && IsHexKey(key) &&
          PathEquals(path, root_ / key.substr(0, 2) / (key + ".json"))) {
        CacheMetadata metadata;
        if (ReadMetadata(path, &metadata) &&
            IsCacheableResourceUrl(metadata.url) &&
            CacheKey(metadata.url) == key && metadata.length > 0) {
          const fs::path body = BodyPath(key);
          std::error_code size_ec;
          const int64_t size = static_cast<int64_t>(
              fs::file_size(body, size_ec));
          if (!size_ec && size == metadata.length) {
            const CacheResourceDescriptor descriptor =
                DescribeCacheResource(metadata.url, metadata.content_type);
            CacheEntryInfo info;
            info.key = key;
            info.url = metadata.url;
            info.category = descriptor.category;
            info.version = descriptor.version;
            info.length = metadata.length;
            info.last_access_ms = FileLastWriteMs(body);
            entries->push_back(std::move(info));
          }
        }
      }
    }
    iterator.increment(ec);
  }
}

ManagedCacheDashboard ManagedCacheService::Dashboard(bool refresh) {
  ManagedCacheDashboard dashboard;
  dashboard.enabled = enabled_.load();
  dashboard.session = SessionStatistics();
  dashboard.cumulative = CumulativeStatistics();
  std::vector<CacheEntryInfo> entries;
  int64_t file_count = 0;
  int64_t total_bytes = 0;
  bool need_scan = refresh;
  {
    std::lock_guard<std::mutex> lock(aggregate_mutex_);
    if (!aggregate_valid_ || aggregate_dirty_) {
      need_scan = true;
    }
    if (!need_scan) {
      entries = aggregate_entries_;
      file_count = aggregate_file_count_;
      total_bytes = aggregate_total_bytes_;
    }
  }
  if (need_scan) {
    ScanEntries(&entries);
    file_count = static_cast<int64_t>(entries.size());
    total_bytes = 0;
    for (const CacheEntryInfo& entry : entries) {
      total_bytes += entry.length;
    }
    std::lock_guard<std::mutex> lock(aggregate_mutex_);
    aggregate_entries_ = entries;
    aggregate_file_count_ = file_count;
    aggregate_total_bytes_ = total_bytes;
    aggregate_valid_ = true;
    aggregate_dirty_ = false;
  }
  const std::vector<CacheUsageGroup> categories =
      GroupCacheEntriesByCategory(entries);
  for (const CacheUsageGroup& group : categories) {
    dashboard.categories.push_back(
        ManagedCacheUsageGroup{group.name, group.file_count, group.bytes});
  }
  const std::vector<CacheUsageGroup> versions =
      GroupCacheEntriesByVersion(entries);
  for (const CacheUsageGroup& group : versions) {
    dashboard.versions.push_back(
        ManagedCacheUsageGroup{group.name, group.file_count, group.bytes});
  }
  dashboard.file_count = file_count;
  dashboard.total_bytes = total_bytes;
  dashboard.disk = CheckWriteAvailability();
  {
    std::lock_guard<std::mutex> lock(health_mutex_);
    dashboard.last_health = health_;
  }
  const MemoryCacheStatistics memory = memory_cache_.GetStatistics();
  dashboard.memory.enabled = memory.enabled;
  dashboard.memory.bytes = memory.bytes;
  dashboard.memory.limit_bytes = memory.limit_bytes;
  dashboard.memory.entries = memory.entries;
  dashboard.memory.hits = memory.hits;
  dashboard.prefetch = PrefetchStatistics();
  dashboard.downloads = DownloadStatistics();
  return dashboard;
}

// ---------------------------------------------------------------------------
// 体检 / 清空 / 版本清理
// ---------------------------------------------------------------------------

ManagedCacheHealthSnapshot ManagedCacheService::HealthCheck() {
  ManagedCacheHealthSnapshot report;
  if (root_.empty()) {
    return report;
  }
  std::lock_guard<std::mutex> maintenance(maintenance_mutex_);
  memory_cache_.Clear();
  CancelCaptureFlights();
  std::error_code ec;
  fs::create_directories(root_, ec);
  HANDLE lock = AcquireDirectoryLock();
  if (lock == INVALID_HANDLE_VALUE) {
    return report;
  }
  std::set<std::wstring> referenced;
  std::vector<fs::path> metadata_files;
  std::vector<fs::path> body_files;
  std::vector<fs::path> temporary_files;
  fs::recursive_directory_iterator iterator(
      root_, fs::directory_options::skip_permission_denied, ec);
  const fs::recursive_directory_iterator end;
  while (!ec && iterator != end) {
    const fs::directory_entry& entry = *iterator;
    std::error_code entry_ec;
    if (entry.is_regular_file(entry_ec)) {
      const std::string extension =
          LowerAscii(entry.path().extension().string());
      if (extension == ".json") {
        metadata_files.push_back(entry.path());
      } else if (extension == ".body") {
        body_files.push_back(entry.path());
      } else if (extension == ".tmp") {
        temporary_files.push_back(entry.path());
      }
    }
    iterator.increment(ec);
  }
  int64_t checked = 0;
  int64_t removed = 0;
  int64_t removed_bytes = 0;
  for (const fs::path& metadata_path : metadata_files) {
    ++checked;
    const std::string key = metadata_path.stem().string();
    const fs::path body_path = BodyPath(key);
    CacheMetadata metadata;
    bool valid = false;
    if (IsHexKey(key) &&
        PathEquals(metadata_path, MetadataPath(key)) &&
        ReadMetadata(metadata_path, &metadata) &&
        IsCacheableResourceUrl(metadata.url) &&
        CacheKey(metadata.url) == key && metadata.length > 0 &&
        IsHexDigest(metadata.sha256)) {
      std::error_code size_ec;
      const int64_t size =
          static_cast<int64_t>(fs::file_size(body_path, size_ec));
      if (!size_ec && size == metadata.length) {
        HANDLE file = ::CreateFileW(
            body_path.c_str(), GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE) {
          std::string bytes;
          bytes.resize(static_cast<size_t>(metadata.length));
          size_t read = 0;
          const bool loaded =
              ReadAt(file, 0, bytes.data(), bytes.size(), &read) &&
              read == bytes.size();
          ::CloseHandle(file);
          if (loaded) {
            const auto* prefix =
                reinterpret_cast<const uint8_t*>(bytes.data());
            valid = IsValidCacheContent(
                        metadata.url, metadata.content_type, prefix,
                        std::min<size_t>(512, bytes.size()),
                        metadata.length) &&
                    EqualsNoCase(Sha256Hex(bytes), metadata.sha256);
          }
        }
      }
    }
    if (valid) {
      referenced.insert(LowerWide(body_path.wstring()));
      continue;
    }
    int64_t body_size = 0;
    std::error_code size_ec;
    body_size = static_cast<int64_t>(fs::file_size(body_path, size_ec));
    if (size_ec) {
      body_size = 0;
    }
    std::error_code remove_ec;
    fs::remove(body_path, remove_ec);
    fs::remove(metadata_path, remove_ec);
    ++removed;
    removed_bytes += body_size;
    NoteInvalid();
  }
  for (const fs::path& body_path : body_files) {
    if (referenced.count(LowerWide(body_path.wstring())) != 0) {
      continue;
    }
    std::error_code size_ec;
    const int64_t size =
        static_cast<int64_t>(fs::file_size(body_path, size_ec));
    std::error_code remove_ec;
    fs::remove(body_path, remove_ec);
    if (!remove_ec) {
      ++removed;
      if (!size_ec) {
        removed_bytes += size;
      }
      NoteInvalid();
    }
  }
  for (const fs::path& temporary : temporary_files) {
    std::error_code size_ec;
    const int64_t size =
        static_cast<int64_t>(fs::file_size(temporary, size_ec));
    std::error_code remove_ec;
    fs::remove(temporary, remove_ec);
    if (!remove_ec) {
      ++removed;
      if (!size_ec) {
        removed_bytes += size;
      }
    }
  }
  ::CloseHandle(lock);
  report.valid = true;
  report.checked_at_ms = NowMs();
  report.checked_entries = checked;
  report.removed_entries = removed;
  report.removed_bytes = removed_bytes;
  {
    std::lock_guard<std::mutex> health_lock(health_mutex_);
    health_ = report;
  }
  aggregate_dirty_ = true;
  stats_dirty_.store(true);
  worker_.Post([this] { PersistStats(); });
  return report;
}

void ManagedCacheService::ResetPageState() {
  {
    std::lock_guard<std::mutex> lock(pages_mutex_);
    pages_ = PageModel();
    pages_.dirty = true;
  }
  pages_dirty_.store(true);
  {
    std::lock_guard<std::mutex> lock(page_state_mutex_);
    prefetch_page_ = "none";
  }
  InvalidatePrefetchPlans();
  InvalidateDependencyPlans();
}

void ManagedCacheService::Clear() {
  if (root_.empty()) {
    return;
  }
  CefRefPtr<CefURLRequest> request;
  {
    std::lock_guard<std::mutex> lock(download_mutex_);
    request = active_download_request_;
    active_download_request_ = nullptr;
    download_active_ = 0;
    download_queue_.clear();
    download_pending_.clear();
    download_retry_.clear();
  }
  if (request) {
    request->Cancel();
  }
  std::lock_guard<std::mutex> maintenance(maintenance_mutex_);
  memory_cache_.Clear();
  CancelCaptureFlights();
  std::error_code ec;
  fs::create_directories(root_, ec);
  HANDLE lock = AcquireDirectoryLock();
  if (lock == INVALID_HANDLE_VALUE) {
    return;
  }
  fs::recursive_directory_iterator iterator(
      root_, fs::directory_options::skip_permission_denied, ec);
  const fs::recursive_directory_iterator end;
  while (!ec && iterator != end) {
    const fs::directory_entry& entry = *iterator;
    std::error_code entry_ec;
    if (entry.is_regular_file(entry_ec)) {
      const std::string extension =
          LowerAscii(entry.path().extension().string());
      if (extension == ".body" || extension == ".json" ||
          extension == ".tmp") {
        std::error_code remove_ec;
        fs::remove(entry.path(), remove_ec);
      }
    }
    iterator.increment(ec);
  }
  WriteGenerationFile();
  generation_.fetch_add(1);
  ::CloseHandle(lock);
  cumulative_hits_.store(0);
  cumulative_misses_.store(0);
  cumulative_writes_.store(0);
  cumulative_bytes_written_.store(0);
  cumulative_bytes_served_.store(0);
  cumulative_invalid_.store(0);
  cumulative_low_space_.store(0);
  {
    std::lock_guard<std::mutex> health_lock(health_mutex_);
    health_ = ManagedCacheHealthSnapshot();
  }
  {
    std::lock_guard<std::mutex> aggregate_lock(aggregate_mutex_);
    aggregate_valid_ = false;
    aggregate_dirty_ = true;
  }
  ResetPageState();
  InvalidateDiskAvailability();
  stats_dirty_.store(true);
  worker_.Post([this] {
    PersistStats();
    PersistPages();
  });
}

bool ReadCleanupEntry(const fs::path& root,
                      const fs::path& metadata_path,
                      ManagedCacheCleanupEntry* out) {
  const std::string key = metadata_path.stem().string();
  if (!IsHexKey(key)) {
    return false;
  }
  const fs::path expected = root / key.substr(0, 2) / (key + ".json");
  if (!PathEquals(metadata_path, expected)) {
    return false;
  }
  const fs::path directory = root / key.substr(0, 2);
  if (IsReparsePoint(root) || IsReparsePoint(directory) ||
      IsReparsePoint(metadata_path)) {
    return false;
  }
  CacheMetadata metadata;
  if (!ReadMetadata(metadata_path, &metadata) ||
      !IsCacheableResourceUrl(metadata.url) ||
      CacheKey(metadata.url) != key || metadata.length <= 0 ||
      !IsHexDigest(metadata.sha256)) {
    return false;
  }
  const fs::path body = root / key.substr(0, 2) / (key + ".body");
  if (IsReparsePoint(body)) {
    return false;
  }
  std::error_code ec;
  const int64_t size = static_cast<int64_t>(fs::file_size(body, ec));
  if (ec || size != metadata.length) {
    return false;
  }
  const CacheResourceDescriptor descriptor =
      DescribeCacheResource(metadata.url, metadata.content_type);
  out->key = key;
  out->version = descriptor.version;
  out->length = metadata.length;
  out->sha256 = metadata.sha256;
  out->stored_at = metadata.stored_at;
  out->last_access_ms = FileLastWriteMs(body);
  return true;
}

ManagedCacheCleanupPreview ManagedCacheService::VersionPreview() {
  ManagedCacheCleanupPreview preview;
  preview.root = root_.wstring();
  if (root_.empty()) {
    return preview;
  }
  std::lock_guard<std::mutex> maintenance(maintenance_mutex_);
  HANDLE lock = AcquireDirectoryLock();
  if (lock == INVALID_HANDLE_VALUE) {
    return preview;
  }
  std::error_code ec;
  fs::recursive_directory_iterator iterator(
      root_, fs::directory_options::skip_permission_denied, ec);
  const fs::recursive_directory_iterator end;
  while (!ec && iterator != end) {
    const fs::directory_entry& entry = *iterator;
    std::error_code entry_ec;
    if (entry.is_regular_file(entry_ec)) {
      if (LowerAscii(entry.path().extension().string()) == ".json") {
        ManagedCacheCleanupEntry cleanup;
        if (ReadCleanupEntry(root_, entry.path(), &cleanup)) {
          preview.entries.push_back(std::move(cleanup));
        }
      }
    }
    iterator.increment(ec);
  }
  ::CloseHandle(lock);
  std::vector<CacheEntryInfo> infos;
  infos.reserve(preview.entries.size());
  for (const ManagedCacheCleanupEntry& entry : preview.entries) {
    CacheEntryInfo info;
    info.key = entry.key;
    info.version = entry.version;
    info.length = entry.length;
    info.last_access_ms = entry.last_access_ms;
    infos.push_back(std::move(info));
  }
  const std::vector<CacheVersionPreview> versions =
      BuildCacheVersionPreview(infos, NowMs());
  for (const CacheVersionPreview& version : versions) {
    ManagedCacheVersionInfo info;
    info.version = version.version;
    info.file_count = version.file_count;
    info.bytes = version.bytes;
    info.last_access_ms = version.last_access_ms;
    info.recommend_keep = version.recommend_keep;
    preview.versions.push_back(std::move(info));
  }
  return preview;
}

ManagedCacheCleanupResult ManagedCacheService::DeleteVersions(
    const ManagedCacheCleanupPreview& preview,
    const std::vector<std::string>& versions) {
  ManagedCacheCleanupResult result;
  if (root_.empty() ||
      LowerWide(preview.root) != LowerWide(root_.wstring())) {
    return result;
  }
  const std::set<std::string> selected(versions.begin(), versions.end());
  if (selected.empty()) {
    return result;
  }
  memory_cache_.Clear();
  CancelCaptureFlights();
  InvalidatePrefetchPlans();
  InvalidateDependencyPlans();
  std::lock_guard<std::mutex> maintenance(maintenance_mutex_);
  HANDLE lock = AcquireDirectoryLock();
  if (lock == INVALID_HANDLE_VALUE) {
    return result;
  }
  WriteGenerationFile();
  generation_.fetch_add(1);
  for (const ManagedCacheCleanupEntry& expected : preview.entries) {
    if (selected.count(expected.version) == 0) {
      continue;
    }
    const fs::path metadata_path = MetadataPath(expected.key);
    ManagedCacheCleanupEntry current;
    if (!ReadCleanupEntry(root_, metadata_path, &current) ||
        current.key != expected.key ||
        current.version != expected.version ||
        !EqualsNoCase(current.sha256, expected.sha256) ||
        current.stored_at != expected.stored_at ||
        current.length != expected.length ||
        current.last_access_ms > expected.last_access_ms) {
      ++result.skipped_files;
      continue;
    }
    const fs::path body_path = BodyPath(expected.key);
    std::error_code remove_ec;
    if (!fs::remove(body_path, remove_ec) || remove_ec) {
      if (fs::exists(body_path, remove_ec)) {
        ++result.skipped_files;
      }
      continue;
    }
    ++result.removed_files;
    result.removed_bytes += current.length;
    fs::remove(metadata_path, remove_ec);
  }
  ::CloseHandle(lock);
  {
    std::lock_guard<std::mutex> aggregate_lock(aggregate_mutex_);
    aggregate_valid_ = false;
    aggregate_dirty_ = true;
  }
  InvalidateDiskAvailability();
  return result;
}

// ---------------------------------------------------------------------------
// CEF 资源处理器
// ---------------------------------------------------------------------------

void CloseHandleIfValid(HANDLE* handle) {
  if (*handle != INVALID_HANDLE_VALUE) {
    ::CloseHandle(*handle);
    *handle = INVALID_HANDLE_VALUE;
  }
}

bool SafeHeaderValue(const std::string& value) {
  return !value.empty() && value.find('\r') == std::string::npos &&
         value.find('\n') == std::string::npos;
}

class ManagedCacheResourceHandler : public CefResourceHandler {
 public:
  explicit ManagedCacheResourceHandler(HitData hit) : hit_(std::move(hit)) {
    if (hit_.range.kind == CacheRangeKind::kPartial) {
      position_ = hit_.range.start;
      length_ = hit_.range.length;
    } else if (hit_.range.kind == CacheRangeKind::kFull) {
      position_ = 0;
      length_ = hit_.total_length;
    } else {
      position_ = 0;
      length_ = 0;
    }
  }

  ~ManagedCacheResourceHandler() override {
    CloseHandleIfValid(&hit_.body);
  }

  bool Open(CefRefPtr<CefRequest> request,
            bool& handle_request,
            CefRefPtr<CefCallback> callback) override {
    (void)request;
    (void)callback;
    handle_request = true;
    return true;
  }

  void GetResponseHeaders(CefRefPtr<CefResponse> response,
                          int64_t& response_length,
                          CefString& redirectUrl) override {
    (void)redirectUrl;
    const CacheRangeKind kind = hit_.range.kind;
    const int status = kind == CacheRangeKind::kPartial
                           ? 206
                           : (kind == CacheRangeKind::kUnsatisfiable ? 416
                                                                    : 200);
    response->SetStatus(status);
    response->SetStatusText(
        status == 206 ? "Partial Content"
                      : (status == 416 ? "Range Not Satisfiable" : "OK"));
    const size_t semicolon = hit_.content_type.find(';');
    std::string mime = semicolon == std::string::npos
                           ? hit_.content_type
                           : hit_.content_type.substr(0, semicolon);
    while (!mime.empty() && (mime.back() == ' ' || mime.back() == '\t')) {
      mime.pop_back();
    }
    if (mime.empty()) {
      mime = "application/octet-stream";
    }
    response->SetMimeType(mime);
    if (SafeHeaderValue(hit_.content_type)) {
      response->SetHeaderByName("Content-Type", hit_.content_type, true);
    }
    if (SafeHeaderValue(hit_.allow_origin)) {
      response->SetHeaderByName("Access-Control-Allow-Origin",
                                hit_.allow_origin, true);
    }
    if (SafeHeaderValue(hit_.expose_headers)) {
      response->SetHeaderByName("Access-Control-Expose-Headers",
                                hit_.expose_headers, true);
    }
    const int64_t content_length =
        kind == CacheRangeKind::kUnsatisfiable ? 0 : length_;
    response->SetHeaderByName("Content-Length",
                              std::to_string(content_length), true);
    response->SetHeaderByName("Cache-Control",
                              "public, max-age=31536000, immutable", true);
    response->SetHeaderByName("X-Grancypher-Cache", "HIT", true);
    response->SetHeaderByName("Accept-Ranges", "bytes", true);
    if (kind == CacheRangeKind::kPartial) {
      response->SetHeaderByName(
          "Content-Range",
          "bytes " + std::to_string(hit_.range.start) + "-" +
              std::to_string(hit_.range.start + hit_.range.length - 1) + "/" +
              std::to_string(hit_.total_length),
          true);
    } else if (kind == CacheRangeKind::kUnsatisfiable) {
      response->SetHeaderByName(
          "Content-Range",
          "bytes */" + std::to_string(hit_.total_length), true);
    }
    response_length = content_length;
  }

  bool Skip(int64_t bytes_to_skip,
            int64_t& bytes_skipped,
            CefRefPtr<CefResourceSkipCallback> callback) override {
    (void)callback;
    if (bytes_to_skip < 0) {
      bytes_skipped = -2;
      return false;
    }
    const int64_t remaining = length_ - (position_ - offset());
    if (bytes_to_skip > remaining) {
      bytes_to_skip = remaining;
    }
    position_ += bytes_to_skip;
    bytes_skipped = bytes_to_skip;
    return true;
  }

  bool Read(void* data_out,
            int bytes_to_read,
            int& bytes_read,
            CefRefPtr<CefResourceReadCallback> callback) override {
    (void)callback;
    if (bytes_to_read <= 0) {
      bytes_read = 0;
      return false;
    }
    const int64_t served = position_ - offset();
    if (served >= length_) {
      bytes_read = 0;
      return false;
    }
    int want = bytes_to_read;
    if (served + want > length_) {
      want = static_cast<int>(length_ - served);
    }
    if (hit_.memory) {
      if (position_ < 0 || static_cast<size_t>(position_) >
                               hit_.memory->size()) {
        bytes_read = 0;
        return false;
      }
      const size_t available = hit_.memory->size() -
                               static_cast<size_t>(position_);
      if (static_cast<size_t>(want) > available) {
        want = static_cast<int>(available);
      }
      if (want <= 0) {
        bytes_read = 0;
        return false;
      }
      std::memcpy(data_out, hit_.memory->data() + position_,
                  static_cast<size_t>(want));
      position_ += want;
      bytes_read = want;
      return true;
    }
    if (hit_.body == INVALID_HANDLE_VALUE) {
      bytes_read = -2;
      return false;
    }
    LARGE_INTEGER position;
    position.QuadPart = position_;
    if (!::SetFilePointerEx(hit_.body, position, nullptr, FILE_BEGIN)) {
      bytes_read = -2;
      return false;
    }
    DWORD got = 0;
    if (!::ReadFile(hit_.body, data_out, static_cast<DWORD>(want), &got,
                    nullptr)) {
      bytes_read = -2;
      return false;
    }
    if (got == 0) {
      bytes_read = 0;
      return false;
    }
    position_ += got;
    bytes_read = static_cast<int>(got);
    return true;
  }

  void Cancel() override { CloseHandleIfValid(&hit_.body); }

 private:
  int64_t offset() const {
    return hit_.range.kind == CacheRangeKind::kPartial ? hit_.range.start : 0;
  }

  HitData hit_;
  int64_t position_ = 0;
  int64_t length_ = 0;

  IMPLEMENT_REFCOUNTING(ManagedCacheResourceHandler);
};

// 响应正文的采集过滤器。
//
// 这里踩过一个数据销毁级的坑，注释留下来：CEF 会用**空输入缓冲**回调
// Filter()，但它**不等于正文读完了**。实测（harness/tools/
// probe_managed_cache_chunked.py）当某次回调把输出缓冲填满
// （|data_in_size| >= |data_out_size|，两者都是 64 KiB）时，CEF 紧接着会
// 再拿一个空缓冲调一次，让过滤器把剩下的输出倒干净——include/
// cef_response_filter.h 里那句「may then be called an additional time with
// an empty input buffer」说的就是这个。所以旧写法「空输入即定稿」对任何
// >= 64 KiB 的资源都会在第一个 64 KiB 处就提交：采集到的正文只是线上正文的
// 前缀，长度和 sha 又都是按这次采集自己算的，于是命中校验、内容校验、体检
// 全都放行，重放时还盖一年 immutable。第一次从网络加载页面是好的，之后
// 每次从缓存读都少一截——主页白屏、共斗卡在 READY 就是这么来的。
//
// 现在的做法：过滤器只是一个旁路，空输入不再定稿；它被释放（析构在 IO 线程，
// 正文此时已经全部追加完，也不存在「取走后还在写」的竞态）时只报告「正文定型
// 了」。定稿的另一半证据来自 OnResourceLoadComplete：状态必须是 UR_SUCCESS，
// 采集到的字节还要和它报的实收字节、以及 Content-Length 对上。为什么不能再问
// 过滤器「读完了吗」——实测 harness/tools/probe_managed_cache_chunked.py：
// 服务器半路关连接（aborted 档，600 KiB 只送完 212992）它回答「读完了」，正文
// 正好是输出缓冲整数倍（exact-multiple 档，131072）它回答「没读完」，两回都
// 只有请求结束的账是对的。
class ManagedCacheCaptureFilter : public CefResponseFilter {
 public:
  ManagedCacheCaptureFilter(ManagedCacheService* service,
                            std::shared_ptr<CaptureState> state)
      : service_(service), state_(std::move(state)) {}
  ~ManagedCacheCaptureFilter() override {
    if (!state_ || finalized_) {
      return;
    }
    finalized_ = true;
    // Content-Length 已知时，长度本身就是第二份完备性证明：正好读齐也算读完。
    const bool complete =
        end_of_stream_ ||
        (state_->expected_length > 0 && seen_ == state_->expected_length);
    // 这里只是「采集器自己觉得读完了」。服务器半路掐断连接时（探针里的
    // aborted 档），过滤器同样会收到收尾回调，所以定稿还要等
    // NoteCaptureComplete 那一路——见 ManagedCacheService::DecideCapture。
    service_->NoteCaptureTap(state_, complete);
  }

  bool InitFilter() override { return !state_->dropped(); }

  FilterStatus Filter(void* data_in,
                      size_t data_in_size,
                      size_t& data_in_read,
                      void* data_out,
                      size_t data_out_size,
                      size_t& data_out_written) override {
    data_in_read = 0;
    data_out_written = 0;
    if (data_in_size == 0) {
      // 空输入有两种：上一次把输出缓冲填满时，CEF 会再拿空缓冲调一次让这里
      // 把剩余输出倒干净（这次**不是**读完）；其余情况才是真的收尾。这里仍然
      // 回 DONE——实测 DONE 不会截断页面（后面的字节照原样放行），而回
      // NEED_MORE_DATA 会把整条响应卡住。
      if (output_filled_) {
        output_filled_ = false;
      } else {
        end_of_stream_ = true;
      }
      return RESPONSE_FILTER_DONE;
    }
    const size_t take = std::min(data_in_size, data_out_size);
    if (take == 0) {
      return RESPONSE_FILTER_NEED_MORE_DATA;
    }
    state_->Append(static_cast<const uint8_t*>(data_in), take);
    std::memcpy(data_out, data_in, take);
    data_in_read = take;
    data_out_written = take;
    seen_ += static_cast<long long>(take);
    // 填满输出缓冲（take == data_out_size）之后一定会再有一次空输入回调，
    // 那一次不是收尾。
    output_filled_ = take == data_out_size;
    return RESPONSE_FILTER_NEED_MORE_DATA;
  }

 private:
  ManagedCacheService* service_ = nullptr;
  std::shared_ptr<CaptureState> state_;
  bool finalized_ = false;
  bool output_filled_ = false;
  bool end_of_stream_ = false;
  long long seen_ = 0;

  IMPLEMENT_REFCOUNTING(ManagedCacheCaptureFilter);
};

class DownloadClient : public CefURLRequestClient {
 public:
  DownloadClient(ManagedCacheService* service,
                 DownloadJob job,
                 std::shared_ptr<LeaseHandle> lease)
      : service_(service), job_(std::move(job)), lease_(std::move(lease)) {}

  void OnRequestComplete(CefRefPtr<CefURLRequest> request) override {
    const bool ok = request && request->GetRequestStatus() == UR_SUCCESS;
    CefRefPtr<CefResponse> response = request ? request->GetResponse() : nullptr;
    service_->FinishDownload(job_, std::move(body_), response, ok, too_large_,
                             job_.session_epoch, std::move(lease_));
  }

  void OnUploadProgress(CefRefPtr<CefURLRequest> request,
                        int64_t current,
                        int64_t total) override {
    (void)request;
    (void)current;
    (void)total;
  }

  void OnDownloadProgress(CefRefPtr<CefURLRequest> request,
                          int64_t current,
                          int64_t total) override {
    (void)request;
    (void)current;
    (void)total;
  }

  void OnDownloadData(CefRefPtr<CefURLRequest> request,
                      const void* data,
                      size_t data_length) override {
    if (too_large_ || data_length == 0) {
      return;
    }
    if (body_.size() + data_length >
        static_cast<size_t>(kManagedCacheMaximumEntrySize)) {
      too_large_ = true;
      body_.clear();
      body_.shrink_to_fit();
      if (request) {
        request->Cancel();
      }
      return;
    }
    const auto* bytes = static_cast<const uint8_t*>(data);
    body_.insert(body_.end(), bytes, bytes + data_length);
    service_->background_bytes_.fetch_add(
        static_cast<int64_t>(data_length));
  }

  bool GetAuthCredentials(bool isProxy,
                          const CefString& host,
                          int port,
                          const CefString& realm,
                          const CefString& scheme,
                          CefRefPtr<CefAuthCallback> callback) override {
    (void)isProxy;
    (void)host;
    (void)port;
    (void)realm;
    (void)scheme;
    (void)callback;
    return false;
  }

 private:
  ManagedCacheService* service_ = nullptr;
  DownloadJob job_;
  std::shared_ptr<LeaseHandle> lease_;
  std::vector<uint8_t> body_;
  bool too_large_ = false;

  IMPLEMENT_REFCOUNTING(DownloadClient);
};

CefRefPtr<CefURLRequestClient> MakeDownloadClient(
    ManagedCacheService* service,
    DownloadJob job,
    std::shared_ptr<LeaseHandle> lease) {
  return new DownloadClient(service, std::move(job), std::move(lease));
}

// ---------------------------------------------------------------------------
// 公开 API
// ---------------------------------------------------------------------------

std::mutex g_api_mutex;
ManagedCacheService* g_service = nullptr;
ManagedCacheConfig g_config;

ManagedCacheService* Service() {
  std::lock_guard<std::mutex> lock(g_api_mutex);
  return g_service;
}

}  // namespace

void ConfigureManagedCache(const ManagedCacheConfig& config) {
  std::lock_guard<std::mutex> lock(g_api_mutex);
  g_config = config;
  if (g_service == nullptr) {
    g_service = new ManagedCacheService(config);
    g_service->Start();
    return;
  }
  g_service->Reconfigure(config);
}

void ShutdownManagedCache() {
  std::lock_guard<std::mutex> lock(g_api_mutex);
  if (g_service != nullptr) {
    g_service->Shutdown();
  }
}

bool IsManagedCacheConfigured() {
  std::lock_guard<std::mutex> lock(g_api_mutex);
  return g_service != nullptr && g_service->started();
}

ManagedCacheConfig CurrentManagedCacheConfig() {
  std::lock_guard<std::mutex> lock(g_api_mutex);
  return g_config;
}

void ManagedCacheTick() {
  if (ManagedCacheService* service = Service()) {
    service->Tick();
  }
}

void ObserveManagedCacheAddress(int pane, const std::string& url) {
  if (ManagedCacheService* service = Service()) {
    service->ObserveAddress(pane, url);
  }
}

void SetManagedCachePaneActive(int pane, bool active) {
  if (ManagedCacheService* service = Service()) {
    service->SetPaneActive(pane, active);
  }
}

void NoteManagedCacheNavigation(int pane, bool starting) {
  if (ManagedCacheService* service = Service()) {
    service->NoteNavigation(pane, starting);
  }
}

void NoteManagedCacheForegroundRequest() {
  if (ManagedCacheService* service = Service()) {
    service->NoteForegroundRequest();
  }
}

bool ManagedCacheShouldIntercept(CefRefPtr<CefRequest> request,
                                 std::string* url) {
  ManagedCacheService* service = Service();
  if (service == nullptr || !service->enabled() ||
      service->RequestIsRefreshWindow()) {
    return false;
  }
  if (!RequestIsEligible(request, true, url)) {
    return false;
  }
  service->NoteForegroundRequest();
  return true;
}

CefRefPtr<CefResourceHandler> CreateManagedCacheResourceHandler(
    CefRefPtr<CefRequest> request) {
  ManagedCacheService* service = Service();
  if (service == nullptr || !service->enabled() ||
      service->RequestIsRefreshWindow()) {
    return nullptr;
  }
  std::string url;
  if (!RequestIsEligible(request, true, &url)) {
    return nullptr;
  }
  HitData hit;
  bool bypass = false;
  if (!service->TryOpenHit(url, RequestHeader(request, "Range"), &hit,
                           &bypass)) {
    return nullptr;
  }
  return new ManagedCacheResourceHandler(std::move(hit));
}

CefRefPtr<CefResponseFilter> CreateManagedCacheResponseFilter(
    CefRefPtr<CefRequest> request,
    CefRefPtr<CefResponse> response) {
  ManagedCacheService* service = Service();
  // 刷新窗口里也要采集：命中被绕过了，正好用新响应覆盖旧条目。旧版
  // OnWebResourceRequested 在刷新窗口直接 return，而响应侧只在「非刷新」
  // 时才因文件已存在而跳过，语义完全一致。
  if (service == nullptr || !service->enabled() || !response) {
    return nullptr;
  }
  std::string url;
  if (!RequestIsEligible(request, true, &url)) {
    return nullptr;
  }
  CefResponse::HeaderMap headers;
  response->GetHeaderMap(headers);
  const int status = response->GetStatus();
  const std::string range = RequestHeader(request, "Range");
  const int64_t length = ResponseContentLength(headers);
  if (IsMediaUrl(url)) {
    if (status == 206 ||
        (status == 200 &&
         (!range.empty() || length > kManagedCacheMaximumEntrySize))) {
      service->QueueMediaCompletion(url);
      return nullptr;
    }
  }
  if (!range.empty() || status != 200) {
    return nullptr;
  }
  std::string cookie;
  if (HasHeaderValue(headers, "Set-Cookie", &cookie) && !cookie.empty()) {
    return nullptr;
  }
  if (length > kManagedCacheMaximumEntrySize) {
    return nullptr;
  }
  if (!service->CheckWriteAvailability().can_write) {
    service->NoteLowSpace();
    return nullptr;
  }
  const std::string key = CacheKey(url);
  std::error_code ec;
  // 已经有条目就不再采集——但**刷新窗口例外**：命中这一路已经被
  // CreateManagedCacheResourceHandler 绕开了，这里必须继续采集，新正文才能
  // 覆盖旧条目（FinishCapture 在刷新窗口里带 overwrite）。少了这个例外，
  // 「更新缓存」只是绕过 30 秒，一条坏条目永远修不掉。
  if (!service->RequestIsRefreshWindow() &&
      fs::exists(service->BodyPath(key), ec) &&
      fs::exists(service->MetadataPath(key), ec)) {
    return nullptr;
  }
  // Content-Length 说的是**线上字节**。带 Content-Encoding 时过滤器拿到的是解压
  // 后的正文，两个数没有可比性，所以这里把预期长度清零：宁可不校验，也不能把
  // 好条目判成截断（后台下载那条通道自己强制 identity，见 FinishDownload）。
  std::string encoding;
  const bool compressed = HasHeaderValue(headers, "Content-Encoding", &encoding) &&
                          !encoding.empty() && !EqualsNoCase(encoding, "identity");
  auto state = service->BeginCapture(
      url, ResponseHeader(response, "Content-Type"),
      ResponseHeader(response, "Access-Control-Allow-Origin"),
      ResponseHeader(response, "Access-Control-Expose-Headers"),
      compressed ? 0 : (length > 0 ? length : 0), compressed);
  if (!state) {
    return nullptr;
  }
  return new ManagedCacheCaptureFilter(service, std::move(state));
}

// CefResourceRequestHandler::OnResourceLoadComplete 的转发。采集的另一半证据
// 从这里来：正文在过滤器里看是齐的，也不代表传输跑完了——只有 CEF 报的结束
// 状态知道。判定只看状态，不比字节：received_content_length 的口径（压缩前后
// 是哪一个）没有稳定保证，长度对账已经由 FinishCapture 按 Content-Length 做
// 了，两套账混着用只会误伤好条目。这里把它的原值记进日志，是为了让「采集少了
// 哪一截」在现场看得见。
void NoteManagedCacheLoadComplete(CefRefPtr<CefRequest> request,
                                  cef_urlrequest_status_t status,
                                  int64_t received_content_length) {
  ManagedCacheService* service = Service();
  if (service == nullptr || !request || !service->enabled()) {
    return;
  }
  service->NoteCaptureComplete(request->GetURL().ToString(),
                               static_cast<int>(status),
                               received_content_length);
}

void BeginManagedCacheRefresh() {
  if (ManagedCacheService* service = Service()) {
    service->BeginRefresh();
  }
}

ManagedCacheDashboard GetManagedCacheDashboard(bool refresh) {
  if (ManagedCacheService* service = Service()) {
    return service->Dashboard(refresh);
  }
  return ManagedCacheDashboard();
}

ManagedCacheHealthSnapshot CheckManagedCacheHealth() {
  if (ManagedCacheService* service = Service()) {
    return service->HealthCheck();
  }
  return ManagedCacheHealthSnapshot();
}

void ClearManagedCache() {
  if (ManagedCacheService* service = Service()) {
    service->Clear();
  }
}

ManagedCacheCleanupPreview GetManagedCacheVersionPreview() {
  if (ManagedCacheService* service = Service()) {
    return service->VersionPreview();
  }
  return ManagedCacheCleanupPreview();
}

ManagedCacheCleanupResult DeleteManagedCacheVersions(
    const ManagedCacheCleanupPreview& preview,
    const std::vector<std::string>& versions) {
  if (ManagedCacheService* service = Service()) {
    return service->DeleteVersions(preview, versions);
  }
  return ManagedCacheCleanupResult();
}

std::wstring ManagedCacheRootDirectory() {
  if (ManagedCacheService* service = Service()) {
    if (service->started() && !service->RootRef().empty()) {
      return service->RootRef().wstring();
    }
  }
  return std::wstring();
}

}  // namespace grancypher
