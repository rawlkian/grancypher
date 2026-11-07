// Copyright 2026 Grancypher. All rights reserved.
//
// cache_content 单测：写入前必须能挡住 HTML 错误页与伪装内容。

#include "grancypher/core/cache_content.h"

#include <cstdint>
#include <string>
#include <vector>

#include "testing/gtest/include/gtest/gtest.h"

namespace grancypher {
namespace {

bool Valid(const std::string& extension,
           const std::string& content_type,
           const std::string& prefix) {
  const std::string url = "https://cdn.example.com/assets/123456/a" + extension;
  return IsValidCacheContent(
      url, content_type, reinterpret_cast<const uint8_t*>(prefix.data()),
      prefix.size(), static_cast<int64_t>(prefix.size()));
}

TEST(CacheContentTest, RejectsEmptyAndHtml) {
  EXPECT_FALSE(IsValidCacheContent("https://x/a.png", "image/png", nullptr, 0,
                                   0));
  EXPECT_TRUE(LooksLikeHtmlDocument(
      reinterpret_cast<const uint8_t*>("<!DOCTYPE html><html>"), 21));
  EXPECT_FALSE(
      Valid(".png", "image/png", "<!doctype html><html></html>"));
  EXPECT_FALSE(Valid(".js", "text/html", "var a = 1;"));
  EXPECT_FALSE(Valid(".js", "application/xhtml+xml", "var a = 1;"));
  EXPECT_FALSE(Valid(".json", "application/json", "  <html>"));
}

TEST(CacheContentTest, AcceptsMatchingMagicBytes) {
  EXPECT_TRUE(Valid(".png", "image/png",
                    std::string("\x89PNG\r\n\x1a\n", 8) + "body"));
  EXPECT_TRUE(Valid(".jpg", "image/jpeg",
                    std::string("\xff\xd8\xff\xe0", 4)));
  EXPECT_TRUE(Valid(".gif", "image/gif", "GIF89a..."));
  EXPECT_TRUE(Valid(".webp", "image/webp",
                    std::string("RIFF\0\0\0\0WEBP", 12)));
  EXPECT_TRUE(Valid(".woff", "font/woff", "wOFF...."));
  EXPECT_TRUE(Valid(".woff2", "font/woff2", "wOF2...."));
  EXPECT_TRUE(Valid(".ttf", "font/ttf", std::string("\0\1\0\0", 4)));
  EXPECT_TRUE(Valid(".otf", "font/otf", "OTTO...."));
  EXPECT_TRUE(Valid(".ogg", "audio/ogg", "OggS...."));
  EXPECT_TRUE(Valid(".wav", "audio/wav", std::string("RIFF\0\0\0\0WAVE", 12)));
  EXPECT_TRUE(Valid(".webm", "video/webm",
                    std::string("\x1a\x45\xdf\xa3", 4)));
  EXPECT_TRUE(Valid(".mp4", "video/mp4",
                    std::string("\0\0\0\x18" "ftypmp42", 12)));
  EXPECT_TRUE(Valid(".m4a", "audio/mp4",
                    std::string("\0\0\0\x18" "ftypM4A ", 12)));
  EXPECT_TRUE(Valid(".mp3", "audio/mpeg", "ID3...."));
  EXPECT_TRUE(Valid(".mp3", "audio/mpeg", std::string("\xff\xfb", 2)));
  EXPECT_TRUE(Valid(".aac", "audio/aac", std::string("\xff\xf1", 2)));
  EXPECT_TRUE(Valid(".json", "application/json", "\xef\xbb\xbf [1,2]"));
  EXPECT_TRUE(Valid(".svg", "image/svg+xml", "<?xml?><SVG></SVG>"));
  EXPECT_TRUE(Valid(".js", "text/javascript", "var a = 1;"));
  EXPECT_TRUE(Valid(".css", "text/css", "body{}"));
}

TEST(CacheContentTest, RejectsMismatchedContent) {
  EXPECT_FALSE(Valid(".png", "image/png", "not an image"));
  EXPECT_FALSE(Valid(".jpg", "image/jpeg", "\xff\xd8"));
  EXPECT_FALSE(Valid(".webp", "image/webp", std::string("RIFF\0\0\0\0WAVE", 12)));
  EXPECT_FALSE(Valid(".mp4", "video/mp4", "not a video"));
  EXPECT_FALSE(Valid(".json", "application/json", "var a = 1;"));
  EXPECT_FALSE(Valid(".svg", "image/svg+xml", "no vector here"));
  EXPECT_FALSE(Valid(".js", "text/javascript",
                     std::string("var a = 1;\0", 11)));
  EXPECT_FALSE(Valid(".txt", "text/plain", "hello"));
}

TEST(CacheContentTest, AcceptsCdnImageEncodingDifferentFromUrlExtension) {
  for (const char* extension : {".png", ".jpg", ".jpeg", ".gif", ".webp"}) {
    EXPECT_TRUE(Valid(extension, "image/jpeg",
                      std::string("\xff\xd8\xff\xe0", 4)));
    EXPECT_TRUE(Valid(extension, "image/webp",
                      std::string("RIFF\0\0\0\0WEBP", 12)));
    EXPECT_TRUE(Valid(extension, "image/png", "\x89PNG\r\n\x1a\n"));
    EXPECT_TRUE(Valid(extension, "image/gif", "GIF89a..."));
    EXPECT_FALSE(Valid(extension, "text/html", "<html>error</html>"));
    EXPECT_FALSE(Valid(extension, "image/png",
                       std::string("RIFF\0\0\0\0WAVE", 12)));
  }
}

TEST(CacheContentTest, RequiresParsableAbsoluteUrl) {
  const uint8_t png[] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
  EXPECT_FALSE(IsValidCacheContent("not a url", "image/png", png,
                                   sizeof(png), 8));
}

}  // namespace
}  // namespace grancypher
