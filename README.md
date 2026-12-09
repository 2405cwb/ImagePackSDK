# ImagePack SDK

ImagePack SDK 是一套面向 Windows x64 和 Ubuntu x86-64 的 JPEG 图像打包、索引、读取、校验与导出组件。

当前仓库采用“**核心实现 + DLL 稳定 C ABI + Qt 测试工具 + 命令行回归测试**”的结构。业务调用方只需要依赖 SDK 发布目录，不需要直接包含或编译 `Core` 源码。

> 当前公共 API 版本：**1.1.1**

---

## 1. 主要能力

- JPEG 图像顺序写入 Pack。
- `.jph` 索引文件 + `.jpd` 数据分卷。
- 自动 JPD 分卷。
- Writer / Reader 边写边读。
- Reader `Refresh` 获取 Writer 新提交的数据。
- 按全局序号、源序号、时间值查询。
- 按时间值查找最近图片。
- JPEG 两阶段读取。
- 三级 Verify 校验。
- 按多种范围批量导出 JPEG。
- Qt GUI 测试、实时浏览和压力测试。
- 命令行自动回归测试。
- Windows：VS2015 / v140 x64 Release；Ubuntu：qmake / GCC x86-64 Release。

---

## 2. 仓库结构

```text
ImagePackSDK/
├─ Core/                       # 内部 C++ 核心实现
│  ├─ ImagePack.h
│  └─ ImagePack.cpp
│
├─ Dll/                        # DLL 封装层，向外提供稳定 C ABI
│  ├─ ImagePackApi.h
│  ├─ ImagePackApi.cpp
│  ├─ ImagePackDll.sln
│  └─ ImagePackDll.vcxproj
│
├─ SDK/                        # 对外发布目录
│  ├─ include/
│  ├─ bin/
│  ├─ lib/
│  ├─ examples/
│  └─ docs/
│
├─ QtTester/                   # Qt GUI 综合测试程序
├─ RegressionTest/             # 命令行自动回归测试
├─ Samples/                    # 测试 JPEG
├─ Build_DLL_x64_Release_VS2015.bat
├─ README.md
└─ CHANGELOG.md
```

核心依赖关系：

```text
Core/ImagePack.cpp
        ↑
    仅 DLL 编译
        ↑
Dll/ImagePackApi.cpp
        ↓
ImagePack.dll + ImagePack.lib + ImagePackApi.h
        ↓
QtTester / RegressionTest / 业务程序
```

`QtTester` 和业务调用方不应直接依赖 `Core/ImagePack.h`。

---

## 3. 开发与运行环境

Windows 工具链：

```text
Windows x64
Visual Studio 2015
MSVC v140
Windows SDK 8.1
Qt 5.8.0 msvc2015_64（QtTester）
```

公共头文件针对 VS2015 做了固定宽度整数兼容处理，对外使用：

```cpp
IMAGEPACK_U8
IMAGEPACK_U32
IMAGEPACK_U64
IMAGEPACK_I32
```

避免因旧版 CRT / STL 头文件混用导致 `uint64_t`、`cstdint` 等重复声明问题。

Ubuntu 版与 Windows 版共用 SDK 公开头文件。Ubuntu 使用 Qt 5 的 qmake 生成构建规则，库本身不链接 Qt；JPEG 解码依赖 TurboJPEG。QtTester 和原 Windows 命令行回归项目继续使用原工具链。

---

## 4. 快速编译

### 4.1 编译 DLL

推荐直接运行仓库根目录：

```text
Build_DLL_x64_Release_VS2015.bat
```

脚本会：

1. 清理旧中间文件；
2. 加载 VS2015 x64 编译环境；
3. Rebuild `Dll/ImagePackDll.sln`；
4. 检查 DLL / LIB 是否成功生成。

成功后主要输出：

```text
SDK/bin/x64/Release/ImagePack.dll
SDK/lib/x64/Release/ImagePack.lib
```

也可以使用 VS2015 手工打开：

```text
Dll/ImagePackDll.sln
```

选择：

```text
Release | x64
```

进行编译。

### 4.2 编译 Ubuntu 动态库

在目标 Ubuntu x86-64 环境的软件包管理器中安装 `build-essential`、`qt5-qmake` 和 `libturbojpeg0-dev`，然后在仓库根目录执行：

```sh
sh Build_Linux_Release.sh
```

库和版本链接生成到 `SDK/lib/linux-x64/ubuntu-<版本>/Release/`。发布时保留 `libImagePack.so*` 的符号链接；已在 Ubuntu 24.04 验证，部署到较旧版本时应在部署目标版本上重建并验证。

---

## 5. QtTester 编译

1. 先编译 `ImagePack.dll`。
2. 使用 Qt 5.8.0 `msvc2015_64` Kit。
3. 打开：

```text
QtTester/ImagePackQtTester.pro
```

4. 执行 qmake / build。
5. 确保运行目录能够找到 `ImagePack.dll`。

QtTester 只调用公开 DLL API，不直接编译 Core，实现方式可以作为业务侧接入参考。

