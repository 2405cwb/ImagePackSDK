#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QImage>
#include <QMainWindow>
#include <QString>
#include <vector>
#include <deque>

#include "ImagePackApi.h"

/*
 * ImagePackTesterWindow
 * ---------------------
 * ImagePack.dll 的图形化接口/回归测试窗口。
 * 注意：该类只依赖公开 SDK API，不直接包含 Core/ImagePack.h，
 * 因此它可以模拟同事拿到 DLL + LIB + ImagePackApi.h 后的真实接入方式。
 */

class QCheckBox;
class QEvent;
class QComboBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QProgressDialog;
class QPushButton;
class QSpinBox;
class QTableWidget;
class QTextEdit;
class QTimer;

class ImagePackTesterWindow : public QMainWindow
{
public:
    /// 构造测试主窗口：创建写/读 DLL 句柄、初始化实时浏览与压力测试定时器，并完成界面构建。
    ImagePackTesterWindow();
    /// 析构测试窗口：停止所有定时器，关闭并销毁 Writer/Reader/压力测试句柄，避免 DLL 资源泄漏。
    ~ImagePackTesterWindow();

protected:
    /// 统一处理图片预览区的鼠标滚轮、键盘翻页以及窗口尺寸变化，实现连续浏览和自动适应窗口。
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    /// 创建“写入测试”页面：组装 Writer 生命周期、单张/批量/目录写入、Flush 与状态日志等控件。
    QWidget* CreateWritePage();
    /// 创建“读取/校验/导出”页面：组装查询、图片浏览、实时浏览、Verify 与 Export 等控件。
    QWidget* CreateReadPage();
    /// 创建“压力/基准测试”页面：配置写入规模、帧率、Flush 周期、实时读取、Verify 和读性能测试参数。
    QWidget* CreateStressPage();
    /// 创建主界面及 Tab 页，并显示当前 DLL SDK 版本。
    void CreateUi();

    /// 向指定日志框追加带毫秒时间戳的日志，便于定位接口调用顺序和耗时。
    void Log(QTextEdit* edit, const QString& text);
    /// 通过两阶段调用 ImagePack_GetLastError 获取 DLL 最近一次 UTF-8 错误文本。
    QString LastError(IMAGEPACK_HANDLE handle) const;
    /// 把 DLL 返回码转换为可读的 UTF-8 中文/英文说明。
    QString ResultText(int result) const;
    /// 把输入框文本解析为 IMAGEPACK_U64；解析失败时直接写日志并返回 false。
    bool ParseU64(QLineEdit* edit, IMAGEPACK_U64& value, const QString& name, QTextEdit* log);
    /// 解析逗号分隔的 sourceIndex 列表，供按 sourceIndex 批量导出等接口使用。
    bool ParseSourceList(const QString& text, std::vector<IMAGEPACK_U64>& values, QTextEdit* log);
    /// 把 IMAGEPACK_API_IMAGE_INFO 列表填充到结果表格，并保留 globalIndex 作为后续预览/浏览依据。
    void FillTable(const std::vector<IMAGEPACK_API_IMAGE_INFO>& values);
    /// 按 globalIndex 完成“查元信息→查 JPEG 大小→读取 JPEG→Qt 解码→更新预览与详细信息”的完整读取链路。
    void Preview(IMAGEPACK_U64 globalIndex, bool writeLog = true);
    /// 浏览上一张图片；实际跳转规则由当前浏览范围（整个包/当前结果表）决定。
    void BrowsePrevious();
    /// 浏览下一张图片；实际跳转规则由当前浏览范围（整个包/当前结果表）决定。
    void BrowseNext();
    /// 根据相对步长计算目标 globalIndex 并预览，实现按钮、滚轮和键盘的统一翻页逻辑。
    void BrowseRelative(int delta);
    /// 按预览控件尺寸等比例缩放当前 QImage，保证不拉伸、不裁剪。
    void FitPreviewImage();
    /// 清空当前图片、位置、详细信息及相关浏览状态。
    void ClearPreview();
    /// 根据当前图片索引和 Qt 解码结果刷新详细信息面板，包括业务索引、时间、分卷、偏移、大小、分辨率等。
    void UpdatePreviewInfo(const IMAGEPACK_API_IMAGE_INFO& info, const QImage& image, IMAGEPACK_U32 actualBytes);
    /// 当预览切换时同步选中结果表中对应 globalIndex 的行，保证表格与图片视图联动。
    void SyncPreviewTableSelection(IMAGEPACK_U64 globalIndex);
    /// 在“浏览当前结果表”模式下，从当前表格位置按 delta 找到上一/下一条记录的 globalIndex。
    bool GetTableBrowseTarget(int delta, IMAGEPACK_U64& target) const;
    /// 尝试把常见 yyyyMMddHHmmsszzz 数字时间格式化为易读时间；无法识别时保留原值。
    QString FormatTimeValue(IMAGEPACK_U64 value) const;
    /// 根据当前 .jph 名称和 datFileNumber 推导正式 JPD 分卷显示名称。
    QString DataFileDisplayName(const IMAGEPACK_API_IMAGE_INFO& info) const;
    /// 查询 Writer 的打开状态、模式和当前图片数，并刷新写入页状态栏。
    void UpdateWriteStatus();
    /// 查询 Reader 的打开状态、模式和当前快照图片数，并刷新读取页状态栏。
    void UpdateReadStatus();

