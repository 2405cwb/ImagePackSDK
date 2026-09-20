# ImagePack QtTester 使用与测试指南

## 1. 文档说明

本文档用于指导 `ImagePackQtTester` 测试工具的使用，覆盖 ImagePack SDK 的主要功能验证，包括：

- Writer 写入测试
- 真实图片目录批量写入
- Reader 读取测试
- JPEG 图片预览与连续浏览
- Writer / Reader 边写边读
- 实时浏览
- Verify 三级校验
- 图片导出
- 压力与性能测试
- JPD 自动分卷验证

当前测试工具只通过以下 SDK 接口访问 ImagePack：

```text
ImagePackApi.h
ImagePack.lib
ImagePack.dll
```

QtTester 不直接编译 `Core/ImagePack.cpp`。

---

## 2. 测试前准备

### 2.1 运行环境

建议测试环境：

```text
Windows x64
Qt 5.8.0 msvc2015_64
Visual Studio / MSVC x64
ImagePack.dll 与测试程序架构一致
```

运行 `ImagePackQtTester.exe` 前，应确保 `ImagePack.dll` 位于 EXE 同目录或系统可搜索路径中。

### 2.2 准备测试图片

建议准备一个包含真实 JPEG 图片的目录：

```text
D:\ImageTest\
├─ 000001_20250616073703401_23102119.jpg
├─ 000002_20250616073703434_23102120.jpg
├─ 000003_20250616073703467_23102121.jpg
└─ ...
```

如果文件名符合：

```text
<sourceIndex>_<timeValue>_其它内容.jpg
```

QtTester 会优先解析：

```text
000001_20250616073703401_xxx.jpg

sourceIndex = 1
timeValue   = 20250616073703401
```

如果文件名无法解析，则使用界面中填写的 `sourceIndex` 和 `timeValue` 起始值，并按照写入顺序递增。

---

# 3. 写入测试

进入：

```text
写入测试
```

## 3.1 基础单张写入

推荐先完成最基础测试。

### 操作步骤

1. 选择一个新的空输出目录，例如：

```text
D:\ImagePackTest\basic
```

2. `fileTimeTag` 保持默认即可。
3. `createTimeValue` 保持默认即可。
4. 点击：

```text
OpenWriter
```

正常日志：

```text
OpenWriter ret=0
```

5. 点击：

```text
选择 JPEG
```

选择一张正常 JPEG 图片。

6. 设置：

```text
sourceIndex = 1
timeValue   = 20260827160000001
```

7. 点击：

```text
Append 1张
```

8. 点击：

```text
Flush
```

正常日志应包含：

```text
Append ret=0
Flush ret=0
```

输出目录中应生成：

```text
img_xxxxxxxxxxxxxx.jph
img_xxxxxxxxxxxxxx_0001.jpd
```

说明：

- `.jph` 为索引文件。
- `.jpd` 为 JPEG 数据文件。
- 当前规则每个 `.jpd` 最多保存 10000 张 JPEG。

---

# 4. 基础读取验证

基础写入完成后，先不要关闭 Writer，可直接测试边写边读能力。

进入：

```text
读取 / 校验 / 导出
```

## 4.1 打开 Reader

1. 点击：

```text
选择 .jph
```

选择刚才生成的：

```text
img-xxxxxxxxxxxxxx.jph
```

2. 点击：

```text
OpenReader
```

正常日志：

```text
OpenReader ret=0
```

3. 点击：

```text
GetImageCount
```

如果只写入 1 张，应返回：

```text
GetImageCount=1
```

## 4.2 检查图片元信息

设置：

```text
globalIndex = 0
```

点击：

```text
GetImageInfo
```

应看到类似：

```text
globalIndex = 0
sourceIndex = 1
timeValue   = 20260827160000001
jpdNo       = 1
jpegSize    > 0
```

## 4.3 JPEG 读取与预览

点击：

```text
ReadJpeg + 预览
```

右侧应显示刚才写入的 JPEG。

同时详细信息区域应显示：

```text
globalIndex
sourceIndex
timeValue
JPD 分卷号
JPD 文件名
dataOffset
JPEG 大小
分辨率
宽高比
索引文件名
```

