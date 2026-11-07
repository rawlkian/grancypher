// Copyright 2026 Grancypher. All rights reserved.

#include "grancypher/core/localization.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <regex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace grancypher {
namespace {

struct CatalogEntry {
  const char* source;
  const char* traditional;
  const char* english;
  const char* japanese;
};

const CatalogEntry kCatalog[] = {
#include "localization_catalog.inc"
#include "localization_extra.inc"
};

const char* TranslatedText(const CatalogEntry& entry, AppLanguage language) {
  switch (language) {
    case AppLanguage::kTraditionalChinese:
      return entry.traditional;
    case AppLanguage::kEnglish:
      return entry.english;
    case AppLanguage::kJapanese:
      return entry.japanese;
    case AppLanguage::kSimplifiedChinese:
      break;
  }
  return entry.source;
}

const std::unordered_map<std::string_view, const CatalogEntry*>& Index() {
  static const auto* index = [] {
    auto* map =
        new std::unordered_map<std::string_view, const CatalogEntry*>();
    map->reserve(std::size(kCatalog));
    for (const CatalogEntry& entry : kCatalog) {
      map->emplace(entry.source, &entry);
    }
    return map;
  }();
  return *index;
}

bool IsRegexSpecial(char c) {
  switch (c) {
    case '\\':
    case '.':
    case '^':
    case '$':
    case '|':
    case '(':
    case ')':
    case '[':
    case ']':
    case '*':
    case '+':
    case '?':
    case '{':
    case '}':
      return true;
    default:
      return false;
  }
}

// 把 `前缀{0}后缀` 或 Qt 风格的 `前缀%1后缀` 变成
// `^前缀([\s\S]*?)后缀$`。`[\s\S]` 代替 `.`，等价于旧版
// RegexOptions.Singleline（值里可能带换行）。
//
// 为什么要认 `%n`：重写后的 Qt 界面用 `.arg()` 填值，状态行写的是
// 「缓存目录：%1……」。翻译时把 `%1` 当占位符捕获，译文里用 `{0}` 取回，
// 这样「已填值」和「未填值」两种输入都能得到正确结果。
std::string TemplatePattern(const std::string& source, int* placeholders) {
  std::string pattern = "^";
  *placeholders = 0;
  for (size_t i = 0; i < source.size(); ++i) {
    if (source[i] == '{') {
      size_t end = source.find('}', i + 1);
      if (end != std::string::npos && end > i + 1 &&
          std::all_of(source.begin() + i + 1, source.begin() + end,
                      [](char c) { return c >= '0' && c <= '9'; })) {
        pattern += "([\\s\\S]*?)";
        ++*placeholders;
        i = end;
        continue;
      }
    }
    if (source[i] == '%' && i + 1 < source.size() && source[i + 1] >= '1' &&
        source[i + 1] <= '9') {
      pattern += "([\\s\\S]*?)";
      ++*placeholders;
      ++i;
      continue;
    }
    if (IsRegexSpecial(source[i])) {
      pattern += '\\';
    }
    pattern += source[i];
  }
  pattern += "$";
  return pattern;
}

std::string FormatTemplate(const std::string& translated,
                           const std::smatch& match) {
  std::string out;
  for (size_t i = 0; i < translated.size(); ++i) {
    if (translated[i] == '{') {
      size_t end = translated.find('}', i + 1);
      if (end != std::string::npos && end > i + 1) {
        const std::string index = translated.substr(i + 1, end - i - 1);
        if (!index.empty() &&
            std::all_of(index.begin(), index.end(), [](char c) {
              return c >= '0' && c <= '9';
            })) {
          const size_t slot = static_cast<size_t>(std::stoul(index));
          if (slot + 1 < match.size()) {
            out += match[slot + 1].str();
            i = end;
            continue;
          }
        }
      }
    }
    out += translated[i];
  }
  return out;
}

struct MessagePattern {
  std::regex regex;
  const CatalogEntry* entry;
  // 去掉占位符后的长度，长的优先匹配（与旧版排序一致）。
  size_t literal_length;
};

const std::vector<MessagePattern>& Patterns() {
  static const auto* patterns = [] {
    auto* list = new std::vector<MessagePattern>();
    for (const CatalogEntry& entry : kCatalog) {
      const std::string_view source(entry.source);
      if (source.find('{') == std::string_view::npos &&
          source.find('%') == std::string_view::npos) {
        continue;
      }
      int placeholders = 0;
      const std::string pattern = TemplatePattern(entry.source, &placeholders);
      if (placeholders == 0) {
        continue;
      }
      try {
        list->push_back(MessagePattern{std::regex(pattern), &entry, 0});
      } catch (const std::regex_error&) {
        // 词典里出现无法编译的模板时跳过，不影响其它条目。
      }
    }
    for (MessagePattern& item : *list) {
      std::string literal(item.entry->source);
      while (true) {
        const size_t begin = literal.find('{');
        if (begin == std::string::npos) {
          break;
        }
        const size_t end = literal.find('}', begin);
        if (end == std::string::npos) {
          break;
        }
        literal.erase(begin, end - begin + 1);
      }
      item.literal_length = literal.size();
    }
    std::stable_sort(list->begin(), list->end(),
                     [](const MessagePattern& a, const MessagePattern& b) {
                       return a.literal_length > b.literal_length;
                     });
    return list;
  }();
  return *patterns;
}

}  // namespace

std::string Localize(std::string_view source, AppLanguage language) {
  if (language == AppLanguage::kSimplifiedChinese || source.empty()) {
    return std::string(source);
  }
  const auto& index = Index();
  if (const auto found = index.find(source); found != index.end()) {
    return TranslatedText(*found->second, language);
  }

  // 词典里有两种模板：旧版的 `{0}` 和重写后 Qt 的 `%1`。调用方通常传入
  // 已经填好值的文本（「已显示 3 / 8」），所以不能靠「输入里有没有占位符」
  // 来提前退出。只对超长文本（多半是用户数据）设上限。
  if (source.size() > 8192) {
    return std::string(source);
  }
  for (const MessagePattern& pattern : Patterns()) {
    std::string text(source);
    std::smatch match;
    if (!std::regex_match(text, match, pattern.regex)) {
      continue;
    }
    return FormatTemplate(TranslatedText(*pattern.entry, language), match);
  }
  return std::string(source);
}

bool HasTranslation(std::string_view source) {
  return Index().find(source) != Index().end();
}

const char* AppLanguageLocale(AppLanguage language) {
  switch (language) {
    case AppLanguage::kTraditionalChinese: return "zh-TW";
    case AppLanguage::kEnglish: return "en-US";
    case AppLanguage::kJapanese: return "ja";
    case AppLanguage::kSimplifiedChinese: return "zh-CN";
  }
  return "zh-CN";
}

const char* AppLanguageDisplayName(AppLanguage language) {
  switch (language) {
    case AppLanguage::kSimplifiedChinese:
      return "简体中文";
    case AppLanguage::kTraditionalChinese:
      return "繁體中文";
    case AppLanguage::kEnglish:
      return "English";
    case AppLanguage::kJapanese:
      return "日本語";
  }
  return "简体中文";
}

}  // namespace grancypher
