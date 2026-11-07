# GBF 缓存检查取舍（2026-11-07）

本次直接阅读下列公开项目的源码；未运行这些项目，也未据此声称已复现真实 CDN 的全部行为。

| 参考项目 | 源码中的行为 |
| --- | --- |
| [GBF Accelerator](https://github.com/Sagisawa/GBF-Accelerator/blob/main/engine/cache/validator.go) | 检查错误 HTML、图片及部分资源文件头；图片允许 URL 后缀与实际 PNG/JPEG/WebP/GIF 编码不同。 |
| [GBF Accelerator 缓存管理](https://github.com/Sagisawa/GBF-Accelerator/blob/main/engine/cache/manager.go) | 使用大小、修改时间与已验证元数据加速读取；所查缓存模块没有正文 SHA256 核验。压缩内容仍有完整流校验，不是完全无校验。 |
| [mproxy-gbf](https://github.com/mauzel/mproxy-gbf/blob/master/gbfproxy/handlers.py) | 文件存在即读取复用，无正文 SHA；README 明确提醒缺少数据校验可能造成音乐加载失败。 |
| [gbf-proxy](https://github.com/Frizz925/gbf-proxy/blob/master/server/lib/cache/MemcachedClient.go) | 所查缓存适配层通过 Memcached 读写序列化数据，设置一天过期，没有正文 SHA 校验；这不能代表整个代理的所有检查。 |

## 当前程序的决定

- 不增加每次命中或每次启动首次命中的全文 SHA 核验。正常命中继续使用元数据与文件长度检查。
- 去除图片后缀与文件头必须严格匹配的限制；只要求文件头属于支持的图片格式。HTML、无效图片头与音频冒充图片仍拒收。
- 保留采集请求成功、声明长度与实际长度一致等检查。现有 CEF 回归已证实中断和分块传输的风险，这些检查不是额外的全文扫描。
- 保留写入时生成摘要：摘要用于 sidecar、页面学习、预取与体检，直接删除会影响已有数据契约。
- 保留手动体检及后台内存预热的 SHA 检查。前者是显式诊断，后者有资源大小和总预算限制；本次没有证据支持为了性能删除它们。
- 保留 Cookie/Authorization、响应状态、Range、目录代际与原子写入保护。这些分别负责准入、分段语义和防止清理后旧任务回写，不属于全文校验开销。
- 暂不新增前台 no-store 检查；这次以核实和简化现有检查为范围，后台既有 no-store/private 检查保留。

这次修改只放宽图片格式匹配，并补充交叉格式接受、错误 HTML/非图片拒绝测试；不改变缓存文件格式和已有命中流程。
