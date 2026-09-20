# Changelog

## 1.1.1 后续修订 - 2026-08-28

- 正式 Pack 命名调整为 `img_<tag>.jph` + `img_<tag>_0001.jpd`，四位分卷序号移到末尾，连接符统一为下划线。
- Writer 只生成新命名；Reader 根据索引名称优先读取同风格分卷，并在首选分卷不存在时兼容另一种命名。
- 修复 QtTester 中文界面/日志/悬浮提示乱码；清理 qmake/VS 生成的本机绝对路径文件与重复 #Uxxxx 文档名。

## 1.1.1 - 2026-08-27

- 正式 Pack 命名定稿为 `img-<tag>.jph` + `0001-img-<tag>.jpd`。

- 修复 VS2015/v140 下 `<cstdint>` / `uint64_t` 重复声明导致的级联编译错误。
- MSVC 下 Core 与 SDK API 不再直接依赖 `<stdint.h>`，改用自有固定宽度类型。
- 保持文件格式字段位宽和 DLL ABI 底层位宽不变。
- DLL/RegressionTest 工程去除对新工具集 `/std` / conformance 开关的依赖。
- 补齐 DLL 输出目录预创建逻辑。
- 源码统一为 UTF-8 BOM。
