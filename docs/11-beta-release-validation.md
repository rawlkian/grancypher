# 1.0.0 内测版发行验证

## 检查范围

- 简体中文、繁體中文、English、日本語词典的完整性、重复键和占位符一致性。
- 全部宿主 C++ 界面文件中的固定文案、欢迎引导的 Label/Button 辅助函数，以及启动错误提示。
- 四语言设置页；关于、书签管理、图标管理、扩展管理、账户管理、新建书签窗口。
- 欢迎引导的四个步骤；连续切换语言时的下拉选项、辅助功能名称、动态错误及用户资料保护。
- 环境报告的标题、摘要、检查名称、建议和固定标签。技术标识与 JSON 字段名保持固定。
- 安装向导的中、繁、英、日文案及新插画。

用户自定义名称、路径、网页内容、扩展自带文案及内部诊断日志不作为应用界面词典条目处理。

## 可重复执行的入口

- `python harness/tools/check_ui_localization.py`：全宿主静态覆盖及词典校验。
- `./harness/build_and_test.ps1`：核心单元测试。
- `python harness/tools/probe_language_ui.py`：四语言设置页；需要 Git Bash 的 OpenSSL 在 PATH 中。
- `python harness/tools/probe_release_languages.py`：四语言独立窗口与账户菜单，使用隔离资料目录。
- `python harness/tools/probe_welcome_languages.py`：四语言欢迎引导。
- `harness/tools/probe_ui_language_switch.cc`：Qt 独立语言切换验证，使用主程序构建后的 localization 对象文件链接。
- `probe_portable_package.py` / `probe_installer_package.py`：发行包完整性与独立启动测试。

## 素材

安装侧栏使用内置 ImageGen 生成的新图。素材、风格参考及完整提示词见 `packaging/assets/ARTWORK.md`。主程序首次启动插画保持原文件。

## 旧版通知

旧版只访问 `/releases/latest`，忽略 GitHub 预发布版本，并仅接受完全匹配的自动更新附件名。因此 1.0.0 保持预发布标记，另用无附件的 `v0.5.7` 正式条目传递升级通知；旧版操作会打开发布说明，不会下载更新包。通知明确要求完整下载并重新安装。