    // 写入页
    /// 显式关闭/销毁旧 Writer 句柄并重新 ImagePack_Create，用于测试 DLL 生命周期接口。
    void RecreateWriterHandle();
    /// 调用 ImagePack_GetOpenMode / ImagePack_IsOpen 显示 Writer 当前状态。
    void ShowWriterState();
    /// 显示 Writer 句柄最近一次 DLL 错误文本。
    void ShowWriterLastError();
    /// 弹出目录选择框，选择新 ImagePack 的输出目录。
    void SelectWriteDir();
    /// 选择单张 JPEG，供单张/重复写入测试使用。
    void SelectJpeg();
    /// 选择真实图片目录并统计可写入的 JPG/JPEG 数量。
    void SelectImageDirectory();
    /// 调用 ImagePack_OpenWriter 创建新的 .jph/.jpd 图片包写入会话，并记录本窗口 Writer 的索引路径。
    void OpenWriter();
    /// 读取当前测试 JPEG，并调用一次 ImagePack_Append 写入 sourceIndex/timeValue 和 JPEG 数据。
    void AppendOne();
    /// 使用同一 JPEG 连续调用 ImagePack_Append，主要用于快速功能或纯写入性能测试。
    void AppendBatch();
    /// 遍历真实图片目录，逐张读取不同 JPEG，解析业务索引/时间并 Append；按设定周期 Flush，同时统计进度和吞吐。
    void AppendDirectory();
    /// 调用 ImagePack_Flush：把当前写入数据刷盘并发布索引，使独立 Reader 在 Refresh 后可见。
    void FlushWriter();
    /// 调用 ImagePack_Close 正常结束 Writer；写模式会完成最后一次提交/刷盘。
    void CloseWriter();

    // 读取页
    /// 关闭并销毁旧 Reader 后重新创建句柄，同时停止实时浏览，保证读取测试状态干净。
    void RecreateReaderHandle();
    /// 显示 Reader 当前是否打开及打开模式。
    void ShowReaderState();
    /// 显示 Reader 最近一次 DLL 错误文本。
    void ShowReaderLastError();
    /// 选择待读取的 .jph 索引文件。
    void SelectIndex();
    /// 调用 ImagePack_OpenReader 建立读取快照，并初始化浏览/实时读取状态。
    void OpenReader();
    /// 手动调用 ImagePack_Refresh 获取 Writer 最新已发布索引，并刷新当前图片数量。
    void RefreshReader();
    /// 调用 ImagePack_GetPackInfo 获取包级元信息，如创建时间、图像数和 JPD 分卷数。
    void PackInfo();
    /// 调用 ImagePack_GetImageCount 获取 Reader 当前快照中的图片数量。
    void ReadCount();
    /// 按指定 globalIndex 获取一条图片元信息并显示在结果表。
    void GetInfo();
    /// 获取当前快照第一张图片的元信息。
    void GetFirst();
    /// 获取当前快照最后一张图片的元信息，常用于实时场景快速定位最新帧。
    void GetLast();
    /// 从 beginGlobalIndex 开始分页获取最多 maxCount 条图片元信息。
    void GetList();
    /// 按 sourceIndex 查询全部匹配图片元信息。
    void FindSource();
    /// 按 timeValue 精确查询全部匹配图片元信息。
    void FindTime();
    /// 按 [beginTimeValue, endTimeValue] 闭区间查询图片元信息。
    void FindTimeRange();
    /// 查询与目标 timeValue 最接近的一张图片，并同时返回绝对时间差。
    void FindNearestTime();
    /// 查询指定 globalIndex 的 JPEG 字节数，用于测试两阶段读取接口。
    void GetJpegSize();
    /// 读取 globalIndex 输入框指定的 JPEG，并复用 Preview 完成解码和显示。
    void ReadJpeg();
    /// 按界面选择的校验级别调用 ImagePack_Verify，执行结构/JPEG 标记/JPEG 解码校验并显示报告。
    void Verify();
    /// 选择批量导出 JPEG 的目标目录。
    void SelectExportDir();
    /// 根据 ALL/GlobalRange/SourceList/TimeRange 构建导出请求并调用 ImagePack_ExportImages。
    void Export();
    /// 停止实时浏览并关闭 Reader，清理读取预览状态。
    void CloseReader();

