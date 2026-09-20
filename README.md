# ImagePack SDK Final

本版本已删除独立的 `DiskStressDemo`。最终结构只保留一套核心实现和一套统一 Qt 测试程序。

## 目录

- `Core/`：内部 C++ 核心实现，仅 DLL 工程直接编译。**不给普通调用方直接依赖。**
- `Dll/`：`ImagePack.dll` 封装工程，稳定 C ABI，VS2015/v140。
- `QtTester/`：唯一 GUI 测试程序，只调用 DLL；包含写入、读取、Verify、Export、压力/基准测试。
- `RegressionTest/`：命令行自动回归程序，只调用 DLL。
- `SDK/`：给同事的发布目录。编译 DLL 后自动生成 bin/lib。
- `Samples/`：测试 JPEG。

## 最重要的依赖关系

```text
Core/ImagePack.cpp
        ↑ 仅 Dll 工程编译
Dll/ImagePackApi.cpp
        ↓
ImagePack.dll + ImagePack.lib + ImagePackApi.h
        ↓
QtTester / RegressionTest / 同事程序
```

`QtTester`、`RegressionTest` **没有** `#include "ImagePack.h"`，也不会编译 `ImagePack.cpp`。


## VS2015/v140 兼容修复（API 1.1.1）

本版针对 VS2015 编译时 `cstdint` / `uint64_t` 重复声明问题做了兼容处理：

- Core 和 DLL 公共头在 MSVC 下不再直接包含 `<stdint.h>`。
- SDK 对外改用 `IMAGEPACK_U8 / IMAGEPACK_U32 / IMAGEPACK_U64 / IMAGEPACK_I32` 固定宽度类型。
- 二进制布局和 DLL ABI 对应的底层位宽不变。
- DLL 工程仍使用 `v140 + Windows SDK 8.1`，不强制 `/std:c++14` 等新工具集开关。
- 源码统一保存为带 BOM 的 UTF-8，VS2015 可直接识别中文注释。

如果替换旧目录后错误列表仍显示旧的 `uint64_t` / `cstdint` 报错，请先执行“清理解决方案”，关闭 VS 后删除 `Dll/obj` 再重新打开编译。

## 编译顺序

1. 最省事：双击根目录 `Build_DLL_x64_Release_VS2015.bat`；或者用 VS2015 打开 `Dll/ImagePackDll.sln`。
2. 选择 `x64 + Release` 编译。
3. 生成：
   - `SDK/bin/x64/Release/ImagePack.dll`
   - `SDK/lib/x64/Release/ImagePack.lib`
4. 使用 x64 Qt Kit 打开 `QtTester/ImagePackQtTester.pro` 编译测试器。
5. 可选：VS2015 打开 `RegressionTest/ImagePackRegressionTest.sln` 编译命令行回归程序。

## QtTester

三个页面：

- 写入测试：Create/Destroy、状态、OpenWriter、Append、Flush、Close。
- 读取/校验/导出：所有读取查询、NearestTime、JPEG 两阶段读取、三级 Verify、四种 Export Scope。
- 压力/基准：32/64/100fps、1 小时 115200 张、边写边 Refresh、写后 Verify、顺序/随机读取，以及 Single JPG 小文件基准对照。

## 发布给同事

通常只需要提供：

- `SDK/include/ImagePackApi.h`
- `SDK/bin/x64/Release/ImagePack.dll`
- `SDK/lib/x64/Release/ImagePack.lib`（MSVC 静态导入链接时需要）
- `SDK/examples/ImagePackSdkExample.cpp`
- `SDK/docs/ImagePack_FileFormat_and_SDK_Interface_V3_1.docx`

## 图片包命名规则

当前正式命名规则固定为：

```text
img_20260827134520.jph
img_20260827134520_0001.jpd
img_20260827134520_0002.jpd
img_20260827134520_0003.jpd
```

规则：
- 所有连接符统一使用 `_`。
- `.jpd` 的四位分卷编号放在文件名末尾，从 `0001` 开始。
- Writer 只生成新命名；Reader 兼容旧命名 `img-<tag>.jph` + `0001-img-<tag>.jpd`。

## 中文编码约定

- `QtTester/ImagePackTesterWindow.cpp` 使用 MSVC `execution_character_set("utf-8")`，保证 Qt 界面、日志和悬浮提示中的中文按 UTF-8 显示。
- C/C++ 源码与头文件使用 UTF-8 BOM，兼容 VS2015 对中文源码/注释的识别。
- `ImagePackQtTester.pro` 必须保存为 UTF-8 **无 BOM**，兼容 Qt 5.8 qmake。
- Markdown/文本说明使用标准 UTF-8 无 BOM。
- QtTester 只以 `.pro` 为源工程；qmake 生成的 `.vcxproj/.user/.qtvscr/.qmake.stash` 不纳入版本库，避免写入本机绝对路径或中文路径乱码。
