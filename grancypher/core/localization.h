// Copyright 2026 Grancypher. All rights reserved.
//
// 四语言（J5）：简体中文原文 → 繁体中文 / English / 日本語。
//
// 词典逐条来自旧版 `Services/LocalizationCatalog.cs`（731 条，自动生成到
// `localization_catalog.inc`），键是界面上的简体中文原文。旧版的规则是
// 「查不到就显示原文」，这里保持一致——所以未收录的文案不会变成空白。
//
// 带 `{0}` 的状态消息也按旧版处理：先用模板匹配，再把捕获到的值填回
// 目标语言的模板。旧版在「失败：」模板里还会翻译捕获值，本模块不做，
// 捕获值（路径、名称、错误文本）原样保留更安全。

#ifndef GRANCYPHER_CORE_LOCALIZATION_H_
#define GRANCYPHER_CORE_LOCALIZATION_H_

#include <string>
#include <string_view>

#include "grancypher/core/app_settings.h"

namespace grancypher {

// 简体中文直接返回原文；其余语言查词典，查不到返回原文。
std::string Localize(std::string_view source, AppLanguage language);

// 词典里是否有这条原文的译文（用于自检/统计）。
bool HasTranslation(std::string_view source);

// 设置下拉里显示的语言名（本身不参与翻译）。
const char* AppLanguageDisplayName(AppLanguage language);
const char* AppLanguageLocale(AppLanguage language);

}  // namespace grancypher

#endif  // GRANCYPHER_CORE_LOCALIZATION_H_