---

# 5. Writer / Reader 边写边读验证

这是 ImagePack 的重要测试之一。

测试前状态：

```text
Writer 已打开
Reader 已打开
Reader 当前 imageCount = 1
```

## 操作步骤

切回写入页：

```text
sourceIndex = 2
timeValue   = 20260827160000002
```

点击：

```text
Append 1张
Flush
```

此时 Writer 已经发布第 2 张图片。

切回读取页。

先不点击 Refresh，直接：

```text
GetImageCount
```

Reader 仍可能保持旧快照：

```text
1
```

然后点击：

```text
Refresh
```

正常：

```text
Refresh ret=0
reset=0
```

再次：

```text
GetImageCount
```

应变成：

```text
2
```

再读取：

```text
globalIndex = 1
```

应得到：

```text
sourceIndex = 2
timeValue   = 20260827160000002
```

说明边写边读链路已通过：

```text
Writer Append
    ↓
Writer Flush
    ↓
发布新索引
    ↓
Reader Refresh
    ↓
看到新增记录
    ↓
ReadJpeg
```

---

# 6. 真实图片目录批量写入

进入写入页中的：

```text
真实图片目录批量写入
```

建议重新创建一个新的 Pack，便于统计。

## 操作步骤

1. Close 当前 Writer。
2. 选择新的空目录。
3. 点击 `OpenWriter`。
4. 点击：

```text
选择图片目录
```

5. 确认界面显示找到的 JPG/JPEG 数量。
6. 建议设置：

```text
Flush 间隔 = 20
```

7. 点击：

```text
目录批量 Append
```

程序会：

```text
扫描目录
→ 按文件名排序
→ 每次只读取当前 JPEG
→ 解析 sourceIndex / timeValue
→ ImagePack_Append
→ 每 N 张 Flush
→ 更新进度和速度
```

写入完成后应检查：

```text
目录图片总数
成功写入数量
读取失败数量
文件名解析数量
回退顺序值数量
数据量 MB
耗时
张/s
MB/s
```

然后关闭 Writer，再用 Reader 打开生成的 `.jph`。

执行：

```text
GetImageCount
```

结果应与成功写入图片数量一致。

建议再执行：

```text
GetFirst
GetLast
```

并预览第一张和最后一张。

---

# 7. 图片浏览器测试

QtTester 读取页右侧提供连续图片浏览功能。

## 7.1 加载列表

点击：

```text
GetImageList
```

例如：

```text
begin = 0
max   = 100
```

左侧会显示前 100 条索引记录。

## 7.2 双击预览

双击表格中的任意一行，右侧应显示对应 JPEG。

## 7.3 鼠标滚轮浏览

将鼠标放在右侧图片区域：

```text
滚轮向上 = 上一张
滚轮向下 = 下一张
```

## 7.4 键盘操作

先点击图片区域使其获得焦点：

```text
← / ↑ / PageUp     上一张
→ / ↓ / PageDown   下一张
Home               第一张
End                最后一张
```

## 7.5 浏览范围

支持：

```text
浏览整个包
浏览当前结果表
```

### 浏览整个包

按照 `globalIndex` 连续浏览整个 Pack。

### 浏览当前结果表

例如先执行：

```text
FindSource
FindTime
FindTimeRange
```

得到部分查询结果后切换：

```text
浏览当前结果表
```

此时滚轮和上一张/下一张只在当前结果中移动。

---

# 8. 实时浏览测试

实时浏览用于验证：

```text
Writer 持续 Append + Flush
          ↓
Reader 定时 Refresh
          ↓
发现新索引
          ↓
自动读取和显示 JPEG
```

## 8.1 跟随最新模式

### Reader 设置

```text
Refresh 周期 = 200 ms
显示模式     = 跟随最新（监控模式）
```

点击：

```text
开始实时浏览
```

然后回写入页持续批量 Append。

如果：

```text
Flush 间隔 = 20
```

Reader 通常会以批次增加：

```text
0
20
40
60
80
...
```

右侧图片自动跳到当前最新图片。

实时状态区域重点观察：

