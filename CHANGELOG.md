# Changelog

本文记录 ImagePack SDK 的主要功能、兼容性和文档变化。

---

## Ubuntu SDK 支持 - 2026-12-09

- 主工程新增 Ubuntu x86-64 构建，Windows 和 Ubuntu 共用 C API 与打包逻辑；Ubuntu 支持读写、刷新、查询、校验和导出，使用 TurboJPEG 完整解码 JPEG。
- C API 保持 1.1.1，现有 .jph / .jpd 文件不需迁移。关闭后复用 Writer handle 时新包从首卷、零计数开始。Ubuntu 发布时保留动态库版本链接并安装 TurboJPEG 运行库。
- VS2015 工具集 Release x64 和 Ubuntu 24.04 x86-64 Release 构建通过；覆盖 Windows 与 Ubuntu 双向读写、10,001 帧分卷、Flush/Refresh、Writer 复用、JPEG 解码校验和 Ubuntu 中文路径。旧版 Ubuntu 需在目标环境重建并验证。

---

## 文档整理 - 2026-09-20

本次仅整理 Markdown 文档，不提升 SDK API 版本。

- 重构根目录 `README.md`，补充项目架构、编译、接入、Reader/Writer、Verify、Export 和发布说明。
- 补充实际压力测试结果。
- 明确当前 `main` 分支 Writer 实际命名：
  - `img_<tag>.jph`
  - `img_<tag>_0001.jpd`
- 明确 Reader 兼容旧命名：
  - `img-<tag>.jph`
  - `0001-img-<tag>.jpd`
- 更新 `SDK/README.md`，使其更适合作为调用方接入说明。
- 更新 `QtTester/README.md` 和 QtTester 使用测试指南。
- 文档以当前仓库代码实际行为为准。

---

## 1.1.1 后续修订 - 2026-08-28

- Writer 正式命名调整为：
  - `img_<tag>.jph`
  - `img_<tag>_0001.jpd`
- Reader 根据索引名称优先读取同风格分卷，并在首选分卷不存在时兼容另一种命名。
- 修复 QtTester 中文界面、日志和悬浮提示乱码。
- 清理 qmake / Visual Studio 生成的本机绝对路径文件。
- 清理重复或异常编码的文档文件名。

---

## 1.1.1 - 2026-08-27

- 修复 VS2015 / v140 下 `<cstdint>` / `uint64_t` 重复声明导致的级联编译问题。
- MSVC 下 Core 与 SDK 公共 API 不再直接依赖 `<stdint.h>`。
- 对外使用：
  - `IMAGEPACK_U8`
  - `IMAGEPACK_U32`
  - `IMAGEPACK_U64`
  - `IMAGEPACK_I32`
- 保持文件格式字段位宽和 DLL ABI 底层位宽不变。
- DLL / RegressionTest 去除对新工具集 `/std` / conformance 开关的依赖。
- 补齐 DLL 输出目录预创建逻辑。
- C/C++ 源码统一按 VS2015 可识别的 UTF-8 BOM 保存。