    // 实时浏览 / 边写边读
    /// 启动边写边读：校验 Reader 状态，记录当前快照作为基线，并启动周期 Refresh；可选择跟随最新或连续播放新增图片。
    void StartRealtimeBrowse();
    /// 停止实时 Refresh 和连续播放定时器，清空待播放队列并恢复按钮状态。
    void StopRealtimeBrowse();
    /// 实时浏览核心：周期 Refresh Reader，检测 reset/新增记录；跟随模式显示最新帧，连续模式把新增 globalIndex 依次加入播放队列。
    void RealtimeRefreshTick();
    /// 连续播放模式的播放节拍：从 FIFO 队列取出下一 globalIndex 并显示，确保 Refresh 批量发现的新帧不会被跳过。
    void RealtimePlayTick();
    /// 刷新实时浏览状态卡片：Writer 已提交、Reader 已看到、当前显示、待播放队列和读写延迟帧数。
    void UpdateRealtimeStatus();
    /// 停止实时 Refresh/播放定时器，清空播放队列和计数，恢复实时浏览控件初始状态。
    void ResetRealtimeState();
    /// 比较 Reader 当前 .jph 与本窗口 Writer 正在写入的 .jph 是否为同一文件，用于计算实时读写延迟。
    bool IsCurrentReaderSameAsWriter() const;
    /// 根据设定 FPS 计算连续播放定时器的毫秒间隔，并保证最小 1ms。
    int RealtimePlayIntervalMs() const;

    // 压力/基准页
    /// 选择压力测试输出根目录。
    void SelectStressOutputDir();
    /// 选择压力测试使用的 JPEG 样本。
    void SelectStressJpeg();
    /// 把预设场景（图片数/FPS 等）写入压力测试控件，便于重复对比。
    void ApplyStressPreset();
    /// 初始化一次压力/基准测试会话：校验参数、加载 JPEG、创建 Writer/测试目录并启动异步写入节拍。
    void StartStress();
    /// 请求停止压力测试；真正收尾由 StressTick/FinishStress 统一完成，避免中途资源未释放。
    void StopStress();
    /// 压力测试主循环：分块写入、按 Flush 周期提交，并根据目标 FPS 计算下一次调度延时，避免阻塞 UI。
    void StressTick();
    /// 统一结束压力测试：最终 Flush/Close、Reader 快照一致性检查、可选 Verify、顺序/随机读取基准和报告输出。
    void FinishStress(bool failed, const QString& reason);
    /// 根据已写图片、字节数和计时器实时计算 img/s、MB/s、Flush 平均/最大耗时等指标。
    void UpdateStressStatus();
    /// 执行一次压力测试 Flush，并在启用实时读取时同步 Refresh Reader；同时统计 Flush/Refresh 次数和耗时。
    bool StressFlushAndRefresh(QString& errorText);
    /// 按需创建压力测试 Reader 并打开本次 .jph，供边写边读、最终校验和读取基准使用。
    bool OpenStressReaderIfNeeded(QString& errorText);
    /// 对写完的 Pack 执行全量顺序读取和随机读取，统计图片吞吐与 MB/s。
    void RunStressReadBenchmarks(IMAGEPACK_U64 imageCount);
    /// 把本次压力测试关键参数、Flush/Refresh 指标和最终结论写入 StressSummary.txt。
    void WriteStressSummary(const QString& conclusion);

    /// Verify/Export 的统一进度回调：更新 QProgressDialog，并通过返回值支持用户取消。
    static int IMAGEPACK_CALL Progress(IMAGEPACK_U64 completed, IMAGEPACK_U64 total, void* userData);

private:
    IMAGEPACK_HANDLE m_writer;
    IMAGEPACK_HANDLE m_reader;
    QProgressDialog* m_progress;
    QString m_jpegPath;
    QString m_writerIndexPath;

    // ============================= 写入页控件 =============================
    QLineEdit* m_writeDir;
    QLineEdit* m_writeTag;
    QLineEdit* m_writeCreateTime;
    QLineEdit* m_source;
    QLineEdit* m_time;
    QSpinBox* m_batch;
    QLineEdit* m_imageDir;
    QSpinBox* m_dirFlushEvery;
    QProgressBar* m_dirProgress;
    QLabel* m_dirStatus;
    // 目录批量写入的模拟采集帧率。
    // 0 表示不限速；例如 32 表示尽量按照 32 张/秒写入。
    QSpinBox* m_dirFps;
    QLabel* m_writeStatus;
    QTextEdit* m_writeLog;