```text
本窗口 Writer 已提交
Reader 已看到
当前显示
待播放队列
读写延迟（帧）
最后 Refresh 时间
```

最终 Writer 停止写入且 Reader Refresh 后，应达到：

```text
Writer 已提交 = Reader 已看到
读写延迟 = 0
```

## 8.2 连续播放新增图片

设置：

```text
显示模式 = 连续播放新增图片
播放帧率 = 10 fps 或 32 fps
```

建议第一次使用 10fps，方便肉眼观察。

Reader Refresh 一次可能发现很多张，例如：

```text
20 张新增图片
```

这些图片会全部进入 FIFO 播放队列：

```text
20
19
18
17
...
0
```

图片应按 `globalIndex` 连续播放，不应直接从第 1 张跳到第 20 张。

最终：

```text
Reader 已看到 = 最终图片数
当前显示      = 最后一张
待播放队列    = 0
```

---

# 9. Verify 三级校验

QtTester 支持三级 Verify。

## 9.1 Level 0 - 结构校验

选择：

```text
0 - 结构校验
```

点击：

```text
Verify
```

主要检查：

- JPH 基本结构
- 索引数量
- JPD 分卷存在性
- dataOffset 合法性
- jpegSize 合法性
- 数据范围是否越界

正常应：

```text
ret=0
failed=-
cancelled=0
```

## 9.2 Level 1 - JPEG 标记校验

选择：

```text
1 - JPEG 标记校验
```

除结构检查外，还检查：

```text
JPEG SOI = FF D8
JPEG EOI = FF D9
```

正常应通过。

## 9.3 Level 2 - JPEG 真解码校验

选择：

```text
2 - JPEG 真解码校验 (WIC)
```

除前面的检查外，会使用 Windows WIC 真正解码 JPEG。

可发现：

- JPEG 内部损坏
- 文件截断
- 压缩数据异常
- 虽然存在 SOI/EOI，但内容无法真正解码

正常包三级 Verify 均应通过。

---

# 10. 人为损坏测试

为了确认 Verify 不是形式检查，建议复制一个测试包后人为破坏。

例如：

```text
verify_ok
→ 复制为
verify_bad
```

使用十六进制编辑器打开：

```text
img_xxxx_0001.jpd
```

找到某个 JPEG 数据区域后，在 JPEG 内部覆盖 32~64 字节为 `00`。

注意：

```text
只能覆盖字节
不能插入字节
不能删除字节
```

如果不破坏 JPEG 的 `FF D8` 和 `FF D9`，预期：

```text
Level 0  PASS
Level 1  可能 PASS
Level 2  FAIL
```

这可以证明三级 Verify 确实具备不同强度。

---

# 11. JPD 自动分卷测试

当前规则：

```text
每个 JPD 最多 10000 张 JPEG
```

推荐准备或写入：

```text
12000 张图片
```

正常应生成：

```text
img_xxxx.jph
img_xxxx_0001.jpd   10000 张
img_xxxx_0002.jpd    2000 张
```

Reader：

```text
GetImageCount = 12000
```

重点测试：

```text
globalIndex = 9999
globalIndex = 10000
```

两张均应正确读取。

该测试用于验证：

```text
自动分卷
跨分卷索引
跨 JPD 随机读取
```

---

# 12. 查询接口测试

建议逐项验证。

## GetImageInfo

按 `globalIndex` 获取图片元信息。

## GetFirst

获取第一张图片。

## GetLast

获取最后一张图片。

## GetImageList

分页获取索引，例如：

```text
begin = 100
max   = 50
```

## FindSource

按 `sourceIndex` 查询。

注意：`sourceIndex` 允许重复，因此可能返回多张。

## FindTime

按 `timeValue` 精确查询。

## FindTimeRange

按闭区间查询：

```text
[beginTimeValue, endTimeValue]
```

## FindNearestTime

查找距离目标 `timeValue` 最近的一张图片，同时返回绝对时间差。

---

# 13. Export 导出测试

支持：

```text
ALL
GlobalIndex Range
SourceIndex List
TimeValue Range
```

## ALL

导出当前 Pack 所有图片。

## GlobalIndex Range

例如：

```text
begin = 0
end   = 99
```

