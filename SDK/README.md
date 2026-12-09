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

## C++ 读写示例：把一张 JPEG 写入 Pack 再读回

将下面代码保存为 `pack_demo.cpp`。示例不依赖 Qt，只包含 SDK 的公开头文件。它有两个命令：

- `write <输入.jpg> <输出目录> <标签>`：读取完整 JPEG，写出 `img_<标签>.jph` 和 `img_<标签>_0001.jpd`。输出目录需已存在，标签不要与已有包重名。
- `read <索引.jph> <输出.jpg>`：打开已有 Pack，读取第一张 JPEG，保存到指定文件。对应的 `.jpd` 分卷要与 `.jph` 放在同一目录。

```cpp
#include "ImagePackApi.h"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <vector>

bool CheckSdk(IMAGEPACK_HANDLE handle, int nResult, const char* pStep)
{
    if (nResult == IMAGEPACK_OK)
        return true;

    // 先取得错误消息所需的字节数，再分配缓冲区。
    IMAGEPACK_U32 nSize = 0;
    ImagePack_GetLastError(handle, nullptr, 0, &nSize);
    std::vector<char> vecError(nSize == 0 ? 1 : nSize, '\0');
    ImagePack_GetLastError(handle, vecError.data(), nSize, nullptr);
    std::fprintf(stderr, "%s failed (%d): %s\n", pStep, nResult, vecError.data());
    return false;
}

bool WriteOne(IMAGEPACK_HANDLE writer, const char* pJpegPath,
              const char* pOutputDir, const char* pTag)
{
    // 读入已经编码好的 JPEG 字节；Append 不接收 RGB/BGR 像素。
    std::ifstream input(pJpegPath, std::ios::binary | std::ios::ate);
    std::streamoff nSize = input.tellg();
    if (nSize <= 0 || nSize > 512LL * 1024 * 1024)
    {
        std::fprintf(stderr, "Cannot open JPEG, or its size is outside 1 byte to 512 MiB\n");
        return false;
    }
    std::vector<IMAGEPACK_U8> vecJpeg(static_cast<size_t>(nSize));
    input.seekg(0);
    if (!input.read(reinterpret_cast<char*>(vecJpeg.data()), vecJpeg.size()))
    {
        std::fprintf(stderr, "Cannot read the complete JPEG\n");
        return false;
    }

    // 用示例值记录采集序号和时间；实际接入时传业务自己的值。
    const IMAGEPACK_U64 timeValue = 1700000000000ULL;
    if (!CheckSdk(writer, ImagePack_OpenWriter(writer, pOutputDir, pTag, timeValue), "OpenWriter"))
        return false;

    bool bOk = CheckSdk(writer, ImagePack_Append(writer, 0, timeValue, vecJpeg.data(),
                                               static_cast<IMAGEPACK_U32>(vecJpeg.size())), "Append");
    // Flush 将新增记录提交给 Reader。
    if (bOk)
        bOk = CheckSdk(writer, ImagePack_Flush(writer), "Flush");
    bool bClosed = CheckSdk(writer, ImagePack_Close(writer), "Close");
    return bOk && bClosed;
}

bool ReadOne(IMAGEPACK_HANDLE reader, const char* pIndexPath, const char* pOutputJpeg)
{
    if (!CheckSdk(reader, ImagePack_OpenReader(reader, pIndexPath), "OpenReader"))
        return false;

    // 先查索引 0 的 JPEG 长度，再用调用方提供的缓冲区取回原始字节。
    IMAGEPACK_U32 nSize = 0;
    IMAGEPACK_U32 nActual = 0;
    bool bOk = CheckSdk(reader, ImagePack_GetJpegSize(reader, 0, &nSize), "GetJpegSize");
    if (bOk)
    {
        std::vector<IMAGEPACK_U8> vecJpeg(nSize);
        bOk = CheckSdk(reader, ImagePack_ReadJpeg(reader, 0, vecJpeg.data(), nSize, &nActual), "ReadJpeg");
        if (bOk)
        {
            // 用实际读到的字节数保存 JPEG，并检查写入和关闭的结果。
            std::ofstream output(pOutputJpeg, std::ios::binary);
            output.write(reinterpret_cast<const char*>(vecJpeg.data()), nActual);
            output.close();
            bOk = !!output;
            if (!bOk)
                std::fprintf(stderr, "Cannot save JPEG: %s\n", pOutputJpeg);
        }
    }
    bool bClosed = CheckSdk(reader, ImagePack_Close(reader), "Close");
    return bOk && bClosed;
}

int main(int argc, char** argv)
{
    // 根据参数选择写入或读取；每次运行只创建一个 SDK handle。
    bool bWrite = argc == 5 && std::strcmp(argv[1], "write") == 0;
    bool bRead = argc == 4 && std::strcmp(argv[1], "read") == 0;
    if (!bWrite && !bRead)
    {
        std::fprintf(stderr, "Usage: pack_demo write <input.jpg> <dir> <tag>\n"
                             "       pack_demo read <index.jph> <output.jpg>\n");
        return 2;
    }
    IMAGEPACK_HANDLE handle = ImagePack_Create();
    if (!handle)
    {
        std::fprintf(stderr, "ImagePack_Create failed\n");
        return 1;
    }
    bool bOk;
    if (bWrite)
        bOk = WriteOne(handle, argv[2], argv[3], argv[4]);
    else
        bOk = ReadOne(handle, argv[2], argv[3]);
    ImagePack_Destroy(handle);
    return bOk ? 0 : 1;
}
```

### 在 Ubuntu 上编译和运行

把 `pack_demo.cpp` 和一张真实的 `test.jpg` 放在 Ubuntu SDK 解包目录（与 `libImagePack.so` 同级），运行：

```sh
g++ -std=c++11 -Iinclude pack_demo.cpp -L. -lImagePack -o pack_demo
export LD_LIBRARY_PATH="$PWD${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
out=$(mktemp -d)
./pack_demo write test.jpg "$out" demo
./pack_demo read "$out/img_demo.jph" "$out/first.jpg"
cmp test.jpg "$out/first.jpg"
```

`cmp` 无输出表示读回的 JPEG 字节与原图一致。使用其他 Ubuntu 版本时，把头文件和动态库换成在目标环境构建的版本。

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
