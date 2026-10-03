# 更新验证

`dotnet run --project tests/UpdateProbe/UpdateProbe.csproj` 验证版本比较、更新资源选择、架构/安装方式匹配、摘要与长度校验、ZIP 路径和用户数据保护。

追加 `-- --live` 会读取公开 Release、下载现有免安装包并校验、解压到临时目录，不更改当前程序。

构建后运行 `tests/UpdateProbe/Test-ApplyUpdate.ps1`，在隔离临时目录验证免安装版替换、备份、Unicode 账户重启和文件占用失败后的回滚。不运行真实安装包。
