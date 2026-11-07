// Copyright 2026 Grancypher. All rights reserved.

#include "grancypher/core/cache_dependency.h"

#include <cctype>
#include <functional>
#include <memory>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#include "base/json/json_reader.h"
#include "base/values.h"

#include "grancypher/core/cache_policy.h"

namespace grancypher {
namespace {

bool StartsWithNoCase(const std::string& text, const char* prefix) {
  size_t index = 0;
  for (; prefix[index] != '\0'; ++index) {
    if (index >= text.size() ||
        std::tolower(static_cast<unsigned char>(text[index])) !=
            std::tolower(static_cast<unsigned char>(prefix[index]))) {
      return false;
    }
  }
  return true;
}

std::string LowerAscii(const std::string& text) {
  std::string out;
  out.reserve(text.size());
  for (char c : text) {
    out.push_back((c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a')
                                         : c);
  }
  return out;
}

std::string Authority(const CacheUrlParts& parts) {
  std::string authority;
  if (!parts.userinfo.empty()) {
    authority += parts.userinfo;
    authority += '@';
  }
  authority += parts.host;
  if (parts.port != 0) {
    authority += ':';
    authority += std::to_string(parts.port);
  }
  return authority;
}

std::string Serialize(const CacheUrlParts& parts) {
  std::string url = parts.scheme + "://" + Authority(parts) + parts.path;
  if (!parts.query.empty()) {
    url += '?';
    url += parts.query;
  }
  if (!parts.fragment.empty()) {
    url += '#';
    url += parts.fragment;
  }
  return url;
}

std::string NormalizePath(const std::string& path) {
  const bool absolute = !path.empty() && path[0] == '/';
  const bool trailing = !path.empty() && path.back() == '/';
  std::vector<std::string> stack;
  size_t begin = 0;
  while (begin <= path.size()) {
    const size_t end = path.find('/', begin);
    const std::string segment =
        path.substr(begin, end == std::string::npos ? std::string::npos
                                                    : end - begin);
    if (segment.empty() || segment == ".") {
      // 跳过空段与当前目录。
    } else if (segment == "..") {
      if (!stack.empty()) {
        stack.pop_back();
      }
    } else {
      stack.push_back(segment);
    }
    if (end == std::string::npos) {
      break;
    }
    begin = end + 1;
  }
  std::string out = absolute ? "/" : "";
  for (size_t i = 0; i < stack.size(); ++i) {
    if (i != 0) {
      out += '/';
    }
    out += stack[i];
  }
  if (trailing && !out.empty() && out.back() != '/') {
    out += '/';
  }
  return out;
}

std::string DirectoryOf(const std::string& path) {
  const size_t slash = path.rfind('/');
  if (slash == std::string::npos) {
    return "/";
  }
  return path.substr(0, slash + 1);
}

// 把 |literal| 解析成绝对地址。失败返回空串。
std::string ResolveUrl(const CacheUrlParts& source,
                       const std::string& literal) {
  std::string raw;
  if (StartsWithNoCase(literal, "https://") ||
      StartsWithNoCase(literal, "http://")) {
    raw = literal;
  } else if (literal.size() >= 2 && literal[0] == '/' &&
             literal[1] == '/') {
    raw = source.scheme + ":" + literal;
  } else if (!literal.empty() && literal[0] == '/') {
    raw = source.scheme + "://" + Authority(source) + literal;
  } else if (!literal.empty() && literal[0] == '?') {
    raw = source.scheme + "://" + Authority(source) + source.path + literal;
  } else {
    raw = source.scheme + "://" + Authority(source) +
          DirectoryOf(source.path) + literal;
  }
  CacheUrlParts target;
  if (!ParseCacheUrl(raw, &target)) {
    return std::string();
  }
  target.path = NormalizePath(target.path);
  std::string resolved = Serialize(target);
  if (!IsCacheableResourceUrl(resolved) && target.query.empty() &&
      target.host == source.host && !source.query.empty()) {
    resolved += '?';
    resolved += source.query;
  }
  return resolved;
}

bool HasForbiddenLiteralCharacter(const std::string& literal) {
  if (literal.empty() || literal.size() > 2048) {
    return true;
  }
  for (char c : literal) {
    const unsigned char byte = static_cast<unsigned char>(c);
    if (c == '\\' || c == '$' || c == '#' || std::isspace(byte) != 0 ||
        byte < 0x20) {
      return true;
    }
  }
  return false;
}

}  // namespace

bool IsCacheDependencySource(const std::string& url) {
  if (url.size() > 2048 || !IsCacheableResourceUrl(url)) {
    return false;
  }
  CacheUrlParts parts;
  if (!ParseCacheUrl(url, &parts) || !parts.default_port ||
      !parts.userinfo.empty() || !parts.fragment.empty()) {
    return false;
  }
  const std::string extension = CachePathExtension(parts.path);
  return extension == ".js" || extension == ".mjs" || extension == ".json";
}

std::vector<std::string> ExtractCacheDependencies(const std::string& source_url,
                                                  const std::string& text) {
  std::vector<std::string> result;
  if (text.size() > static_cast<size_t>(kMaximumCacheDependencySourceBytes) ||
      !IsCacheDependencySource(source_url)) {
    return result;
  }
  CacheUrlParts source;
  if (!ParseCacheUrl(source_url, &source)) {
    return result;
  }
  const std::string source_version = DescribeCacheResource(source_url).version;
  std::unordered_set<std::string> seen;

  const auto add = [&](const std::string& literal) {
    if (result.size() >= kMaximumCacheDependencyReferences ||
        HasForbiddenLiteralCharacter(literal)) {
      return;
    }
    const std::string target = ResolveUrl(source, literal);
    if (target.empty()) {
      return;
    }
    CacheUrlParts parts;
    if (!ParseCacheUrl(target, &parts) || !parts.default_port ||
        !parts.userinfo.empty() || !parts.fragment.empty()) {
      return;
    }
    if (!IsCacheableResourceUrl(target)) {
      return;
    }
    const CacheResourceDescriptor descriptor = DescribeCacheResource(target);
    if (descriptor.category == "audio" || descriptor.category == "video" ||
        descriptor.version != source_version || target == source_url) {
      return;
    }
    if (seen.insert(target).second) {
      result.push_back(target);
    }
  };

  if (LowerAscii(CachePathExtension(source.path)) == ".json") {
    auto parsed = base::JSONReader::Read(text, base::JSON_PARSE_RFC);
    if (!parsed.has_value()) {
      return result;
    }
    // 显式深度上限，避免恶意/损坏的深层 JSON 把栈打爆。
    std::function<void(const base::Value&, int)> visit =
        [&](const base::Value& value, int depth) {
          if (depth > 32 || result.size() >= kMaximumCacheDependencyReferences) {
            return;
          }
          if (value.is_string()) {
            add(value.GetString());
          } else if (value.is_list()) {
            for (const base::Value& item : value.GetList()) {
              visit(item, depth + 1);
            }
          } else if (value.is_dict()) {
            for (const auto& entry : value.GetDict()) {
              visit(entry.second, depth + 1);
            }
          }
        };
    visit(parsed.value(), 0);
    return result;
  }

  char previous_token = '\0';
  const auto next_token = [&text](size_t offset) {
    while (offset < text.size()) {
      if (std::isspace(static_cast<unsigned char>(text[offset])) != 0) {
        ++offset;
        continue;
      }
      if (offset + 1 < text.size() && text[offset] == '/' &&
          text[offset + 1] == '/') {
        while (offset < text.size() && text[offset] != '\n') {
          ++offset;
        }
        continue;
      }
      if (offset + 1 < text.size() && text[offset] == '/' &&
          text[offset + 1] == '*') {
        const size_t end = text.find("*/", offset + 2);
        if (end == std::string::npos) {
          return text.size();
        }
        offset = end + 2;
        continue;
      }
      break;
    }
    return offset;
  };

  for (size_t i = 0;
       i < text.size() && result.size() < kMaximumCacheDependencyReferences;
       ++i) {
    if (text[i] == '/' && i + 1 < text.size() && text[i + 1] == '/') {
      while (i < text.size() && text[i] != '\n') {
        ++i;
      }
      continue;
    }
    if (text[i] == '/' && i + 1 < text.size() && text[i + 1] == '*') {
      const size_t end = text.find("*/", i + 2);
      if (end == std::string::npos) {
        break;
      }
      i = end + 1;
      continue;
    }
    // 模板字符串可能含表达式：整段忽略。
    if (text[i] == '`') {
      for (++i; i < text.size() && text[i] != '`'; ++i) {
        if (text[i] == '\\') {
          ++i;
        }
      }
      previous_token = '`';
      continue;
    }
    if (text[i] != '\'' && text[i] != '"') {
      if (std::isspace(static_cast<unsigned char>(text[i])) == 0) {
        previous_token = text[i];
      }
      continue;
    }
    const char quote = text[i];
    std::string literal;
    bool valid = true;
    for (++i; i < text.size() && text[i] != quote; ++i) {
      char c = text[i];
      if (c == '\\') {
        if (++i >= text.size()) {
          valid = false;
          break;
        }
        c = text[i];
        if (c != '/' && c != '\'' && c != '"') {
          valid = false;
        }
      }
      if (literal.size() < 2049) {
        literal.push_back(c);
      } else {
        valid = false;
      }
    }
    const size_t after = next_token(i + 1);
    if (valid && i < text.size() && previous_token != '+' &&
        !(after < text.size() && text[after] == '+')) {
      add(literal);
    }
    previous_token = quote;
  }
  return result;
}

}  // namespace grancypher