应导出 100 张。

## SourceIndex List

例如：

```text
1,2,3,10,20
```

导出对应 sourceIndex 的图片。

## TimeValue Range

按时间值范围导出。

导出完成后建议检查：

```text
requestedCount
exportedCount
failedCount
cancelled
```

---

# 14. 压力 / 基准测试

进入：

```text
压力 / 基准测试
```

支持：

- Pack DLL 模式
- Single JPG 文件基准
- 32fps
- 64fps
- 100fps
- 1000 张
- 5000 张
- 115200 张
- 自动 Flush
- 写入时 Reader Refresh
- 写完自动 Verify
- 顺序读取
- 随机读取

## 推荐第一组

```text
模式：Pack DLL
数量：1000
FPS：32
Flush：20
写入时 Reader Refresh：开启
自动 Verify：开启
Verify Level：2
顺序读取：开启
随机读取：1000
```

最终应看到：

```text
PASS
```

并生成：

```text
StressSummary.txt
```

## 推荐长期测试

```text
32fps
115200 张
```

对应约 1 小时模拟采集。

用于观察：

- 内存是否持续增长
- Handle 是否稳定
- Flush 是否异常
- Reader Refresh 是否持续成功
- JPD 自动分卷是否正确
- Verify 是否通过

---

# 15. 推荐完整验收顺序

建议按照以下顺序执行：

```text
1. OpenWriter
2. Append 1张
3. Flush
4. OpenReader
5. GetImageCount
6. GetImageInfo
7. ReadJpeg + 预览
8. Writer继续Append + Flush
9. Reader Refresh
10. 真实目录批量写入
11. 首尾图片读取
12. 鼠标滚轮连续浏览
13. 查询接口
14. 实时跟随最新
15. 实时连续播放
16. Verify Level 0
17. Verify Level 1
18. Verify Level 2
19. Export
20. 12000张自动分卷测试
21. 压力 / 长稳测试
```

---

# 16. 验收通过标准

一个完整 ImagePack 包建议至少满足：

```text
OpenWriter              PASS
Append                  PASS
Flush                   PASS
OpenReader              PASS
Refresh                 PASS
GetImageCount           数量正确
GetImageInfo            元信息正确
ReadJpeg                JPEG可正常解码
连续浏览                PASS
FindSource              PASS
FindTime                PASS
FindTimeRange           PASS
FindNearestTime         PASS
实时跟随最新            PASS
连续播放新增图片        PASS
Verify Level 0          PASS
Verify Level 1          PASS
Verify Level 2          PASS
Export                  PASS
10000张自动切分         PASS
跨JPD读取               PASS
压力测试                PASS
```

---

# 17. 常见问题

## 17.1 Reader 看不到 Writer 新写的图片

检查 Writer 是否执行：

```text
Flush
```

Reader 只能通过：

```text
Refresh
```

看到已经发布的新索引。

## 17.2 Append 成功但 Reader 数量不增加

常见原因：

```text
Writer 尚未 Flush
```

## 17.3 实时浏览一批一批增加

例如：

```text
20 → 40 → 60
```

属于正常现象。

如果：

```text
Flush 间隔 = 20
```

Reader 本来就是每次看到一批已发布记录。

## 17.4 Level 0 / Level 1 通过，但 Level 2 失败

说明索引和 JPEG 首尾结构可能正常，但 JPEG 实际压缩内容无法完整解码。

## 17.5 Qt 图片预览失败

如果 `ImagePack_ReadJpeg` 成功但 Qt 预览失败，应进一步执行：

```text
Verify Level 2
```

判断 JPEG 本身是否可真正解码。

---

# 18. 测试建议

功能验证和性能测试应分开。

功能验证建议使用：

```text
10~500 张真实不同 JPEG
```

分卷测试建议：

```text
12000 张以上
```

性能测试可以使用单张 JPEG 重复写入，以减少图片内容差异对结果的影响。

真实业务测试则应使用真实目录中的不同 JPEG，以验证：

```text
JPEG 大小差异
业务 sourceIndex
业务 timeValue
真实磁盘读取
索引正确性
跨分卷读取
实时浏览
```

---

**文档结束**