    // ============================= 读取页控件 =============================
    QLineEdit* m_index;
    QLineEdit* m_global;
    QLineEdit* m_begin;
    QLineEdit* m_max;
    QLineEdit* m_findSource;
    QLineEdit* m_findTime;
    QLineEdit* m_beginTime;
    QLineEdit* m_endTime;
    QLineEdit* m_nearestTime;
    QComboBox* m_verifyLevel;
    QLineEdit* m_exportDir;
    QComboBox* m_exportScope;
    QLineEdit* m_exportBeginGlobal;
    QLineEdit* m_exportEndGlobal;
    QLineEdit* m_exportSources;
    QLineEdit* m_exportBeginTime;
    QLineEdit* m_exportEndTime;
    QLabel* m_readStatus;
    QLabel* m_preview;
    QLabel* m_previewPosition;
    QTextEdit* m_previewInfo;
    QPushButton* m_prevImageButton;
    QPushButton* m_nextImageButton;
    QComboBox* m_browseScope;
    QTextEdit* m_readLog;
    QTableWidget* m_table;
    QImage m_previewImage;
    IMAGEPACK_U64 m_currentPreviewIndex;
    IMAGEPACK_U64 m_previewTotalCount;
    bool m_hasPreview;

    // ============================= 实时浏览控件 / 状态 =============================
    // 实时浏览使用“Reader 定时 Refresh + 可选播放队列”实现。
    // m_realtimeLastSeenCount 表示 Reader 上一次已看到的快照数量；新增范围为 [oldCount, newCount)。
    // 连续播放模式下，新 globalIndex 进入 m_realtimePlayQueue(FIFO)，由独立播放定时器按 FPS 消费。
    QSpinBox* m_realtimeRefreshMs;
    QComboBox* m_realtimeMode;
    QSpinBox* m_realtimeFps;
    QPushButton* m_realtimeStartButton;
    QPushButton* m_realtimeStopButton;
    QLabel* m_realtimeState;
    QLabel* m_realtimeWriterCount;
    QLabel* m_realtimeReaderCount;
    QLabel* m_realtimeCurrent;
    QLabel* m_realtimePending;
    QLabel* m_realtimeLag;
    QLabel* m_realtimeLastRefresh;
    QTimer* m_realtimeRefreshTimer;
    QTimer* m_realtimePlayTimer;
    std::deque<IMAGEPACK_U64> m_realtimePlayQueue;
    bool m_realtimeRunning;
    IMAGEPACK_U64 m_realtimeLastSeenCount;
    IMAGEPACK_U64 m_realtimeLastWriterCount;

    // ============================= 压力/基准页控件 =============================
    // 压力测试采用 QTimer 分块推进，避免一次 for 循环长时间占用 GUI 线程。
    // Writer/Reader 使用独立 DLL Handle，可同时验证持续写入、Flush 发布、Reader Refresh 与读取性能。
    QLineEdit* m_stressOutputDir;
    QLineEdit* m_stressJpegPath;
    QLineEdit* m_stressTag;
    QLineEdit* m_stressSourceStart;
    QLineEdit* m_stressTimeStart;
    QLineEdit* m_stressTimeStep;
    QComboBox* m_stressMode;
    QComboBox* m_stressPreset;
    QSpinBox* m_stressCount;
    QSpinBox* m_stressFps;
    QSpinBox* m_stressFlushEvery;
    QSpinBox* m_stressChunk;
    QCheckBox* m_stressLiveRead;
    QSpinBox* m_stressRefreshEvery;
    QCheckBox* m_stressAutoVerify;
    QComboBox* m_stressVerifyLevel;
    QCheckBox* m_stressSequentialRead;
    QSpinBox* m_stressRandomReads;
    QPushButton* m_stressStartButton;
    QPushButton* m_stressStopButton;
    QProgressBar* m_stressProgress;
    QLabel* m_stressStatus;
    QTextEdit* m_stressLog;
    QTimer* m_stressTimer;

    IMAGEPACK_HANDLE m_stressWriter;
    IMAGEPACK_HANDLE m_stressReader;
    QByteArray m_stressJpeg;
    QElapsedTimer m_stressElapsed;
    QString m_stressSessionDir;
    QString m_stressIndexPath;
    bool m_stressRunning;
    bool m_stressStopRequested;
    bool m_stressReaderOpened;
    IMAGEPACK_U64 m_stressTargetCount;
    IMAGEPACK_U64 m_stressWritten;
    IMAGEPACK_U64 m_stressBytesWritten;
    IMAGEPACK_U64 m_stressSourceStartValue;
    IMAGEPACK_U64 m_stressTimeStartValue;
    IMAGEPACK_U64 m_stressTimeStepValue;
    IMAGEPACK_U64 m_stressFlushCount;
    IMAGEPACK_U64 m_stressRefreshCount;
    double m_stressFlushTotalMs;
    double m_stressFlushMaxMs;
};
