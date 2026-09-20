# ImagePackQtTester

这是最终统一测试程序，替代原 DiskStressDemo。

## 原则

- Pack 功能只调用 `ImagePackApi.h + ImagePack.lib + ImagePack.dll`。
- 不包含、不编译 `Core/ImagePack.cpp`。
- 测试器本身就是同事接入 DLL 的参考实现。

## 三个页面

1. **写入测试**：生命周期、OpenWriter、Append、Flush、Close。
2. **读取/校验/导出**：全部读取查询接口、JPEG 两阶段读取、三级 Verify、四种 Export Scope。
3. **压力/基准测试**：32/64/100fps、1000/5000/115200 张预设、边写边 Refresh、写后 Verify、顺序/随机读取；可选 Single JPG 作为小文件基准对照。

## 编译顺序

1. 用 VS2015 打开 `../Dll/ImagePackDll.sln`，优先编译 `x64 Release`。
2. DLL/Lib 会自动输出到 `../SDK/bin/x64/Release` 和 `../SDK/lib/x64/Release`。
3. 用 x64 Qt Kit 打开 `ImagePackQtTester.pro` 编译。


## Pack 文件命名

QtTester 使用当前正式规则：`img_<tag>.jph`，分卷为 `img_<tag>_0001.jpd`、`img_<tag>_0002.jpd`……。Reader 仍兼容旧命名包。

## 中文显示

QtTester 的界面字符串按 UTF-8 编译。`ImagePackTesterWindow.cpp` 保持 UTF-8 BOM；`ImagePackQtTester.pro` 保持 UTF-8 无 BOM（Qt 5.8 qmake 要求）。不要把 qmake 生成的本机绝对路径工程文件提交到 Git。