---

## 6. Pack 文件组成

一个 Pack 由：

```text
1 个 .jph 索引文件
N 个 .jpd JPEG 数据分卷
```

组成。

### 当前仓库代码实际写出的文件名

Writer 当前生成：

```text
img_<tag>.jph
img_<tag>_0001.jpd
img_<tag>_0002.jpd
img_<tag>_0003.jpd
...
```

例如：

```text
img_20260827134520.jph
img_20260827134520_0001.jpd
img_20260827134520_0002.jpd
```

### Reader 兼容旧命名

当前 Reader 同时兼容：

```text
img-<tag>.jph
0001-img-<tag>.jpd
0002-img-<tag>.jpd
...
```

Reader 会根据索引文件命名风格优先寻找对应 JPD，并在首选文件不存在时尝试另一种兼容命名。

> README 以当前 `main` 分支代码实际行为为准。修改文件命名规则时，应同步修改 Core、测试程序和文档。

---

## 7. 写入流程

典型生命周期：

```text
ImagePack_Create
    ↓
ImagePack_OpenWriter
    ↓
ImagePack_Append
    ↓
ImagePack_Append
    ↓
ImagePack_Flush
    ↓
ImagePack_Close
    ↓
ImagePack_Destroy
```

主要接口：

```cpp
ImagePack_OpenWriter(...)
ImagePack_Append(...)
ImagePack_Flush(...)
ImagePack_Close(...)
```

`Append` 接收已经编码好的 JPEG 数据，SDK 不负责从原始 RGB/BGR 图像执行 JPEG 编码。

Writer 会在写入过程中维护索引记录和数据分卷。

---

## 8. 读取流程

典型读取流程：

```text
ImagePack_Create
    ↓
ImagePack_OpenReader
    ↓
ImagePack_GetImageCount
    ↓
ImagePack_GetImageInfo
    ↓
ImagePack_GetJpegSize
    ↓
ImagePack_ReadJpeg
    ↓
ImagePack_Close
    ↓
ImagePack_Destroy
```

JPEG 使用两阶段读取：

```cpp
IMAGEPACK_U32 jpegSize = 0;
ImagePack_GetJpegSize(handle, index, &jpegSize);

// 调用方按 jpegSize 分配 buffer

ImagePack_ReadJpeg(
    handle,
    index,
    buffer,
    jpegSize,
    &actualSize);
```

这样 DLL 不需要跨模块分配或释放调用方内存。

---

## 9. Reader 查询能力

当前公开 API 支持：

```text
GetPackInfo
GetImageCount
GetImageInfo
GetFirstImageInfo
GetLastImageInfo
GetImageList
FindBySourceIndex
FindByTimeValue
FindByTimeRange
FindNearestByTimeValue
GetJpegSize
ReadJpeg
```

其中：

### globalIndex

Pack 内部连续序号：

```text
0, 1, 2, 3 ...
```

### sourceIndex

由业务写入，可用于保存原始采集序号。

### timeValue

由业务写入，可用于保存采集时间或业务时间值。

`FindNearestByTimeValue` 当前实现为 O(N) 扫描，适合浏览和时间定位；如果需要百万级高频查询，建议业务层增加缓存或额外索引。

---

## 10. Writer / Reader 边写边读

ImagePack 支持 Writer 写入过程中 Reader 打开同一个 Pack。

基本过程：

```text
Writer Append
    ↓
Writer Flush
    ↓
发布已提交索引
    ↓
Reader Refresh
    ↓
Reader 获取新快照
```

Writer 未 `Flush` 的数据不应视为已经对 Reader 正式可见。

Reader 使用：

```cpp
ImagePack_Refresh(handle, &wasReset);
```

刷新当前读取快照。

该机制适合实时采集、实时预览和边采边看场景。

---

## 11. Verify 三级校验

### Level 0：结构校验

```text
IMAGEPACK_API_VERIFY_STRUCTURE
```

主要验证：

- JPH / JPD 基本结构；
- 索引记录；
- 数据分卷；
- offset / size；
- 数据范围。

### Level 1：JPEG Marker 校验

```text
IMAGEPACK_API_VERIFY_JPEG_MARKER
```

在结构校验基础上进一步检查 JPEG SOI / EOI。

### Level 2：JPEG 真解码校验

```text
IMAGEPACK_API_VERIFY_JPEG_DECODE
```

Windows 使用 WIC、Ubuntu 使用 TurboJPEG 完整解码 JPEG，可发现仅靠首尾 Marker 无法发现的 JPEG 内部损坏。

---

## 12. 图片导出

支持四种导出范围：

```text
IMAGEPACK_API_EXPORT_ALL
IMAGEPACK_API_EXPORT_GLOBAL_INDEX_RANGE
IMAGEPACK_API_EXPORT_SOURCE_INDEX_LIST
IMAGEPACK_API_EXPORT_TIME_RANGE
```

导出文件名当前为：

```text
<globalIndex>_<sourceIndex>_<timeValue>.jpg
```

