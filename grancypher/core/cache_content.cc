// Copyright 2026 Grancypher. All rights reserved.

#include "grancypher/core/cache_content.h"

#include <cctype>
#include <cstring>

#include "grancypher/core/cache_policy.h"

namespace grancypher {
namespace {

bool StartsWith(const uint8_t* value,
                size_t size,
                const uint8_t* expected,
                size_t expected_size) {
  return size >= expected_size &&
         std::memcmp(value, expected, expected_size) == 0;
}

bool StartsWithAscii(const uint8_t* value, size_t size, const char* expected) {
  const size_t expected_size = std::strlen(expected);
  return StartsWith(value, size,
                    reinterpret_cast<const uint8_t*>(expected), expected_size);
}

bool StartsWithAsciiNoCase(const uint8_t* value,
                           size_t size,
                           const char* expected) {
  const size_t expected_size = std::strlen(expected);
  if (size < expected_size) {
    return false;
  }
  for (size_t i = 0; i < expected_size; ++i) {
    if (std::tolower(static_cast<unsigned char>(value[i])) !=
        std::tolower(static_cast<unsigned char>(expected[i]))) {
      return false;
    }
  }
  return true;
}

bool ContainsAsciiNoCase(const uint8_t* value,
                         size_t size,
                         const char* needle) {
  const size_t needle_size = std::strlen(needle);
  if (needle_size == 0 || size < needle_size) {
    return false;
  }
  for (size_t i = 0; i + needle_size <= size; ++i) {
    bool match = true;
    for (size_t j = 0; j < needle_size; ++j) {
      const unsigned char left = value[i + j];
      const unsigned char right = static_cast<unsigned char>(needle[j]);
      if (std::tolower(left) != std::tolower(right)) {
        match = false;
        break;
      }
    }
    if (match) {
      return true;
    }
  }
  return false;
}

// 跳过 UTF-8 BOM 和 ASCII 空白。旧版先 decode 再 TrimStart，前缀是 UTF-8
// 时字节级处理与它等价（其余非 ASCII 字符不会被当成空白）。
size_t TextStart(const uint8_t* prefix, size_t prefix_size) {
  size_t index = 0;
  if (prefix_size >= 3 && prefix[0] == 0xEF && prefix[1] == 0xBB &&
      prefix[2] == 0xBF) {
    index = 3;
  }
  while (index < prefix_size &&
         (prefix[index] == ' ' || prefix[index] == '\t' ||
          prefix[index] == '\r' || prefix[index] == '\n')) {
    ++index;
  }
  return index;
}

bool ContainsNul(const uint8_t* value, size_t size) {
  return std::memchr(value, 0, size) != nullptr;
}

}  // namespace

bool LooksLikeHtmlDocument(const uint8_t* prefix, size_t prefix_size) {
  if (prefix == nullptr || prefix_size == 0) {
    return false;
  }
  const size_t start = TextStart(prefix, prefix_size);
  return StartsWithAsciiNoCase(prefix + start, prefix_size - start,
                               "<!doctype html") ||
         StartsWithAsciiNoCase(prefix + start, prefix_size - start, "<html");
}

bool IsValidCacheContent(const std::string& url,
                         const std::string& content_type,
                         const uint8_t* prefix,
                         size_t prefix_size,
                         int64_t length) {
  if (length <= 0 || prefix == nullptr || prefix_size == 0) {
    return false;
  }
  if (StartsWithAsciiNoCase(
          reinterpret_cast<const uint8_t*>(content_type.data()),
          content_type.size(), "text/html") ||
      StartsWithAsciiNoCase(
          reinterpret_cast<const uint8_t*>(content_type.data()),
          content_type.size(), "application/xhtml")) {
    return false;
  }

  CacheUrlParts parts;
  if (!ParseCacheUrl(url, &parts)) {
    return false;
  }
  const std::string extension = CachePathExtension(parts.path);
  if (LooksLikeHtmlDocument(prefix, prefix_size)) {
    return false;
  }

  // GBF image URLs can retain their original extension while the CDN serves
  // another image encoding. Validate the image family, not the URL suffix.
  if (extension == ".png" || extension == ".jpg" || extension == ".jpeg" ||
      extension == ".gif" || extension == ".webp") {
    static const uint8_t kMagic[] = {0x89, 0x50, 0x4E, 0x47,
                                     0x0D, 0x0A, 0x1A, 0x0A};
    static const uint8_t kJpeg[] = {0xFF, 0xD8, 0xFF};
    return StartsWith(prefix, prefix_size, kMagic, sizeof(kMagic)) ||
           StartsWith(prefix, prefix_size, kJpeg, sizeof(kJpeg)) ||
           StartsWithAscii(prefix, prefix_size, "GIF87a") ||
           StartsWithAscii(prefix, prefix_size, "GIF89a") ||
           (prefix_size >= 12 && StartsWithAscii(prefix, prefix_size, "RIFF") &&
            std::memcmp(prefix + 8, "WEBP", 4) == 0);
  }
  if (extension == ".woff") {
    return StartsWithAscii(prefix, prefix_size, "wOFF");
  }
  if (extension == ".woff2") {
    return StartsWithAscii(prefix, prefix_size, "wOF2");
  }
  if (extension == ".ttf") {
    static const uint8_t kMagic[] = {0x00, 0x01, 0x00, 0x00};
    return StartsWith(prefix, prefix_size, kMagic, sizeof(kMagic));
  }
  if (extension == ".otf") {
    return StartsWithAscii(prefix, prefix_size, "OTTO");
  }
  if (extension == ".ogg") {
    return StartsWithAscii(prefix, prefix_size, "OggS");
  }
  if (extension == ".wav") {
    return prefix_size >= 12 && StartsWithAscii(prefix, prefix_size, "RIFF") &&
           std::memcmp(prefix + 8, "WAVE", 4) == 0;
  }
  if (extension == ".webm") {
    static const uint8_t kMagic[] = {0x1A, 0x45, 0xDF, 0xA3};
    return StartsWith(prefix, prefix_size, kMagic, sizeof(kMagic));
  }
  if (extension == ".mp4" || extension == ".m4a") {
    return prefix_size >= 8 && std::memcmp(prefix + 4, "ftyp", 4) == 0;
  }
  if (extension == ".mp3") {
    return StartsWithAscii(prefix, prefix_size, "ID3") ||
           (prefix_size >= 2 && prefix[0] == 0xFF &&
            (prefix[1] & 0xE0) == 0xE0);
  }
  if (extension == ".aac") {
    return prefix_size >= 2 && prefix[0] == 0xFF &&
           (prefix[1] & 0xF6) == 0xF0;
  }
  if (extension == ".json") {
    const size_t start = TextStart(prefix, prefix_size);
    if (start >= prefix_size) {
      return false;
    }
    return prefix[start] == '{' || prefix[start] == '[';
  }
  if (extension == ".svg") {
    return ContainsAsciiNoCase(prefix, prefix_size, "<svg");
  }
  if (extension == ".js" || extension == ".mjs" || extension == ".css") {
    return !ContainsNul(prefix, prefix_size);
  }
  return false;
}

}  // namespace grancypher
