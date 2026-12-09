# ImagePack SDK 发布目录

调用方不需要 `Core` 源码。

## Windows x64 Release

```text
include/ImagePackApi.h
bin/x64/Release/ImagePack.dll
lib/x64/Release/ImagePack.lib
examples/ImagePackSdkExample.cpp
docs/ImagePack_FileFormat_and_SDK_Interface_V3_1.docx
```

所有 `const char*` 路径参数按 UTF-8 传入。DLL 边界只使用 C ABI、整数、POD 结构体、调用方 buffer 和 `IMAGEPACK_HANDLE`。

## Ubuntu x86-64 Release

在仓库根目录执行 `sh Build_Linux_Release.sh`。使用同一个 `include/ImagePackApi.h`，将
`lib/linux-x64/ubuntu-<版本>/Release/` 中的 `libImagePack.so*` 连同符号链接一起交付。
调用方链接 `-lImagePack`；部署时让动态加载器能够找到 `libImagePack.so.1` 及系统的
`libturbojpeg.so.0`。不要只复制无版本的链接文件。

类库读取及写入同一版本的 .jph / .jpd 文件；不需要迁移既有 Pack。当前验证环境为 Ubuntu 24.04
x86-64；较旧的 Ubuntu 应使用对应目标环境重新构建并验证，不直接复用 24.04 的二进制库。

### 从 Windows 离线交付

把 `lib/linux-x64/ubuntu-24.04/Release/ImagePackSDK-1.1.1-ubuntu-24.04-x86_64.tar.gz`
随源码 ZIP 一起发送。Windows 压缩工具可能会对散装 `libImagePack.so*` 符号链接报 1920；
不要依赖这些散装文件。接收方将内层 `.tar.gz` 放到 Ubuntu 上执行：

```sh
tar -xzf ImagePackSDK-1.1.1-ubuntu-24.04-x86_64.tar.gz
```

解压后，头文件位于 `include/`，动态库和版本链接位于解压目录。只需使用 SDK 时，无需连接 Git 仓库。

## 固定宽度整数类型

为避免 VS2015/v140 的 CRT/STL 头文件混用冲突，公共头使用 `IMAGEPACK_U8 / IMAGEPACK_U32 / IMAGEPACK_U64 / IMAGEPACK_I32`。调用方请直接使用这些类型或与之等宽的自身类型。


## Pack 文件命名

当前 SDK 只使用以下正式命名：

```text
img_<tag>.jph
img_<tag>_0001.jpd
img_<tag>_0002.jpd
```

Writer 只生成上述新命名；Reader 仍兼容旧命名 `img-<tag>.jph`、`0001-img-<tag>.jpd`。