SDK 默认拒绝覆盖已经存在的同名目标文件。

---

## 13. 错误处理

绝大多数 API：

```text
成功：IMAGEPACK_OK = 0
失败：负数错误码
```

常见错误：

```text
IMAGEPACK_E_INVALID_ARGUMENT
IMAGEPACK_E_INVALID_HANDLE
IMAGEPACK_E_NOT_OPEN
IMAGEPACK_E_WRONG_MODE
IMAGEPACK_E_OPEN_FAILED
IMAGEPACK_E_READ_FAILED
IMAGEPACK_E_WRITE_FAILED
IMAGEPACK_E_BUFFER_TOO_SMALL
IMAGEPACK_E_INDEX_OUT_OF_RANGE
IMAGEPACK_E_VERIFY_FAILED
IMAGEPACK_E_EXPORT_FAILED
IMAGEPACK_E_CANCELLED
IMAGEPACK_E_INTERNAL
```

获取详细错误信息：

```cpp
ImagePack_GetLastError(...)
```

所有 `const char*` 路径参数按 **UTF-8** 传入。

---

## 14. 压力与性能测试记录

以下为历史实测结果，测试 JPEG 约 **330579 bytes/张**，32 fps 写入预设。实际性能会受磁盘、CPU、缓存状态和测试目录位置影响。

| 数量 | 写入耗时 | 平均写入 | Pack 文件数 | Verify | 顺序读取 | 随机读取 |
|---:|---:|---:|---:|---:|---:|---:|
| 1,000 | 31.234 s | 32.02 img/s | 2 | PASS | 8474.58 img/s / 2671.73 MB/s | 8695.65 img/s / 2741.43 MB/s |
| 5,000 | 156.248 s | 32.00 img/s | 2 | PASS | 5586.59 img/s / 1761.26 MB/s | 4694.84 img/s / 1480.12 MB/s |
| 115,200 | 3600.026 s | 32.00 img/s | 13 | PASS | 1172.08 img/s / 369.51 MB/s | 749.06 img/s / 236.15 MB/s |

115200 张对应约 32 fps 连续运行 1 小时。

上述结果说明当前 Pack 方案能够稳定维持目标写入帧率，并支持写后校验、顺序读取和随机读取。

---

## 15. QtTester 主要测试能力

QtTester 当前覆盖：

```text
Writer 生命周期
单张 JPEG 写入
真实目录批量写入
Reader 打开
GetImageCount / GetImageInfo
JPEG 预览
滚轮连续浏览
查询结果浏览
Writer / Reader 边写边读
实时 Refresh
跟随最新
新增图片连续播放
Verify Level 0 / 1 / 2
Export
自动分卷
32 / 64 / 100 fps 压力测试
顺序读取
随机读取
Single JPG 小文件性能对照
```

详细使用方式见：

```text
QtTester/ImagePack_QtTester_使用测试指南.md
```

---

## 16. 对外发布建议

两端共用 `SDK/include/ImagePackApi.h`，Pack 文件格式一致。Windows 发布内容：

```text
SDK/include/ImagePackApi.h
SDK/bin/x64/Release/ImagePack.dll
SDK/lib/x64/Release/ImagePack.lib
SDK/examples/ImagePackSdkExample.cpp
SDK/docs/
SDK/README.md
```

Windows 离线交付 Ubuntu SDK 时，将 Linux `.tar.gz` 随源码 ZIP 一起发送，不直接压缩散装 `.so` 符号链接。文件位置和解压方式见 [SDK 离线交付说明](SDK/README.md#从-windows-离线交付)。

调用方不需要：

```text
Core/
Dll/ImagePackApi.cpp
Core/ImagePack.cpp
```

除非需要参与 SDK 本身维护。

---

## 17. 接口稳定性原则

当前 SDK 通过 C ABI 隔离 Core 实现。

DLL 边界尽量只使用：

```text
整数
POD 结构体
调用方分配的 buffer
IMAGEPACK_HANDLE
const char* UTF-8 路径
```

不在 DLL 边界直接暴露：

```text
std::string
std::vector
Qt 类型
C++ 类对象
```

这样可以减少 VS / CRT / Qt 版本变化对业务调用方的影响，也便于后续在不改变核心调用方式的情况下继续扩展内部实现。

---

## 18. 相关文档

```text
README.md
CHANGELOG.md
SDK/README.md
QtTester/README.md
QtTester/ImagePack_QtTester_使用测试指南.md
Dll/图像Pack包模式文件格式及SDK接口说明_V3.2.docx
```

---

## 19. 当前维护建议

修改 SDK 时建议优先遵守：

1. 不随意破坏现有 C ABI。
2. 新增接口优先追加，不修改既有函数含义。
3. 文件格式变更必须同步考虑旧包兼容。
4. Core 修改后必须重新执行 RegressionTest。
5. 发布前执行 QtTester 的读取、Verify、Export 和压力测试。
6. 文档描述必须与 `main` 分支实际代码保持一致。
