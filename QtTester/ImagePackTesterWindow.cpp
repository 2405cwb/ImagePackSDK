#if defined(_MSC_VER)
#pragma execution_character_set("utf-8")
#endif

#include "ImagePackTesterWindow.h"
#include <QEventLoop>
#include <QThread>
/*
 * ImagePackQtTester 说明
 * --------------------
 * 1. 本测试程序只通过 ImagePackApi.h 调用 ImagePack.dll，不直接依赖 Core/ImagePack.cpp。
 * 2. Writer 与 Reader 是两个独立 Handle，用于真实验证“边写边读 + Flush/Refresh”场景。
 * 3. 页面分为：写入功能测试、读取/浏览/校验/导出测试、压力/基准测试。
 * 4. 代码中的关键算法均用【...】块注释标出，便于调试时快速理解数据流。
 */

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QAbstractItemView>
#include <QGroupBox>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QImage>
#include <QEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QFrame>
#include <QLineEdit>
#include <QPixmap>
#include <QProgressBar>
#include <QProgressDialog>
#include <QPushButton>
#include <QSpinBox>
#include <QTabWidget>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTextEdit>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QWidget>

#include <algorithm>
#include <climits>
#include <random>

 // 把 SDK 64 位无符号整数安全转换为 QString，避免不同编译器下格式化类型不一致。
static QString U64Text(IMAGEPACK_U64 value)
{
    return QString::number((qulonglong)value);
}

// 把 Qt QString 转成 UTF-8 QByteArray，作为 DLL const char* 路径参数的临时存储。
static QByteArray Utf8(const QString& text)
{
    return text.toUtf8();
}

// 同时设置 ToolTip 与 WhatThis，使每个测试按钮悬停即可看到接口用途。
static void Tip(QWidget* widget, const QString& text)
{
    widget->setToolTip(text);
    widget->setWhatsThis(text);
}

// 一次性读取一个文件到 QByteArray；目录批量写入时每轮只保留当前 JPEG，避免整目录一次性占用内存。
static bool LoadFile(const QString& path, QByteArray& data)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return false;
    data = file.readAll();
    return !data.isEmpty();
}

// 尝试从常见业务文件名中解析 sourceIndex 和 timeValue。
// 例如：000001_20250616073703401_23102119.jpg
//       sourceIndex = 1
//       timeValue   = 20250616073703401
// 若不符合该格式，调用方可使用页面上的 sourceIndex/timeValue 起始值作为回退值。
// 按“sourceIndex_timeValue_其它.jpg”规则解析业务元数据；失败时由调用方使用顺序回退值。
static bool ParseMetaFromImageFileName(const QFileInfo& info, IMAGEPACK_U64& sourceIndex, IMAGEPACK_U64& timeValue)
{
    const QString baseName = info.completeBaseName();
    const QStringList parts = baseName.split('_', QString::SkipEmptyParts);
    if (parts.size() < 2) return false;

    bool sourceOk = false;
    bool timeOk = false;
    const qulonglong source = parts[0].toULongLong(&sourceOk);
    const qulonglong time = parts[1].toULongLong(&timeOk);
    if (!sourceOk || !timeOk) return false;

    sourceIndex = (IMAGEPACK_U64)source;
    timeValue = (IMAGEPACK_U64)time;
    return true;
}

/*
 * 功能：构造测试主窗口：创建写/读 DLL 句柄、初始化实时浏览与压力测试定时器，并完成界面构建。
 */
ImagePackTesterWindow::ImagePackTesterWindow()
    : m_writer(ImagePack_Create()),
    m_reader(ImagePack_Create()),
    m_progress(NULL),
    m_currentPreviewIndex(0),
    m_previewTotalCount(0),
    m_hasPreview(false),
    m_realtimeRefreshTimer(new QTimer(this)),
    m_realtimePlayTimer(new QTimer(this)),
    m_realtimeRunning(false),
    m_realtimeLastSeenCount(0),
    m_realtimeLastWriterCount(0),
    m_stressTimer(new QTimer(this)),
    m_stressWriter(NULL),
    m_stressReader(NULL),
    m_stressRunning(false),
    m_stressStopRequested(false),
    m_stressReaderOpened(false),
    m_stressTargetCount(0),
    m_stressWritten(0),
    m_stressBytesWritten(0),
    m_stressSourceStartValue(1),
    m_stressTimeStartValue(0),
    m_stressTimeStepValue(1),
    m_stressFlushCount(0),
    m_stressRefreshCount(0),
    m_stressFlushTotalMs(0.0),
    m_stressFlushMaxMs(0.0)
{
    m_realtimeRefreshTimer->setSingleShot(false);
    m_realtimePlayTimer->setSingleShot(false);
    connect(m_realtimeRefreshTimer, &QTimer::timeout, this, &ImagePackTesterWindow::RealtimeRefreshTick);
    connect(m_realtimePlayTimer, &QTimer::timeout, this, &ImagePackTesterWindow::RealtimePlayTick);

    m_stressTimer->setSingleShot(true);
    connect(m_stressTimer, &QTimer::timeout, this, &ImagePackTesterWindow::StressTick);
    CreateUi();
    setWindowTitle("ImagePack DLL SDK 全接口测试工具");
    resize(1500, 960);
}

/*
 * 功能：析构测试窗口：停止所有定时器，关闭并销毁 Writer/Reader/压力测试句柄，避免 DLL 资源泄漏。
 */
ImagePackTesterWindow::~ImagePackTesterWindow()
{
    if (m_realtimeRefreshTimer) m_realtimeRefreshTimer->stop();
    if (m_realtimePlayTimer) m_realtimePlayTimer->stop();
    m_stressStopRequested = true;
    if (m_stressTimer) m_stressTimer->stop();
    if (m_stressWriter) { ImagePack_Close(m_stressWriter); ImagePack_Destroy(m_stressWriter); }
    if (m_stressReader) { ImagePack_Close(m_stressReader); ImagePack_Destroy(m_stressReader); }
    if (m_writer) { ImagePack_Close(m_writer); ImagePack_Destroy(m_writer); }
    if (m_reader) { ImagePack_Close(m_reader); ImagePack_Destroy(m_reader); }
}

/*
 * 功能：向指定日志框追加带毫秒时间戳的日志，便于定位接口调用顺序和耗时。
 */
void ImagePackTesterWindow::Log(QTextEdit* edit, const QString& text)
{
    edit->append(QDateTime::currentDateTime().toString("HH:mm:ss.zzz ") + text);
}

/*
 * 功能：通过两阶段调用 ImagePack_GetLastError 获取 DLL 最近一次 UTF-8 错误文本。
 */
QString ImagePackTesterWindow::LastError(IMAGEPACK_HANDLE handle) const
{
    IMAGEPACK_U32 required = 0;
    if (ImagePack_GetLastError(handle, NULL, 0, &required) != IMAGEPACK_OK) return "<GetLastError failed>";
    QByteArray buffer((int)(required ? required : 1), 0);
    ImagePack_GetLastError(handle, buffer.data(), (IMAGEPACK_U32)buffer.size(), NULL);
    return QString::fromUtf8(buffer.constData());
}

/*
 * 功能：把 DLL 返回码转换为可读的 UTF-8 中文/英文说明。
 */
QString ImagePackTesterWindow::ResultText(int result) const
{
    return QString::fromUtf8(ImagePack_GetResultDescription(result));
}

/*
 * 功能：把输入框文本解析为 IMAGEPACK_U64；解析失败时直接写日志并返回 false。
 */
bool ImagePackTesterWindow::ParseU64(QLineEdit* edit, IMAGEPACK_U64& value, const QString& name, QTextEdit* log)
{
    bool ok = false;
    value = edit->text().trimmed().toULongLong(&ok);
    if (!ok) Log(log, name + " 不是有效的 uint64");
    return ok;
}

/*
 * 功能：解析逗号分隔的 sourceIndex 列表，供按 sourceIndex 批量导出等接口使用。
 */
bool ImagePackTesterWindow::ParseSourceList(const QString& text, std::vector<IMAGEPACK_U64>& values, QTextEdit* log)
{
    values.clear();
    const QStringList parts = text.split(',');
    for (int i = 0; i < parts.size(); ++i)
    {
        const QString one = parts[i].trimmed();
        if (one.isEmpty()) continue;
        bool ok = false;
        qulonglong value = one.toULongLong(&ok);
        if (!ok)
        {
            Log(log, QString("sourceIndex 列表项无效: %1").arg(one));
            return false;
        }
        values.push_back((IMAGEPACK_U64)value);
    }
    return true;
}

/*
 * 功能：创建主界面及 Tab 页，并显示当前 DLL SDK 版本。
 */
void ImagePackTesterWindow::CreateUi()
{
    QWidget* center = new QWidget(this);
    QVBoxLayout* layout = new QVBoxLayout(center);
    QLabel* top = new QLabel(
        QString("SDK版本: %1    本程序只通过 ImagePackApi.h + ImagePack.lib/ImagePack.dll 测试，不直接编译 Core 源码。鼠标悬停按钮可看接口说明。")
        .arg(QString::fromLatin1(ImagePack_GetApiVersionString())), center);
    top->setWordWrap(true);
    layout->addWidget(top);

    QTabWidget* tabs = new QTabWidget(center);
    tabs->addTab(CreateWritePage(), "写入测试");
    tabs->addTab(CreateReadPage(), "读取 / 校验 / 导出");
    tabs->addTab(CreateStressPage(), "压力 / 基准测试");
    layout->addWidget(tabs, 1);
    setCentralWidget(center);
}

/*
 * 功能：创建“写入测试”页面：组装 Writer 生命周期、单张/批量/目录写入、Flush 与状态日志等控件。
 */
QWidget* ImagePackTesterWindow::CreateWritePage()
{
    QWidget* page = new QWidget(this);
    QVBoxLayout* root = new QVBoxLayout(page);

    QGroupBox* life = new QGroupBox("SDK 生命周期 / 状态", page);
    QHBoxLayout* lifeLayout = new QHBoxLayout(life);
    QPushButton* recreate = new QPushButton("Destroy + Create 写句柄", life);
    QPushButton* state = new QPushButton("GetOpenMode + IsOpen", life);
    QPushButton* lastError = new QPushButton("GetLastError", life);
    m_writeStatus = new QLabel(life);
    lifeLayout->addWidget(recreate);
    lifeLayout->addWidget(state);
    lifeLayout->addWidget(lastError);
    lifeLayout->addWidget(m_writeStatus, 1);
    Tip(recreate, "显式测试 ImagePack_Destroy + ImagePack_Create。若句柄已打开会先 Close。");
    Tip(state, "测试 ImagePack_GetOpenMode 与 ImagePack_IsOpen。");
    Tip(lastError, "测试 ImagePack_GetLastError；一般在其它接口失败后查看详细原因。");
    root->addWidget(life);

    QGroupBox* group = new QGroupBox("写入 DLL 接口", page);
    QGridLayout* grid = new QGridLayout(group);
    m_writeDir = new QLineEdit(group);
    m_writeTag = new QLineEdit(QDateTime::currentDateTime().toString("yyyyMMddHHmmss"), group);
    m_writeCreateTime = new QLineEdit(QDateTime::currentDateTime().toString("yyyyMMddHHmmsszzz"), group);
    m_source = new QLineEdit("1", group);
    m_time = new QLineEdit(QDateTime::currentDateTime().toString("yyyyMMddHHmmsszzz"), group);
    m_batch = new QSpinBox(group);
    m_batch->setRange(1, 2000000);
    m_batch->setValue(1000);

    QPushButton* dir = new QPushButton("选择输出目录", group);
    QPushButton* jpg = new QPushButton("选择 JPEG", group);
    QPushButton* open = new QPushButton("OpenWriter", group);
    QPushButton* one = new QPushButton("Append 1张", group);
    QPushButton* batch = new QPushButton("Append 批量", group);
    QPushButton* flush = new QPushButton("Flush", group);
    QPushButton* close = new QPushButton("Close", group);

    Tip(open, "ImagePack_OpenWriter：创建 img_<tag>.jph；第一张 Append 时创建 img_<tag>_0001.jpd。路径为 UTF-8。");
    Tip(one, "ImagePack_Append：追加一张已编码 JPEG。sourceIndex/timeValue 由业务定义；DLL 不保留调用方 buffer 指针。");
    Tip(batch, "循环调用 ImagePack_Append，适合功能测试。真正的性能/长稳测试请使用“压力/基准测试”页。");
    Tip(flush, "ImagePack_Flush：将当前数据物理刷盘并发布索引，独立读端 Refresh 后可以看到新记录。");
    Tip(close, "ImagePack_Close：写模式会完成最后一次 Flush 后关闭句柄。");
    Tip(dir, "选择 ImagePack_OpenWriter 的 outputDirectory。");
    Tip(jpg, "选择测试 JPEG，Append 会原样保存 JPEG 二进制。");

    grid->addWidget(new QLabel("输出目录"), 0, 0);
    grid->addWidget(m_writeDir, 0, 1, 1, 4);
    grid->addWidget(dir, 0, 5);
    grid->addWidget(new QLabel("fileTimeTag"), 1, 0);
    grid->addWidget(m_writeTag, 1, 1);
    grid->addWidget(new QLabel("createTimeValue"), 1, 2);
    grid->addWidget(m_writeCreateTime, 1, 3, 1, 2);
    grid->addWidget(open, 1, 5);
    grid->addWidget(jpg, 2, 0);
    grid->addWidget(new QLabel("sourceIndex"), 2, 1);
    grid->addWidget(m_source, 2, 2);
    grid->addWidget(new QLabel("timeValue"), 2, 3);
    grid->addWidget(m_time, 2, 4);
    grid->addWidget(one, 2, 5);
    grid->addWidget(new QLabel("批量张数"), 3, 0);
    grid->addWidget(m_batch, 3, 1);
    grid->addWidget(batch, 3, 2);
    grid->addWidget(flush, 3, 3);
    grid->addWidget(close, 3, 4);
    root->addWidget(group);

    // 真实目录批量写入：逐张读取目录中的实际 JPEG，不再重复写同一张图片。
    QGroupBox* dirGroup = new QGroupBox("真实图片目录批量写入", page);
    QGridLayout* dirGrid = new QGridLayout(dirGroup);
    m_imageDir = new QLineEdit(dirGroup);
    m_dirFlushEvery = new QSpinBox(dirGroup);
    m_dirFlushEvery->setRange(1, 100000);
    m_dirFlushEvery->setValue(20);
    m_dirFps = new QSpinBox(dirGroup);

    // 0 表示不限速。
    // 例如设置为 32，则模拟设备以约 32 FPS 持续采集图片。
    m_dirFps->setRange(0, 200);
    m_dirFps->setValue(32);
    m_dirFps->setSpecialValueText("不限速");
    m_dirFps->setSuffix(" fps");

    Tip(m_dirFps,
        "模拟真实采集设备的写入帧率。\n"
        "0 = 不限速，全速写入。\n"
        "32 = 每秒约写入 32 张。\n"
        "64 = 每秒约写入 64 张。\n"
        "100 = 每秒约写入 100 张。\n"
        "实时浏览测试建议使用 32fps。");

    m_dirProgress = new QProgressBar(dirGroup);
    m_dirProgress->setRange(0, 100);
    m_dirProgress->setValue(0);
    m_dirStatus = new QLabel("尚未开始", dirGroup);
    m_dirStatus->setWordWrap(true);

    QPushButton* selectImageDir = new QPushButton("选择图片目录", dirGroup);
    QPushButton* appendDir = new QPushButton("目录批量 Append", dirGroup);

    Tip(selectImageDir, "选择包含真实 JPG/JPEG 图片的目录。当前只扫描该目录本层，不递归子目录，并按文件名排序后逐张写入。");
    Tip(appendDir,
        "逐张读取目录中的真实 JPEG 并调用 ImagePack_Append。\n"
        "优先按 文件名格式 <sourceIndex>_<timeValue>_其它.jpg 解析业务元数据，例如：\n"
        "000001_20250616073703401_23102119.jpg => sourceIndex=1, timeValue=20250616073703401。\n"
        "如果文件名无法解析，则使用上方 sourceIndex/timeValue 作为起始值并按图片顺序 +1。\n"
        "每 N 张自动 Flush，写完后再执行一次 Flush，但不会自动 Close Writer，便于继续测试边写边读。");
    Tip(m_dirFlushEvery, "目录批量写入时每多少张成功 Append 后调用一次 ImagePack_Flush。建议功能测试使用 20。\n数值越小，读端越快看到新数据，但刷盘开销越大。");

    dirGrid->addWidget(new QLabel("图片目录"), 0, 0);
    dirGrid->addWidget(m_imageDir, 0, 1, 1, 4);
    dirGrid->addWidget(selectImageDir, 0, 5);


    dirGrid->addWidget(new QLabel("Flush 间隔"), 1, 0);
    dirGrid->addWidget(m_dirFlushEvery, 1, 1);

    dirGrid->addWidget(new QLabel("模拟采集速度"), 1, 2);
    dirGrid->addWidget(m_dirFps, 1, 3);

    dirGrid->addWidget(appendDir, 1, 4);

    dirGrid->addWidget(m_dirProgress, 2, 0, 1, 6);
    dirGrid->addWidget(m_dirStatus, 3, 0, 1, 6);


    dirGrid->addWidget(m_dirStatus, 2, 0, 1, 6);
    root->addWidget(dirGroup);

    m_writeLog = new QTextEdit(page);
    m_writeLog->setReadOnly(true);
    root->addWidget(m_writeLog, 1);

    connect(recreate, &QPushButton::clicked, this, &ImagePackTesterWindow::RecreateWriterHandle);
    connect(state, &QPushButton::clicked, this, &ImagePackTesterWindow::ShowWriterState);
    connect(lastError, &QPushButton::clicked, this, &ImagePackTesterWindow::ShowWriterLastError);
    connect(dir, &QPushButton::clicked, this, &ImagePackTesterWindow::SelectWriteDir);
    connect(jpg, &QPushButton::clicked, this, &ImagePackTesterWindow::SelectJpeg);
    connect(selectImageDir, &QPushButton::clicked, this, &ImagePackTesterWindow::SelectImageDirectory);
    connect(appendDir, &QPushButton::clicked, this, &ImagePackTesterWindow::AppendDirectory);
    connect(open, &QPushButton::clicked, this, &ImagePackTesterWindow::OpenWriter);
    connect(one, &QPushButton::clicked, this, &ImagePackTesterWindow::AppendOne);
    connect(batch, &QPushButton::clicked, this, &ImagePackTesterWindow::AppendBatch);
    connect(flush, &QPushButton::clicked, this, &ImagePackTesterWindow::FlushWriter);
    connect(close, &QPushButton::clicked, this, &ImagePackTesterWindow::CloseWriter);

    UpdateWriteStatus();
    return page;
}

/*
 * 功能：创建“读取/校验/导出”页面：组装查询、图片浏览、实时浏览、Verify 与 Export 等控件。
 */
QWidget* ImagePackTesterWindow::CreateReadPage()
{
    QWidget* page = new QWidget(this);
    QVBoxLayout* root = new QVBoxLayout(page);

    QGroupBox* life = new QGroupBox("读取句柄 / 包状态", page);
    QGridLayout* lifeGrid = new QGridLayout(life);
    m_index = new QLineEdit(life);
    QPushButton* select = new QPushButton("选择 .jph", life);
    QPushButton* recreate = new QPushButton("Destroy + Create 读句柄", life);
    QPushButton* open = new QPushButton("OpenReader", life);
    QPushButton* refresh = new QPushButton("Refresh", life);
    QPushButton* state = new QPushButton("GetOpenMode + IsOpen", life);
    QPushButton* info = new QPushButton("GetPackInfo", life);
    QPushButton* count = new QPushButton("GetImageCount", life);
    QPushButton* lastError = new QPushButton("GetLastError", life);
    QPushButton* close = new QPushButton("Close", life);
    m_readStatus = new QLabel(life);

    Tip(open, "ImagePack_OpenReader：打开 .jph，并读取当前已提交索引作为快照。");
    Tip(refresh, "ImagePack_Refresh：重新加载已提交索引。适合另一个进程持续写入时轮询更新；reset 表示快照发生回退/重建。");
    Tip(state, "测试 ImagePack_GetOpenMode 与 ImagePack_IsOpen。");
    Tip(info, "ImagePack_GetPackInfo：返回 createTimeValue、imageCount、dataFileCount。");
    Tip(count, "ImagePack_GetImageCount：读取模式返回当前快照图像数量；写模式返回已提交数量。");
    Tip(lastError, "ImagePack_GetLastError：获取最近一次失败的 UTF-8 错误文本。");
    Tip(close, "ImagePack_Close：关闭当前读取句柄并清理快照。");
    Tip(recreate, "显式测试 ImagePack_Destroy + ImagePack_Create。");

    lifeGrid->addWidget(m_index, 0, 0, 1, 5);
    lifeGrid->addWidget(select, 0, 5);
    lifeGrid->addWidget(recreate, 1, 0);
    lifeGrid->addWidget(open, 1, 1);
    lifeGrid->addWidget(refresh, 1, 2);
    lifeGrid->addWidget(state, 1, 3);
    lifeGrid->addWidget(close, 1, 4);
    lifeGrid->addWidget(m_readStatus, 1, 5);
    lifeGrid->addWidget(info, 2, 0);
    lifeGrid->addWidget(count, 2, 1);
    lifeGrid->addWidget(lastError, 2, 2);
    root->addWidget(life);

    // ---------------------------------------------------------------------
    // 实时浏览 / 边写边读测试
    // Writer 持续 Append + Flush；Reader 定时 Refresh，发现新记录后自动预览。
    // ---------------------------------------------------------------------
    QGroupBox* realtime = new QGroupBox("实时浏览 / 边写边读测试", page);
    QVBoxLayout* realtimeRoot = new QVBoxLayout(realtime);
    realtimeRoot->setContentsMargins(10, 10, 10, 10);
    realtimeRoot->setSpacing(8);

    QLabel* realtimeIntro = new QLabel(
        "用于验证正在写入的 Pack 能否被独立 Reader 实时看到。先 OpenReader，再开始实时浏览；"
        "写端每次 Flush 后，读端下一次 Refresh 即可发现新图片。", realtime);
    realtimeIntro->setWordWrap(true);
    realtimeIntro->setStyleSheet("color:#4d5156; padding:2px 0 4px 0;");
    realtimeRoot->addWidget(realtimeIntro);

    QHBoxLayout* realtimeControls = new QHBoxLayout();
    m_realtimeRefreshMs = new QSpinBox(realtime);
    m_realtimeRefreshMs->setRange(50, 10000);
    m_realtimeRefreshMs->setValue(200);
    m_realtimeRefreshMs->setSuffix(" ms");

    m_realtimeMode = new QComboBox(realtime);
    m_realtimeMode->addItem("跟随最新（监控模式）", 0);
    m_realtimeMode->addItem("连续播放新增图片", 1);

    m_realtimeFps = new QSpinBox(realtime);
    m_realtimeFps->setRange(1, 120);
    m_realtimeFps->setValue(32);
    m_realtimeFps->setSuffix(" fps");

    m_realtimeStartButton = new QPushButton("▶ 开始实时浏览", realtime);
    m_realtimeStopButton = new QPushButton("■ 停止", realtime);
    QPushButton* realtimeRefreshNow = new QPushButton("立即 Refresh", realtime);
    m_realtimeStopButton->setEnabled(false);

    Tip(m_realtimeRefreshMs,
        "Reader 调用 ImagePack_Refresh 的周期。推荐先用 200~500ms。\n"
        "这个值决定读取端发现新索引的轮询频率，不等于图片播放帧率。");
    Tip(m_realtimeMode,
        "跟随最新：每次 Refresh 发现新图片后，直接显示当前最后一张，适合监控。\n"
        "连续播放新增图片：把 Refresh 期间发现的所有新增 globalIndex 放入播放队列，按指定 FPS 顺序显示。");
    Tip(m_realtimeFps,
        "仅“连续播放新增图片”模式使用。比如 32fps 约每 31ms 显示一张。\n"
        "如果写入速度长期高于播放 FPS，待播放队列会增长，这是正常的测试现象。");
    Tip(m_realtimeStartButton,
        "开始定时 ImagePack_Refresh。启动时以当前 imageCount 为基线，只追踪之后新提交的图片。\n"
        "如果包里已经有图片，会先显示当前最后一张作为起点。");
    Tip(realtimeRefreshNow,
        "立即执行一次 ImagePack_Refresh 并更新实时状态；实时浏览未启动时也可使用。");

    realtimeControls->addWidget(new QLabel("Refresh 周期", realtime));
    realtimeControls->addWidget(m_realtimeRefreshMs);
    realtimeControls->addSpacing(8);
    realtimeControls->addWidget(new QLabel("显示模式", realtime));
    realtimeControls->addWidget(m_realtimeMode, 1);
    realtimeControls->addWidget(new QLabel("播放", realtime));
    realtimeControls->addWidget(m_realtimeFps);
    realtimeControls->addSpacing(8);
    realtimeControls->addWidget(m_realtimeStartButton);
    realtimeControls->addWidget(m_realtimeStopButton);
    realtimeControls->addWidget(realtimeRefreshNow);
    realtimeRoot->addLayout(realtimeControls);

    QHBoxLayout* realtimeStats = new QHBoxLayout();
    realtimeStats->setSpacing(8);

    auto makeRealtimeCard = [realtime](const QString& title, QLabel*& valueLabel) -> QWidget* {
        QFrame* frame = new QFrame(realtime);
        frame->setFrameShape(QFrame::StyledPanel);
        frame->setStyleSheet(
            "QFrame { background:#f7f8fa; border:1px solid #d9dde3; border-radius:4px; }"
            "QLabel { border:0; background:transparent; }");
        QVBoxLayout* box = new QVBoxLayout(frame);
        box->setContentsMargins(10, 6, 10, 6);
        box->setSpacing(1);
        QLabel* caption = new QLabel(title, frame);
        caption->setStyleSheet("color:#6b7280; font-size:11px;");
        valueLabel = new QLabel("-", frame);
        valueLabel->setAlignment(Qt::AlignCenter);
        valueLabel->setStyleSheet("font-weight:600; font-size:14px; color:#202124;");
        box->addWidget(caption);
        box->addWidget(valueLabel);
        return frame;
        };

    realtimeStats->addWidget(makeRealtimeCard("本窗口 Writer 已提交", m_realtimeWriterCount));
    realtimeStats->addWidget(makeRealtimeCard("Reader 已看到", m_realtimeReaderCount));
    realtimeStats->addWidget(makeRealtimeCard("当前显示", m_realtimeCurrent));
    realtimeStats->addWidget(makeRealtimeCard("待播放队列", m_realtimePending));
    realtimeStats->addWidget(makeRealtimeCard("读写延迟（帧）", m_realtimeLag));
    realtimeStats->addWidget(makeRealtimeCard("最后 Refresh", m_realtimeLastRefresh));
    realtimeRoot->addLayout(realtimeStats);

    m_realtimeState = new QLabel("● 未启动", realtime);
    m_realtimeState->setStyleSheet(
        "background:#f3f4f6; color:#4b5563; border:1px solid #d1d5db; "
        "border-radius:4px; padding:6px 10px; font-weight:600;");
    realtimeRoot->addWidget(m_realtimeState);

    connect(m_realtimeStartButton, &QPushButton::clicked, this, &ImagePackTesterWindow::StartRealtimeBrowse);
    connect(m_realtimeStopButton, &QPushButton::clicked, this, &ImagePackTesterWindow::StopRealtimeBrowse);
    connect(realtimeRefreshNow, &QPushButton::clicked, this, &ImagePackTesterWindow::RealtimeRefreshTick);
    connect(m_realtimeRefreshMs, static_cast<void (QSpinBox::*)(int)>(&QSpinBox::valueChanged), this, [this](int value) {
        if (m_realtimeRefreshTimer->isActive())
            m_realtimeRefreshTimer->setInterval(value);
        });
    connect(m_realtimeFps, static_cast<void (QSpinBox::*)(int)>(&QSpinBox::valueChanged), this, [this](int) {
        if (m_realtimePlayTimer->isActive())
            m_realtimePlayTimer->setInterval(RealtimePlayIntervalMs());
        });
    connect(m_realtimeMode, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this, [this](int) {
        m_realtimePlayQueue.clear();
        m_realtimePlayTimer->stop();
        if (m_realtimeRunning && m_realtimeMode->currentData().toInt() == 0 && m_realtimeLastSeenCount > 0)
            Preview(m_realtimeLastSeenCount - 1, false);
        UpdateRealtimeStatus();
        });

    root->addWidget(realtime);

    QGroupBox* query = new QGroupBox("元信息 / 查询接口", page);
    QGridLayout* q = new QGridLayout(query);
    m_global = new QLineEdit("0", query);
    m_begin = new QLineEdit("0", query);
    m_max = new QLineEdit("100", query);
    m_findSource = new QLineEdit("1", query);
    m_findTime = new QLineEdit(query);
    m_beginTime = new QLineEdit(query);
    m_endTime = new QLineEdit(query);
    m_nearestTime = new QLineEdit(query);
    QPushButton* getInfo = new QPushButton("GetImageInfo", query);
    QPushButton* first = new QPushButton("GetFirst", query);
    QPushButton* last = new QPushButton("GetLast", query);
    QPushButton* list = new QPushButton("GetImageList", query);
    QPushButton* findSource = new QPushButton("FindSource", query);
    QPushButton* findTime = new QPushButton("FindTime", query);
    QPushButton* findRange = new QPushButton("FindTimeRange", query);
    QPushButton* nearest = new QPushButton("FindNearestTime", query);

    Tip(getInfo, "ImagePack_GetImageInfo：按 globalIndex 随机读取一条元信息，不读取 JPEG 正文。");
    Tip(first, "ImagePack_GetFirstImageInfo：获取第一张已提交图像元信息。");
    Tip(last, "ImagePack_GetLastImageInfo：获取最后一张已提交图像元信息，适合实时跟随最新帧。");
    Tip(list, "ImagePack_GetImageList：按 globalIndex 分页读取元信息；两阶段查询数量，避免一次展示海量记录。");
    Tip(findSource, "ImagePack_FindBySourceIndex：sourceIndex 允许重复，因此返回全部匹配记录。");
    Tip(findTime, "ImagePack_FindByTimeValue：精确匹配 timeValue，返回全部匹配记录。");
    Tip(findRange, "ImagePack_FindByTimeRange：查询闭区间 [beginTimeValue, endTimeValue]。");
    Tip(nearest, "ImagePack_FindNearestByTimeValue：查找离目标 timeValue 最近的一张，并返回绝对时间差。当前为 O(N) 快照扫描。");

    q->addWidget(new QLabel("globalIndex"), 0, 0); q->addWidget(m_global, 0, 1); q->addWidget(getInfo, 0, 2); q->addWidget(first, 0, 3); q->addWidget(last, 0, 4);
    q->addWidget(new QLabel("begin / max"), 1, 0); q->addWidget(m_begin, 1, 1); q->addWidget(m_max, 1, 2); q->addWidget(list, 1, 3);
    q->addWidget(new QLabel("sourceIndex"), 2, 0); q->addWidget(m_findSource, 2, 1); q->addWidget(findSource, 2, 2);
    q->addWidget(new QLabel("timeValue"), 2, 3); q->addWidget(m_findTime, 2, 4); q->addWidget(findTime, 2, 5);
    q->addWidget(new QLabel("timeRange"), 3, 0); q->addWidget(m_beginTime, 3, 1); q->addWidget(m_endTime, 3, 2); q->addWidget(findRange, 3, 3);
    q->addWidget(new QLabel("nearest time"), 3, 4); q->addWidget(m_nearestTime, 3, 5); q->addWidget(nearest, 3, 6);
    root->addWidget(query);

    QGroupBox* actions = new QGroupBox("JPEG / Verify / Export", page);
    QGridLayout* a = new QGridLayout(actions);
    QPushButton* size = new QPushButton("GetJpegSize", actions);
    QPushButton* read = new QPushButton("ReadJpeg + 预览", actions);
    m_verifyLevel = new QComboBox(actions);
    m_verifyLevel->addItem("0 - 结构校验", IMAGEPACK_API_VERIFY_STRUCTURE);
    m_verifyLevel->addItem("1 - JPEG 标记校验", IMAGEPACK_API_VERIFY_JPEG_MARKER);
    m_verifyLevel->addItem("2 - JPEG 真解码校验 (WIC)", IMAGEPACK_API_VERIFY_JPEG_DECODE);
    QPushButton* verify = new QPushButton("Verify", actions);

    m_exportDir = new QLineEdit(actions);
    QPushButton* exportDir = new QPushButton("选择导出目录", actions);
    m_exportScope = new QComboBox(actions);
    m_exportScope->addItem("ALL", IMAGEPACK_API_EXPORT_ALL);
    m_exportScope->addItem("GlobalIndex Range", IMAGEPACK_API_EXPORT_GLOBAL_INDEX_RANGE);
    m_exportScope->addItem("SourceIndex List", IMAGEPACK_API_EXPORT_SOURCE_INDEX_LIST);
    m_exportScope->addItem("TimeValue Range", IMAGEPACK_API_EXPORT_TIME_RANGE);
    m_exportBeginGlobal = new QLineEdit("0", actions);
    m_exportEndGlobal = new QLineEdit("99", actions);
    m_exportSources = new QLineEdit("1,2,3", actions);
    m_exportBeginTime = new QLineEdit(actions);
    m_exportEndTime = new QLineEdit(actions);
    QPushButton* exportButton = new QPushButton("ExportImages", actions);

    Tip(size, "ImagePack_GetJpegSize：只查询指定 globalIndex 的 JPEG 字节数，不读取正文，用于正确分配 buffer。");
    Tip(read, "ImagePack_ReadJpeg：调用方提供 buffer。测试器先调用 GetJpegSize，再 ReadJpeg，并用 Qt JPEG 解码器预览。");
    Tip(verify, "ImagePack_Verify：0=结构；1=结构+SOI/EOI；2=再使用 Windows WIC 真正解码像素。支持进度回调和取消。");
    Tip(exportButton, "ImagePack_ExportImages：界面可测试 ALL、GlobalIndex范围、SourceIndex列表、TimeValue范围四种 Scope。");

    a->addWidget(new QLabel("JPEG globalIndex 使用上面的 globalIndex"), 0, 0, 1, 2);
    a->addWidget(size, 0, 2); a->addWidget(read, 0, 3);
    a->addWidget(m_verifyLevel, 0, 4); a->addWidget(verify, 0, 5);
    a->addWidget(new QLabel("导出目录"), 1, 0); a->addWidget(m_exportDir, 1, 1, 1, 3); a->addWidget(exportDir, 1, 4); a->addWidget(exportButton, 1, 5);
    a->addWidget(new QLabel("Scope"), 2, 0); a->addWidget(m_exportScope, 2, 1);
    a->addWidget(new QLabel("Global begin/end"), 2, 2); a->addWidget(m_exportBeginGlobal, 2, 3); a->addWidget(m_exportEndGlobal, 2, 4);
    a->addWidget(new QLabel("Source list"), 3, 0); a->addWidget(m_exportSources, 3, 1, 1, 2);
    a->addWidget(new QLabel("Time begin/end"), 3, 3); a->addWidget(m_exportBeginTime, 3, 4); a->addWidget(m_exportEndTime, 3, 5);
    root->addWidget(actions);

    QHBoxLayout* resultLayout = new QHBoxLayout();
    resultLayout->setSpacing(10);

    m_table = new QTableWidget(page);
    m_table->setColumnCount(6);
    m_table->setHorizontalHeaderLabels(QStringList() << "globalIndex" << "sourceIndex" << "timeValue" << "jpdNo" << "offset" << "jpegSize");
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setAlternatingRowColors(true);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->verticalHeader()->setVisible(false);

    QGroupBox* browser = new QGroupBox("图片浏览器", page);
    QVBoxLayout* browserLayout = new QVBoxLayout(browser);
    browserLayout->setContentsMargins(8, 8, 8, 8);
    browserLayout->setSpacing(6);

    QHBoxLayout* navLayout = new QHBoxLayout();
    m_prevImageButton = new QPushButton("◀ 上一张", browser);
    m_nextImageButton = new QPushButton("下一张 ▶", browser);
    m_previewPosition = new QLabel("未加载图片", browser);
    m_previewPosition->setAlignment(Qt::AlignCenter);
    m_previewPosition->setStyleSheet("font-weight:600; color:#333;");
    m_browseScope = new QComboBox(browser);
    m_browseScope->addItem("浏览整个包");
    m_browseScope->addItem("浏览当前结果表");
    QPushButton* fitPreview = new QPushButton("适应窗口", browser);

    Tip(m_prevImageButton, "浏览上一张。默认按整个包的 globalIndex 连续浏览；也可以切换为当前结果表。鼠标滚轮向上效果相同。");
    Tip(m_nextImageButton, "浏览下一张。默认按整个包的 globalIndex 连续浏览；也可以切换为当前结果表。鼠标滚轮向下效果相同。");
    Tip(m_browseScope, "浏览范围：\n1) 浏览整个包：按 globalIndex 连续上一张/下一张；\n2) 浏览当前结果表：只在当前查询结果中连续浏览。");
    Tip(fitPreview, "重新按当前预览窗口大小等比例缩放图片，不改变原始 JPEG 数据。");

    navLayout->addWidget(m_prevImageButton);
    navLayout->addWidget(m_previewPosition, 1);
    navLayout->addWidget(new QLabel("范围:", browser));
    navLayout->addWidget(m_browseScope);
    navLayout->addWidget(fitPreview);
    navLayout->addWidget(m_nextImageButton);
    browserLayout->addLayout(navLayout);

    m_preview = new QLabel("JPEG 图片预览\n\n双击左侧表格行加载图片\n鼠标滚轮：上一张 / 下一张\n键盘 ← →：连续浏览", browser);
    m_preview->setMinimumSize(500, 360);
    m_preview->setAlignment(Qt::AlignCenter);
    m_preview->setFrameShape(QFrame::StyledPanel);
    m_preview->setFrameShadow(QFrame::Sunken);
    m_preview->setFocusPolicy(Qt::StrongFocus);
    m_preview->setStyleSheet(
        "QLabel { background:#202124; color:#c8c8c8; border:1px solid #555; "
        "padding:6px; font-size:14px; }");
    m_preview->installEventFilter(this);
    browserLayout->addWidget(m_preview, 1);

    QLabel* browseHint = new QLabel("操作：滚轮↑上一张 / 滚轮↓下一张　|　← → 键翻页　|　双击表格行直接预览", browser);
    browseHint->setAlignment(Qt::AlignCenter);
    browseHint->setStyleSheet("color:#666;");
    browserLayout->addWidget(browseHint);

    m_previewInfo = new QTextEdit(browser);
    m_previewInfo->setReadOnly(true);
    m_previewInfo->setMaximumHeight(170);
    m_previewInfo->setStyleSheet(
        "QTextEdit { background:#f7f8fa; border:1px solid #d8dbe0; "
        "font-family:Consolas, 'Microsoft YaHei'; font-size:12px; }");
    m_previewInfo->setHtml("<b>图片详细信息</b><br>尚未加载图片。");
    browserLayout->addWidget(m_previewInfo);

    resultLayout->addWidget(m_table, 3);
    resultLayout->addWidget(browser, 2);
    root->addLayout(resultLayout, 1);

    m_readLog = new QTextEdit(page);
    m_readLog->setReadOnly(true);
    m_readLog->setMaximumHeight(180);
    root->addWidget(m_readLog);

    connect(select, &QPushButton::clicked, this, &ImagePackTesterWindow::SelectIndex);
    connect(recreate, &QPushButton::clicked, this, &ImagePackTesterWindow::RecreateReaderHandle);
    connect(open, &QPushButton::clicked, this, &ImagePackTesterWindow::OpenReader);
    connect(refresh, &QPushButton::clicked, this, &ImagePackTesterWindow::RefreshReader);
    connect(state, &QPushButton::clicked, this, &ImagePackTesterWindow::ShowReaderState);
    connect(info, &QPushButton::clicked, this, &ImagePackTesterWindow::PackInfo);
    connect(count, &QPushButton::clicked, this, &ImagePackTesterWindow::ReadCount);
    connect(lastError, &QPushButton::clicked, this, &ImagePackTesterWindow::ShowReaderLastError);
    connect(close, &QPushButton::clicked, this, &ImagePackTesterWindow::CloseReader);
    connect(getInfo, &QPushButton::clicked, this, &ImagePackTesterWindow::GetInfo);
    connect(first, &QPushButton::clicked, this, &ImagePackTesterWindow::GetFirst);
    connect(last, &QPushButton::clicked, this, &ImagePackTesterWindow::GetLast);
    connect(list, &QPushButton::clicked, this, &ImagePackTesterWindow::GetList);
    connect(findSource, &QPushButton::clicked, this, &ImagePackTesterWindow::FindSource);
    connect(findTime, &QPushButton::clicked, this, &ImagePackTesterWindow::FindTime);
    connect(findRange, &QPushButton::clicked, this, &ImagePackTesterWindow::FindTimeRange);
    connect(nearest, &QPushButton::clicked, this, &ImagePackTesterWindow::FindNearestTime);
    connect(size, &QPushButton::clicked, this, &ImagePackTesterWindow::GetJpegSize);
    connect(read, &QPushButton::clicked, this, &ImagePackTesterWindow::ReadJpeg);
    connect(verify, &QPushButton::clicked, this, &ImagePackTesterWindow::Verify);
    connect(exportDir, &QPushButton::clicked, this, &ImagePackTesterWindow::SelectExportDir);
    connect(exportButton, &QPushButton::clicked, this, &ImagePackTesterWindow::Export);
    connect(m_prevImageButton, &QPushButton::clicked, this, &ImagePackTesterWindow::BrowsePrevious);
    connect(m_nextImageButton, &QPushButton::clicked, this, &ImagePackTesterWindow::BrowseNext);
    connect(fitPreview, &QPushButton::clicked, this, &ImagePackTesterWindow::FitPreviewImage);
    connect(m_table, &QTableWidget::cellClicked, this, [this](int row, int) {
        QTableWidgetItem* item = m_table->item(row, 0);
        if (item) m_global->setText(item->text());
        });
    connect(m_table, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
        QTableWidgetItem* item = m_table->item(row, 0);
        if (!item) return;
        bool ok = false;
        IMAGEPACK_U64 index = item->text().toULongLong(&ok);
        if (ok) Preview(index);
        });

    UpdateReadStatus();
    ResetRealtimeState();
    return page;
}

/*
 * 功能：创建“压力/基准测试”页面：配置写入规模、帧率、Flush 周期、实时读取、Verify 和读性能测试参数。
 */
QWidget* ImagePackTesterWindow::CreateStressPage()
{
    QWidget* page = new QWidget(this);
    QVBoxLayout* root = new QVBoxLayout(page);

    QLabel* intro = new QLabel(
        "此页吸收原 DiskStressDemo：Pack 模式全部通过 DLL；Single JPG 仅用于文件数量/磁盘基准对比。"
        "支持原说明文档中的 32fps/64fps/100fps/1小时预设，并可自动 Refresh、Verify、顺序/随机读取。", page);
    intro->setWordWrap(true);
    root->addWidget(intro);

    QGroupBox* io = new QGroupBox("测试输入", page);
    QGridLayout* g = new QGridLayout(io);
    m_stressOutputDir = new QLineEdit(io);
    m_stressJpegPath = new QLineEdit(io);
    m_stressTag = new QLineEdit(QDateTime::currentDateTime().toString("yyyyMMddHHmmss"), io);
    QPushButton* out = new QPushButton("选择根目录", io);
    QPushButton* jpg = new QPushButton("选择 JPEG", io);
    m_stressMode = new QComboBox(io);
    m_stressMode->addItem("Pack DLL", 0);
    m_stressMode->addItem("Single JPG 基准", 1);
    m_stressPreset = new QComboBox(io);
    m_stressPreset->addItem("自定义", 0);
    m_stressPreset->addItem("Pack 32fps / 1000张", 1);
    m_stressPreset->addItem("32fps / 5000张（Pack/Single对比）", 2);
    m_stressPreset->addItem("Pack 64fps / 5000张", 3);
    m_stressPreset->addItem("Pack 100fps / 5000张", 4);
    m_stressPreset->addItem("Pack 32fps / 1小时 / 115200张", 5);
    QPushButton* applyPreset = new QPushButton("应用预设", io);
    Tip(m_stressMode, "Pack DLL：调用 ImagePack.dll；Single JPG：直接创建大量 .jpg，仅用于与 Pack 的文件数量和磁盘开销做基准对照。");
    Tip(applyPreset, "预设来自原“图像pack包模式文件格式说明”的测试范围。");
    g->addWidget(new QLabel("输出根目录"), 0, 0); g->addWidget(m_stressOutputDir, 0, 1, 1, 4); g->addWidget(out, 0, 5);
    g->addWidget(new QLabel("测试JPEG"), 1, 0); g->addWidget(m_stressJpegPath, 1, 1, 1, 4); g->addWidget(jpg, 1, 5);
    g->addWidget(new QLabel("模式"), 2, 0); g->addWidget(m_stressMode, 2, 1); g->addWidget(new QLabel("预设"), 2, 2); g->addWidget(m_stressPreset, 2, 3, 1, 2); g->addWidget(applyPreset, 2, 5);
    g->addWidget(new QLabel("fileTimeTag"), 3, 0); g->addWidget(m_stressTag, 3, 1, 1, 2);
    root->addWidget(io);

    QGroupBox* params = new QGroupBox("写入参数", page);
    QGridLayout* p = new QGridLayout(params);
    m_stressCount = new QSpinBox(params); m_stressCount->setRange(1, 2000000); m_stressCount->setValue(1000);
    m_stressFps = new QSpinBox(params); m_stressFps->setRange(0, 2000); m_stressFps->setValue(0); m_stressFps->setSpecialValueText("0 = 不限速");
    m_stressFlushEvery = new QSpinBox(params); m_stressFlushEvery->setRange(1, 10000); m_stressFlushEvery->setValue(20);
    m_stressChunk = new QSpinBox(params); m_stressChunk->setRange(1, 5000); m_stressChunk->setValue(200);
    m_stressSourceStart = new QLineEdit("1", params);
    m_stressTimeStart = new QLineEdit(QDateTime::currentDateTime().toString("yyyyMMddHHmmsszzz"), params);
    m_stressTimeStep = new QLineEdit("1", params);
    Tip(m_stressFps, "目标 FPS：0 表示不限速压力测试；大于 0 时测试器按目标帧率节奏写入。32/64/100fps 可直接测试采集场景。");
    Tip(m_stressFlushEvery, "Pack 模式每 N 张主动 ImagePack_Flush。用于模拟采集程序定期发布已提交索引。");
    Tip(m_stressChunk, "不限速模式每次事件循环连续 Append 的张数。目标 FPS>0 时固定单帧节奏，此参数忽略。");
    p->addWidget(new QLabel("总张数"), 0, 0); p->addWidget(m_stressCount, 0, 1);
    p->addWidget(new QLabel("目标FPS"), 0, 2); p->addWidget(m_stressFps, 0, 3);
    p->addWidget(new QLabel("Flush间隔"), 0, 4); p->addWidget(m_stressFlushEvery, 0, 5);
    p->addWidget(new QLabel("不限速Chunk"), 1, 0); p->addWidget(m_stressChunk, 1, 1);
    p->addWidget(new QLabel("sourceIndex起始"), 1, 2); p->addWidget(m_stressSourceStart, 1, 3);
    p->addWidget(new QLabel("timeValue起始"), 2, 0); p->addWidget(m_stressTimeStart, 2, 1, 1, 2);
    p->addWidget(new QLabel("timeValue步长"), 2, 3); p->addWidget(m_stressTimeStep, 2, 4);
    root->addWidget(params);

    QGroupBox* checks = new QGroupBox("读写联动 / 写后检查", page);
    QGridLayout* c = new QGridLayout(checks);
    m_stressLiveRead = new QCheckBox("写入时读端 Refresh", checks); m_stressLiveRead->setChecked(true);
    m_stressRefreshEvery = new QSpinBox(checks); m_stressRefreshEvery->setRange(1, 100000); m_stressRefreshEvery->setValue(100);
    m_stressAutoVerify = new QCheckBox("写完自动 Verify", checks); m_stressAutoVerify->setChecked(true);
    m_stressVerifyLevel = new QComboBox(checks);
    m_stressVerifyLevel->addItem("0 - STRUCTURE", IMAGEPACK_API_VERIFY_STRUCTURE);
    m_stressVerifyLevel->addItem("1 - JPEG MARKER", IMAGEPACK_API_VERIFY_JPEG_MARKER);
    m_stressVerifyLevel->addItem("2 - JPEG DECODE (WIC)", IMAGEPACK_API_VERIFY_JPEG_DECODE);
    m_stressSequentialRead = new QCheckBox("写完顺序读取全部", checks); m_stressSequentialRead->setChecked(true);
    m_stressRandomReads = new QSpinBox(checks); m_stressRandomReads->setRange(0, 100000); m_stressRandomReads->setValue(1000);
    Tip(m_stressLiveRead, "Pack 模式使用独立 reader handle，周期 ImagePack_Refresh，验证“边写边读”与已提交快照。");
    Tip(m_stressAutoVerify, "写端 Close 后对最终包执行 ImagePack_Verify。大数据量 + JPEG_DECODE 会显著增加耗时。");
    Tip(m_stressSequentialRead, "写后通过 DLL 顺序读取每一张 JPEG，并统计读取吞吐率。");
    Tip(m_stressRandomReads, "写后随机读取指定次数；0 表示跳过随机读取。");
    c->addWidget(m_stressLiveRead, 0, 0); c->addWidget(new QLabel("每N张刷新"), 0, 1); c->addWidget(m_stressRefreshEvery, 0, 2);
    c->addWidget(m_stressAutoVerify, 0, 3); c->addWidget(m_stressVerifyLevel, 0, 4);
    c->addWidget(m_stressSequentialRead, 1, 0); c->addWidget(new QLabel("随机读取次数"), 1, 1); c->addWidget(m_stressRandomReads, 1, 2);
    root->addWidget(checks);

    QHBoxLayout* controls = new QHBoxLayout();
    m_stressStartButton = new QPushButton("开始测试", page);
    m_stressStopButton = new QPushButton("停止", page);
    m_stressStopButton->setEnabled(false);
    m_stressProgress = new QProgressBar(page);
    m_stressStatus = new QLabel("未运行", page);
    controls->addWidget(m_stressStartButton);
    controls->addWidget(m_stressStopButton);
    controls->addWidget(m_stressProgress, 1);
    controls->addWidget(m_stressStatus);
    root->addLayout(controls);

    m_stressLog = new QTextEdit(page);
    m_stressLog->setReadOnly(true);
    root->addWidget(m_stressLog, 1);

    connect(out, &QPushButton::clicked, this, &ImagePackTesterWindow::SelectStressOutputDir);
    connect(jpg, &QPushButton::clicked, this, &ImagePackTesterWindow::SelectStressJpeg);
    connect(applyPreset, &QPushButton::clicked, this, &ImagePackTesterWindow::ApplyStressPreset);
    connect(m_stressStartButton, &QPushButton::clicked, this, &ImagePackTesterWindow::StartStress);
    connect(m_stressStopButton, &QPushButton::clicked, this, &ImagePackTesterWindow::StopStress);
    return page;
}

/*
 * 功能：查询 Writer 的打开状态、模式和当前图片数，并刷新写入页状态栏。
 */
void ImagePackTesterWindow::UpdateWriteStatus()
{
    if (!m_writer) { m_writeStatus->setText("handle=NULL"); return; }
    IMAGEPACK_I32 mode = 0, open = 0;
    IMAGEPACK_U64 count = 0;
    ImagePack_GetOpenMode(m_writer, &mode);
    ImagePack_IsOpen(m_writer, &open);
    if (open) ImagePack_GetImageCount(m_writer, &count);
    m_writeStatus->setText(QString("open=%1 mode=%2 committed=%3 JPEG=%4").arg(open).arg(mode).arg(U64Text(count)).arg(m_jpegPath));
}

/*
 * 功能：查询 Reader 的打开状态、模式和当前快照图片数，并刷新读取页状态栏。
 */
void ImagePackTesterWindow::UpdateReadStatus()
{
    if (!m_reader) { m_readStatus->setText("handle=NULL"); return; }
    IMAGEPACK_I32 mode = 0, open = 0;
    IMAGEPACK_U64 count = 0;
    ImagePack_GetOpenMode(m_reader, &mode);
    ImagePack_IsOpen(m_reader, &open);
    if (open) ImagePack_GetImageCount(m_reader, &count);
    m_readStatus->setText(QString("open=%1 mode=%2 count=%3").arg(open).arg(mode).arg(U64Text(count)));
}

/*
 * 功能：显式关闭/销毁旧 Writer 句柄并重新 ImagePack_Create，用于测试 DLL 生命周期接口。
 */
void ImagePackTesterWindow::RecreateWriterHandle()
{
    if (m_writer) { ImagePack_Close(m_writer); ImagePack_Destroy(m_writer); }
    m_writerIndexPath.clear();
    m_writer = ImagePack_Create();
    Log(m_writeLog, QString("Destroy + Create => handle=%1").arg(m_writer ? "OK" : "NULL"));
    UpdateWriteStatus();
}

/*
 * 功能：调用 ImagePack_GetOpenMode / ImagePack_IsOpen 显示 Writer 当前状态。
 */
void ImagePackTesterWindow::ShowWriterState()
{
    IMAGEPACK_I32 mode = -1, open = -1;
    int r1 = ImagePack_GetOpenMode(m_writer, &mode);
    int r2 = ImagePack_IsOpen(m_writer, &open);
    Log(m_writeLog, QString("GetOpenMode ret=%1 mode=%2; IsOpen ret=%3 open=%4").arg(r1).arg(mode).arg(r2).arg(open));
}

/*
 * 功能：显示 Writer 句柄最近一次 DLL 错误文本。
 */
void ImagePackTesterWindow::ShowWriterLastError()
{
    Log(m_writeLog, "GetLastError => " + LastError(m_writer));
}

/*
 * 功能：弹出目录选择框，选择新 ImagePack 的输出目录。
 */
void ImagePackTesterWindow::SelectWriteDir()
{
    m_writeDir->setText(QFileDialog::getExistingDirectory(this, "输出目录"));
}

/*
 * 功能：选择单张 JPEG，供单张/重复写入测试使用。
 */
void ImagePackTesterWindow::SelectJpeg()
{
    m_jpegPath = QFileDialog::getOpenFileName(this, "JPEG", QString(), "JPEG (*.jpg *.jpeg)");
    UpdateWriteStatus();
}

/*
 * 功能：选择真实图片目录并统计可写入的 JPG/JPEG 数量。
 */
void ImagePackTesterWindow::SelectImageDirectory()
{
    const QString path = QFileDialog::getExistingDirectory(this, "选择真实图片目录", m_imageDir->text());
    if (path.isEmpty()) return;

    m_imageDir->setText(path);

    QDir dir(path);
    QStringList filters;
    filters << "*.jpg" << "*.jpeg" << "*.JPG" << "*.JPEG";
    const QFileInfoList files = dir.entryInfoList(filters, QDir::Files | QDir::Readable, QDir::Name | QDir::IgnoreCase);
    m_dirStatus->setText(QString("已选择目录，共找到 %1 张 JPG/JPEG（本层目录）").arg(files.size()));
    m_dirProgress->setRange(0, qMax(1, files.size()));
    m_dirProgress->setValue(0);
    Log(m_writeLog, QString("图片目录: %1，找到 %2 张 JPEG").arg(path).arg(files.size()));
}

/*
 * 功能：调用 ImagePack_OpenWriter 创建新的 .jph/.jpd 图片包写入会话，并记录本窗口 Writer 的索引路径。
 */
void ImagePackTesterWindow::OpenWriter()
{
    IMAGEPACK_U64 createTime = 0;
    if (!ParseU64(m_writeCreateTime, createTime, "createTimeValue", m_writeLog)) return;
    QByteArray dir = Utf8(m_writeDir->text());
    QByteArray tag = Utf8(m_writeTag->text());
    int r = ImagePack_OpenWriter(m_writer, dir.constData(), tag.constData(), createTime);
    if (r == IMAGEPACK_OK)
        m_writerIndexPath = QDir::cleanPath(QDir(m_writeDir->text()).filePath(QString("img_%1.jph").arg(m_writeTag->text().trimmed())));
    Log(m_writeLog, QString("OpenWriter ret=%1 (%2) %3").arg(r).arg(ResultText(r)).arg(r ? LastError(m_writer) : "OK"));
    UpdateWriteStatus();
    if (m_realtimeRunning) UpdateRealtimeStatus();
}

/*
 * 功能：读取当前测试 JPEG，并调用一次 ImagePack_Append 写入 sourceIndex/timeValue 和 JPEG 数据。
 */
void ImagePackTesterWindow::AppendOne()
{
    QByteArray data;
    if (!LoadFile(m_jpegPath, data)) { Log(m_writeLog, "请选择有效 JPEG"); return; }
    IMAGEPACK_U64 source = 0, time = 0;
    if (!ParseU64(m_source, source, "sourceIndex", m_writeLog) || !ParseU64(m_time, time, "timeValue", m_writeLog)) return;
    int r = ImagePack_Append(m_writer, source, time, reinterpret_cast<const IMAGEPACK_U8*>(data.constData()), (IMAGEPACK_U32)data.size());
    Log(m_writeLog, QString("Append ret=%1 (%2) %3").arg(r).arg(ResultText(r)).arg(r ? LastError(m_writer) : "OK"));
    UpdateWriteStatus();
}

/*
 * 功能：使用同一 JPEG 连续调用 ImagePack_Append，主要用于快速功能或纯写入性能测试。
 */
void ImagePackTesterWindow::AppendBatch()
{
    QByteArray data;
    if (!LoadFile(m_jpegPath, data)) { Log(m_writeLog, "请选择有效 JPEG"); return; }
    IMAGEPACK_U64 source = 0, time = 0;
    if (!ParseU64(m_source, source, "sourceIndex", m_writeLog) || !ParseU64(m_time, time, "timeValue", m_writeLog)) return;
    int r = IMAGEPACK_OK;
    for (int i = 0; i < m_batch->value(); ++i)
    {
        r = ImagePack_Append(m_writer, source + (IMAGEPACK_U64)i, time + (IMAGEPACK_U64)i,
            reinterpret_cast<const IMAGEPACK_U8*>(data.constData()), (IMAGEPACK_U32)data.size());
        if (r != IMAGEPACK_OK) break;
        if ((i % 200) == 0) QApplication::processEvents();
    }
    Log(m_writeLog, QString("批量 Append ret=%1 (%2) %3").arg(r).arg(ResultText(r)).arg(r ? LastError(m_writer) : "OK"));
    UpdateWriteStatus();
}

/*
 * 功能：遍历真实图片目录，逐张读取不同 JPEG，解析业务索引/时间并 Append；按设定周期 Flush，同时统计进度和吞吐。
 * 关键点：按文件名排序逐张读取，优先解析文件名中的 sourceIndex/timeValue；每 N 张 Flush 发布索引。
 * 内存策略：每次循环只持有当前 JPEG 的 QByteArray，不把整个目录一次性加载到内存。
 */
void ImagePackTesterWindow::AppendDirectory()
{
    // 先确认 Writer 已经通过 OpenWriter 打开。
    IMAGEPACK_I32 isOpen = 0;
    IMAGEPACK_I32 mode = IMAGEPACK_API_MODE_NONE;
    ImagePack_IsOpen(m_writer, &isOpen);
    ImagePack_GetOpenMode(m_writer, &mode);
    if (!isOpen || mode != IMAGEPACK_API_MODE_WRITE)
    {
        Log(m_writeLog, "目录批量写入前请先点击 OpenWriter。当前 Writer 尚未处于写模式。");
        return;
    }

    const QString imageDir = m_imageDir->text().trimmed();
    if (imageDir.isEmpty() || !QDir(imageDir).exists())
    {
        Log(m_writeLog, "请先选择有效的图片目录。");
        return;
    }

    IMAGEPACK_U64 fallbackSourceStart = 0;
    IMAGEPACK_U64 fallbackTimeStart = 0;
    if (!ParseU64(m_source, fallbackSourceStart, "sourceIndex 起始值", m_writeLog) ||
        !ParseU64(m_time, fallbackTimeStart, "timeValue 起始值", m_writeLog))
    {
        return;
    }

    // 【目录扫描算法】只扫描当前目录中的 JPG/JPEG，并按文件名排序。
    // 排序很重要：globalIndex 的生成顺序就是这里的遍历顺序，便于后续与原始图片目录逐张核对。
    QDir dir(imageDir);
    QStringList filters;
    filters << "*.jpg" << "*.jpeg" << "*.JPG" << "*.JPEG";
    const QFileInfoList files = dir.entryInfoList(filters, QDir::Files | QDir::Readable, QDir::Name | QDir::IgnoreCase);
    if (files.isEmpty())
    {
        Log(m_writeLog, "所选目录没有找到 JPG/JPEG 图片。");
        m_dirStatus->setText("目录中没有 JPG/JPEG");
        return;
    }

    const int flushEvery = qMax(1, m_dirFlushEvery->value());
    // 模拟采集帧率。
// 0 表示不限速；大于 0 时按照目标 FPS 控制写入节奏。
    const int targetFps = m_dirFps->value();
    m_dirProgress->setRange(0, files.size());
    m_dirProgress->setValue(0);

    QProgressDialog progress("正在把目录中的真实图片写入 ImagePack...", "取消", 0, files.size(), this);
    progress.setWindowTitle("目录批量写入");
    progress.setWindowModality(Qt::NonModal);
    progress.setMinimumDuration(0);
    progress.setValue(0);

    QElapsedTimer timer;
    timer.start();

    IMAGEPACK_U64 successCount = 0;
    IMAGEPACK_U64 readFailedCount = 0;
    IMAGEPACK_U64 parsedNameCount = 0;
    IMAGEPACK_U64 fallbackNameCount = 0;
    IMAGEPACK_U64 totalBytes = 0;
    int lastResult = IMAGEPACK_OK;
    bool cancelled = false;

    Log(m_writeLog, QString("开始目录批量写入：%1，共 %2 张，Flush 间隔=%3")
        .arg(imageDir).arg(files.size()).arg(flushEvery));

    for (int i = 0; i < files.size(); ++i)
    {
        QApplication::processEvents();
        if (progress.wasCanceled())
        {
            cancelled = true;
            break;
        }

        const QFileInfo& info = files[i];
        QByteArray jpegData;
        if (!LoadFile(info.absoluteFilePath(), jpegData))
        {
            ++readFailedCount;
            Log(m_writeLog, QString("跳过：无法读取或空文件：%1").arg(info.fileName()));
            progress.setValue(i + 1);
            m_dirProgress->setValue(i + 1);
            continue;
        }

        // 【业务元数据解析】优先从文件名读取 sourceIndex/timeValue。
        // 如果文件名不是约定格式，则退化为“页面起始值 + 当前顺序号”，保证图片仍可写入而不会丢失。
        IMAGEPACK_U64 sourceIndex = fallbackSourceStart + (IMAGEPACK_U64)i;
        IMAGEPACK_U64 timeValue = fallbackTimeStart + (IMAGEPACK_U64)i;
        if (ParseMetaFromImageFileName(info, sourceIndex, timeValue))
            ++parsedNameCount;
        else
            ++fallbackNameCount;

        lastResult = ImagePack_Append(
            m_writer,
            sourceIndex,
            timeValue,
            reinterpret_cast<const IMAGEPACK_U8*>(jpegData.constData()),
            (IMAGEPACK_U32)jpegData.size());

        if (lastResult != IMAGEPACK_OK)
        {
            Log(m_writeLog, QString("Append 失败：文件=%1 ret=%2 (%3) %4")
                .arg(info.fileName())
                .arg(lastResult)
                .arg(ResultText(lastResult))
                .arg(LastError(m_writer)));
            break;
        }

        ++successCount;
        totalBytes += (IMAGEPACK_U64)jpegData.size();

        // 【Flush 发布策略】Append 先追加数据；达到设定批次后再 Flush。
        // Flush 的意义不仅是刷盘，还会发布新的索引记录，使另一个 Reader 通过 Refresh 看到这些新图片。
        // Flush 越频繁实时延迟越低，但磁盘同步开销通常越高，因此该参数需要通过压力测试权衡。
        if ((successCount % (IMAGEPACK_U64)flushEvery) == 0)
        {
            lastResult = ImagePack_Flush(m_writer);
            if (lastResult != IMAGEPACK_OK)
            {
                Log(m_writeLog, QString("自动 Flush 失败 ret=%1 (%2) %3")
                    .arg(lastResult).arg(ResultText(lastResult)).arg(LastError(m_writer)));
                break;
            }
        }

        progress.setValue(i + 1);
        m_dirProgress->setValue(i + 1);

        if (((i + 1) % 20) == 0 || i + 1 == files.size())
        {
            const double seconds = qMax<qint64>(1, timer.elapsed()) / 1000.0;
            const double imagesPerSecond = successCount / seconds;
            const double mb = (double)totalBytes / (1024.0 * 1024.0);
            m_dirStatus->setText(
                QString("进度 %1/%2；成功 %3；读文件失败 %4；已写 %5 MB；速度 %6 张/s")
                .arg(i + 1)
                .arg(files.size())
                .arg(U64Text(successCount))
                .arg(U64Text(readFailedCount))
                .arg(mb, 0, 'f', 2)
                .arg(imagesPerSecond, 0, 'f', 1));
        }

        // ------------------------------------------------------------
        // 模拟真实采集设备的写入帧率。
        // ------------------------------------------------------------
        //
        // 例如 targetFps = 32：
        // 第 1 张理论完成时间约为 31.25ms
        // 第 2 张理论完成时间约为 62.50ms
        // 第 3 张理论完成时间约为 93.75ms
        //
        // 这里使用“累计理论时间”控制，而不是每张固定 sleep(31ms)。
        // 这样可以避免文件读取、Append、Flush 本身耗时造成长期时间漂移。
        //
        // 等待期间持续 processEvents()，所以：
        // 1. 用户仍然可以切换到读取页；
        // 2. Reader 的实时 Refresh QTimer 仍然可以触发；
        // 3. 界面不会完全卡死。
        //
        if (targetFps > 0)
        {
            const qint64 expectedElapsedMs =
                (qint64)((i + 1) * 1000.0 / (double)targetFps);

            while (timer.elapsed() < expectedElapsedMs)
            {
                QApplication::processEvents(
                    QEventLoop::AllEvents,
                    5);

                QThread::msleep(1);

                // 等待期间用户仍然可以点击取消。
                if (progress.wasCanceled())
                {
                    cancelled = true;
                    break;
                }
            }

            if (cancelled)
                break;
        }
    }

    // 无论正常结束还是用户取消，只要已经成功写过图片，就发布最后不足一个 Flush 周期的记录。
    if (successCount > 0 && lastResult == IMAGEPACK_OK)
    {
        lastResult = ImagePack_Flush(m_writer);
        if (lastResult != IMAGEPACK_OK)
        {
            Log(m_writeLog, QString("最终 Flush 失败 ret=%1 (%2) %3")
                .arg(lastResult).arg(ResultText(lastResult)).arg(LastError(m_writer)));
        }
    }

    progress.setValue(files.size());

    const double seconds = timer.elapsed() / 1000.0;
    const double mb = (double)totalBytes / (1024.0 * 1024.0);
    const double imagesPerSecond = seconds > 0.0 ? (double)successCount / seconds : 0.0;
    const double mbPerSecond = seconds > 0.0 ? mb / seconds : 0.0;

    const QString conclusion = QString(
        "%1：目录图片=%2，成功写入=%3，读取失败=%4，文件名解析=%5，回退顺序值=%6，数据=%7 MB，耗时=%8 s，速度=%9 张/s，吞吐=%10 MB/s")
        .arg(cancelled ? "用户取消" : (lastResult == IMAGEPACK_OK ? "目录写入完成" : "目录写入中止"))
        .arg(files.size())
        .arg(U64Text(successCount))
        .arg(U64Text(readFailedCount))
        .arg(U64Text(parsedNameCount))
        .arg(U64Text(fallbackNameCount))
        .arg(mb, 0, 'f', 2)
        .arg(seconds, 0, 'f', 3)
        .arg(imagesPerSecond, 0, 'f', 1)
        .arg(mbPerSecond, 0, 'f', 2);

    m_dirStatus->setText(conclusion);
    Log(m_writeLog, conclusion);
    Log(m_writeLog, "目录批量写入不会自动 Close Writer；你可以继续切到读取页测试 Refresh，最后再手动 Close。");
    UpdateWriteStatus();
    if (m_realtimeRunning) UpdateRealtimeStatus();
}

/*
 * 功能：调用 ImagePack_Flush：把当前写入数据刷盘并发布索引，使独立 Reader 在 Refresh 后可见。
 */
void ImagePackTesterWindow::FlushWriter()
{
    int r = ImagePack_Flush(m_writer);
    Log(m_writeLog, QString("Flush ret=%1 (%2) %3").arg(r).arg(ResultText(r)).arg(r ? LastError(m_writer) : "OK"));
    UpdateWriteStatus();
    if (m_realtimeRunning) UpdateRealtimeStatus();
}

/*
 * 功能：调用 ImagePack_Close 正常结束 Writer；写模式会完成最后一次提交/刷盘。
 */
void ImagePackTesterWindow::CloseWriter()
{
    int r = ImagePack_Close(m_writer);
    Log(m_writeLog, QString("Close ret=%1 (%2) %3").arg(r).arg(ResultText(r)).arg(r ? LastError(m_writer) : "OK"));
    UpdateWriteStatus();
    if (m_realtimeRunning) UpdateRealtimeStatus();
}

/*
 * 功能：关闭并销毁旧 Reader 后重新创建句柄，同时停止实时浏览，保证读取测试状态干净。
 */
void ImagePackTesterWindow::RecreateReaderHandle()
{
    StopRealtimeBrowse();
    if (m_reader) { ImagePack_Close(m_reader); ImagePack_Destroy(m_reader); }
    m_reader = ImagePack_Create();
    ClearPreview();
    Log(m_readLog, QString("Destroy + Create => handle=%1").arg(m_reader ? "OK" : "NULL"));
    UpdateReadStatus();
}

/*
 * 功能：显示 Reader 当前是否打开及打开模式。
 */
void ImagePackTesterWindow::ShowReaderState()
{
    IMAGEPACK_I32 mode = -1, open = -1;
    int r1 = ImagePack_GetOpenMode(m_reader, &mode);
    int r2 = ImagePack_IsOpen(m_reader, &open);
    Log(m_readLog, QString("GetOpenMode ret=%1 mode=%2; IsOpen ret=%3 open=%4").arg(r1).arg(mode).arg(r2).arg(open));
}

/*
 * 功能：显示 Reader 最近一次 DLL 错误文本。
 */
void ImagePackTesterWindow::ShowReaderLastError()
{
    Log(m_readLog, "GetLastError => " + LastError(m_reader));
}

/*
 * 功能：选择待读取的 .jph 索引文件。
 */
void ImagePackTesterWindow::SelectIndex()
{
    m_index->setText(QFileDialog::getOpenFileName(this, "选择索引", QString(), "ImagePack (*.jph)"));
}

/*
 * 功能：调用 ImagePack_OpenReader 建立读取快照，并初始化浏览/实时读取状态。
 */
void ImagePackTesterWindow::OpenReader()
{
    StopRealtimeBrowse();
    QByteArray path = Utf8(m_index->text());
    int r = ImagePack_OpenReader(m_reader, path.constData());
    if (r == IMAGEPACK_OK)
    {
        ClearPreview();
        ResetRealtimeState();
        IMAGEPACK_U64 count = 0;
        if (ImagePack_GetImageCount(m_reader, &count) == IMAGEPACK_OK)
            m_realtimeLastSeenCount = count;
    }
    Log(m_readLog, QString("OpenReader ret=%1 (%2) %3").arg(r).arg(ResultText(r)).arg(r ? LastError(m_reader) : "OK"));
    UpdateReadStatus();
    UpdateRealtimeStatus();
}

/*
 * 功能：手动调用 ImagePack_Refresh 获取 Writer 最新已发布索引，并刷新当前图片数量。
 */
void ImagePackTesterWindow::RefreshReader()
{
    IMAGEPACK_I32 reset = 0;
    int r = ImagePack_Refresh(m_reader, &reset);
    Log(m_readLog, QString("Refresh ret=%1 (%2) reset=%3 %4").arg(r).arg(ResultText(r)).arg(reset).arg(r ? LastError(m_reader) : "OK"));
    if (r == IMAGEPACK_OK && !m_realtimeRunning)
    {
        IMAGEPACK_U64 count = 0;
        if (ImagePack_GetImageCount(m_reader, &count) == IMAGEPACK_OK)
            m_realtimeLastSeenCount = count;
    }
    UpdateReadStatus();
    UpdateRealtimeStatus();
}

/*
 * 功能：调用 ImagePack_GetPackInfo 获取包级元信息，如创建时间、图像数和 JPD 分卷数。
 */
void ImagePackTesterWindow::PackInfo()
{
    IMAGEPACK_API_PACK_INFO info = { sizeof(info) };
    int r = ImagePack_GetPackInfo(m_reader, &info);
    if (r != IMAGEPACK_OK) Log(m_readLog, QString("GetPackInfo ret=%1 %2").arg(r).arg(LastError(m_reader)));
    else Log(m_readLog, QString("create=%1 count=%2 dataFileCount=%3").arg(U64Text(info.createTimeValue)).arg(U64Text(info.imageCount)).arg(info.dataFileCount));
}

/*
 * 功能：调用 ImagePack_GetImageCount 获取 Reader 当前快照中的图片数量。
 */
void ImagePackTesterWindow::ReadCount()
{
    IMAGEPACK_U64 count = 0;
    int r = ImagePack_GetImageCount(m_reader, &count);
    Log(m_readLog, r ? QString("GetImageCount ret=%1 %2").arg(r).arg(LastError(m_reader)) : QString("GetImageCount=%1").arg(U64Text(count)));
    UpdateReadStatus();
}

/*
 * 功能：把 IMAGEPACK_API_IMAGE_INFO 列表填充到结果表格，并保留 globalIndex 作为后续预览/浏览依据。
 */
void ImagePackTesterWindow::FillTable(const std::vector<IMAGEPACK_API_IMAGE_INFO>& values)
{
    m_table->setUpdatesEnabled(false);
    m_table->clearContents();
    m_table->setRowCount((int)values.size());
    for (int row = 0; row < (int)values.size(); ++row)
    {
        const IMAGEPACK_API_IMAGE_INFO& info = values[(size_t)row];
        IMAGEPACK_U64 columns[6] = { info.globalIndex, info.sourceIndex, info.timeValue, info.dataFileNumber, info.dataOffset, info.jpegSize };
        for (int col = 0; col < 6; ++col)
        {
            QTableWidgetItem* item = new QTableWidgetItem(U64Text(columns[col]));
            item->setTextAlignment(Qt::AlignCenter);
            m_table->setItem(row, col, item);
        }
    }
    m_table->setUpdatesEnabled(true);

    if (m_hasPreview)
        SyncPreviewTableSelection(m_currentPreviewIndex);
}

/*
 * 功能：按指定 globalIndex 获取一条图片元信息并显示在结果表。
 */
void ImagePackTesterWindow::GetInfo()
{
    IMAGEPACK_U64 index = 0;
    if (!ParseU64(m_global, index, "globalIndex", m_readLog)) return;
    IMAGEPACK_API_IMAGE_INFO info = { sizeof(info) };
    int r = ImagePack_GetImageInfo(m_reader, index, &info);
    if (r) Log(m_readLog, QString("GetImageInfo ret=%1 %2").arg(r).arg(LastError(m_reader)));
    else FillTable(std::vector<IMAGEPACK_API_IMAGE_INFO>(1, info));
}

/*
 * 功能：获取当前快照第一张图片的元信息。
 */
void ImagePackTesterWindow::GetFirst()
{
    IMAGEPACK_API_IMAGE_INFO info = { sizeof(info) };
    int r = ImagePack_GetFirstImageInfo(m_reader, &info);
    if (r) Log(m_readLog, QString("GetFirst ret=%1 %2").arg(r).arg(LastError(m_reader)));
    else FillTable(std::vector<IMAGEPACK_API_IMAGE_INFO>(1, info));
}

/*
 * 功能：获取当前快照最后一张图片的元信息，常用于实时场景快速定位最新帧。
 */
void ImagePackTesterWindow::GetLast()
{
    IMAGEPACK_API_IMAGE_INFO info = { sizeof(info) };
    int r = ImagePack_GetLastImageInfo(m_reader, &info);
    if (r) Log(m_readLog, QString("GetLast ret=%1 %2").arg(r).arg(LastError(m_reader)));
    else FillTable(std::vector<IMAGEPACK_API_IMAGE_INFO>(1, info));
}

/*
 * 功能：从 beginGlobalIndex 开始分页获取最多 maxCount 条图片元信息。
 */
void ImagePackTesterWindow::GetList()
{
    IMAGEPACK_U64 begin = 0, maximum = 0;
    if (!ParseU64(m_begin, begin, "begin", m_readLog) || !ParseU64(m_max, maximum, "max", m_readLog)) return;
    IMAGEPACK_U64 total = 0, written = 0;
    int r = ImagePack_GetImageList(m_reader, begin, maximum, NULL, 0, &written, &total);
    if (r != IMAGEPACK_OK) { Log(m_readLog, QString("GetImageList(size) ret=%1 %2").arg(r).arg(LastError(m_reader))); return; }
    std::vector<IMAGEPACK_API_IMAGE_INFO> list((size_t)total);
    r = ImagePack_GetImageList(m_reader, begin, maximum, list.empty() ? NULL : &list[0], total, &written, &total);
    list.resize((size_t)written);
    FillTable(list);
    Log(m_readLog, QString("GetImageList ret=%1 rows=%2 total=%3").arg(r).arg(U64Text(written)).arg(U64Text(total)));
}

/*
 * 功能：按 sourceIndex 查询全部匹配图片元信息。
 */
void ImagePackTesterWindow::FindSource()
{
    IMAGEPACK_U64 key = 0;
    if (!ParseU64(m_findSource, key, "sourceIndex", m_readLog)) return;
    IMAGEPACK_U64 total = 0, written = 0;
    int r = ImagePack_FindBySourceIndex(m_reader, key, NULL, 0, &written, &total);
    if (r != IMAGEPACK_OK) { Log(m_readLog, QString("FindSource(size) ret=%1 %2").arg(r).arg(LastError(m_reader))); return; }
    std::vector<IMAGEPACK_API_IMAGE_INFO> list((size_t)total);
    r = ImagePack_FindBySourceIndex(m_reader, key, list.empty() ? NULL : &list[0], total, &written, &total);
    list.resize((size_t)written);
    FillTable(list);
    Log(m_readLog, QString("FindSource ret=%1 rows=%2").arg(r).arg(U64Text(written)));
}

/*
 * 功能：按 timeValue 精确查询全部匹配图片元信息。
 */
void ImagePackTesterWindow::FindTime()
{
    IMAGEPACK_U64 key = 0;
    if (!ParseU64(m_findTime, key, "timeValue", m_readLog)) return;
    IMAGEPACK_U64 total = 0, written = 0;
    int r = ImagePack_FindByTimeValue(m_reader, key, NULL, 0, &written, &total);
    if (r != IMAGEPACK_OK) { Log(m_readLog, QString("FindTime(size) ret=%1 %2").arg(r).arg(LastError(m_reader))); return; }
    std::vector<IMAGEPACK_API_IMAGE_INFO> list((size_t)total);
    r = ImagePack_FindByTimeValue(m_reader, key, list.empty() ? NULL : &list[0], total, &written, &total);
    list.resize((size_t)written);
    FillTable(list);
    Log(m_readLog, QString("FindTime ret=%1 rows=%2").arg(r).arg(U64Text(written)));
}

/*
 * 功能：按 [beginTimeValue, endTimeValue] 闭区间查询图片元信息。
 */
void ImagePackTesterWindow::FindTimeRange()
{
    IMAGEPACK_U64 begin = 0, end = 0;
    if (!ParseU64(m_beginTime, begin, "beginTime", m_readLog) || !ParseU64(m_endTime, end, "endTime", m_readLog)) return;
    IMAGEPACK_U64 total = 0, written = 0;
    int r = ImagePack_FindByTimeRange(m_reader, begin, end, NULL, 0, &written, &total);
    if (r != IMAGEPACK_OK) { Log(m_readLog, QString("FindTimeRange(size) ret=%1 %2").arg(r).arg(LastError(m_reader))); return; }
    std::vector<IMAGEPACK_API_IMAGE_INFO> list((size_t)total);
    r = ImagePack_FindByTimeRange(m_reader, begin, end, list.empty() ? NULL : &list[0], total, &written, &total);
    list.resize((size_t)written);
    FillTable(list);
    Log(m_readLog, QString("FindTimeRange ret=%1 rows=%2").arg(r).arg(U64Text(written)));
}

/*
 * 功能：查询与目标 timeValue 最接近的一张图片，并同时返回绝对时间差。
 */
void ImagePackTesterWindow::FindNearestTime()
{
    IMAGEPACK_U64 target = 0;
    if (!ParseU64(m_nearestTime, target, "nearestTime", m_readLog)) return;
    IMAGEPACK_API_IMAGE_INFO info = { sizeof(info) };
    IMAGEPACK_U64 diff = 0;
    int r = ImagePack_FindNearestByTimeValue(m_reader, target, &info, &diff);
    if (r) Log(m_readLog, QString("FindNearest ret=%1 %2").arg(r).arg(LastError(m_reader)));
    else
    {
        FillTable(std::vector<IMAGEPACK_API_IMAGE_INFO>(1, info));
        Log(m_readLog, QString("nearest globalIndex=%1 timeValue=%2 absDiff=%3").arg(U64Text(info.globalIndex)).arg(U64Text(info.timeValue)).arg(U64Text(diff)));
    }
}

/*
 * 功能：查询指定 globalIndex 的 JPEG 字节数，用于测试两阶段读取接口。
 */
void ImagePackTesterWindow::GetJpegSize()
{
    IMAGEPACK_U64 index = 0;
    if (!ParseU64(m_global, index, "globalIndex", m_readLog)) return;
    IMAGEPACK_U32 size = 0;
    int r = ImagePack_GetJpegSize(m_reader, index, &size);
    Log(m_readLog, r ? QString("GetJpegSize ret=%1 %2").arg(r).arg(LastError(m_reader)) : QString("GetJpegSize #%1 = %2 bytes").arg(U64Text(index)).arg(size));
}

/*
 * 功能：按 globalIndex 完成“查元信息→查 JPEG 大小→读取 JPEG→Qt 解码→更新预览与详细信息”的完整读取链路。
 * 读取链路：GetImageInfo -> GetJpegSize -> ReadJpeg -> QImage::loadFromData -> 更新图片信息。
 */
void ImagePackTesterWindow::Preview(IMAGEPACK_U64 globalIndex, bool writeLog)
{
    // 【两阶段 JPEG 读取】先拿元信息，再查 JPEG 大小，调用方按大小申请缓冲区，最后 ReadJpeg。
    // DLL 不把内部内存指针交给调用方，从而规避跨 DLL 分配/释放的 ABI 风险。
    IMAGEPACK_API_IMAGE_INFO info = { sizeof(info) };
    int r = ImagePack_GetImageInfo(m_reader, globalIndex, &info);
    if (r != IMAGEPACK_OK)
    {
        Log(m_readLog, QString("GetImageInfo #%1 ret=%2 %3").arg(U64Text(globalIndex)).arg(r).arg(LastError(m_reader)));
        return;
    }

    IMAGEPACK_U32 size = 0;
    r = ImagePack_GetJpegSize(m_reader, globalIndex, &size);
    if (r != IMAGEPACK_OK)
    {
        Log(m_readLog, QString("GetJpegSize #%1 ret=%2 %3").arg(U64Text(globalIndex)).arg(r).arg(LastError(m_reader)));
        return;
    }

    if (size == 0 || size > (IMAGEPACK_U32)INT_MAX)
    {
        Log(m_readLog, QString("JPEG #%1 大小无效: %2").arg(U64Text(globalIndex)).arg(size));
        return;
    }

    QByteArray data((int)size, 0);
    IMAGEPACK_U32 actual = 0;
    r = ImagePack_ReadJpeg(
        m_reader,
        globalIndex,
        reinterpret_cast<IMAGEPACK_U8*>(data.data()),
        size,
        &actual);

    if (r != IMAGEPACK_OK)
    {
        Log(m_readLog, QString("ReadJpeg #%1 ret=%2 %3").arg(U64Text(globalIndex)).arg(r).arg(LastError(m_reader)));
        return;
    }

    QImage image;
    if (!image.loadFromData(
        reinterpret_cast<const uchar*>(data.constData()),
        (int)actual,
        "JPG"))
    {
        Log(m_readLog,
            QString("ReadJpeg #%1 成功，但 Qt JPEG 解码失败")
            .arg(U64Text(globalIndex)));
        return;
    }

    m_previewImage = image;
    m_currentPreviewIndex = globalIndex;
    m_hasPreview = true;
    m_global->setText(U64Text(globalIndex));

    IMAGEPACK_U64 count = 0;
    if (ImagePack_GetImageCount(m_reader, &count) == IMAGEPACK_OK)
        m_previewTotalCount = count;
    else
        m_previewTotalCount = 0;

    FitPreviewImage();
    UpdatePreviewInfo(info, image, actual);
    SyncPreviewTableSelection(globalIndex);

    if (m_preview)
        m_preview->setFocus(Qt::OtherFocusReason);

    if (writeLog)
    {
        Log(m_readLog,
            QString("预览 #%1  source=%2  time=%3  %4x%5  JPEG=%6 bytes")
            .arg(U64Text(info.globalIndex))
            .arg(U64Text(info.sourceIndex))
            .arg(U64Text(info.timeValue))
            .arg(image.width())
            .arg(image.height())
            .arg(actual));
    }

    if (m_realtimeRunning)
        UpdateRealtimeStatus();
}


/*
 * 功能：统一处理图片预览区的鼠标滚轮、键盘翻页以及窗口尺寸变化，实现连续浏览和自动适应窗口。
 */
bool ImagePackTesterWindow::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_preview && event)
    {
        // 【浏览交互统一入口】鼠标滚轮、方向键、PageUp/PageDown/Home/End 都最终调用
        // BrowsePrevious / BrowseNext / Preview，避免不同输入方式各自维护一套索引边界逻辑。
        if (event->type() == QEvent::Wheel)
        {
            QWheelEvent* wheel = static_cast<QWheelEvent*>(event);
            const int delta = wheel->angleDelta().y();
            if (delta > 0)
                BrowsePrevious();
            else if (delta < 0)
                BrowseNext();

            wheel->accept();
            return true;
        }

        if (event->type() == QEvent::KeyPress)
        {
            QKeyEvent* key = static_cast<QKeyEvent*>(event);
            switch (key->key())
            {
            case Qt::Key_Left:
            case Qt::Key_Up:
            case Qt::Key_PageUp:
                BrowsePrevious();
                return true;

            case Qt::Key_Right:
            case Qt::Key_Down:
            case Qt::Key_PageDown:
                BrowseNext();
                return true;

            case Qt::Key_Home:
                Preview(0);
                return true;

            case Qt::Key_End:
            {
                IMAGEPACK_U64 count = 0;
                if (ImagePack_GetImageCount(m_reader, &count) == IMAGEPACK_OK && count > 0)
                    Preview(count - 1);
                return true;
            }

            default:
                break;
            }
        }

        if (event->type() == QEvent::Resize && m_hasPreview)
        {
            FitPreviewImage();
        }
    }

    return QMainWindow::eventFilter(watched, event);
}

/*
 * 功能：浏览上一张图片；实际跳转规则由当前浏览范围（整个包/当前结果表）决定。
 */
void ImagePackTesterWindow::BrowsePrevious()
{
    BrowseRelative(-1);
}

/*
 * 功能：浏览下一张图片；实际跳转规则由当前浏览范围（整个包/当前结果表）决定。
 */
void ImagePackTesterWindow::BrowseNext()
{
    BrowseRelative(1);
}

/*
 * 功能：在“浏览当前结果表”模式下，从当前表格位置按 delta 找到上一/下一条记录的 globalIndex。
 */
bool ImagePackTesterWindow::GetTableBrowseTarget(int delta, IMAGEPACK_U64& target) const
{
    if (!m_table || m_table->rowCount() <= 0)
        return false;

    int currentRow = -1;

    if (m_hasPreview)
    {
        for (int row = 0; row < m_table->rowCount(); ++row)
        {
            QTableWidgetItem* item = m_table->item(row, 0);
            if (!item) continue;

            bool ok = false;
            const IMAGEPACK_U64 value = (IMAGEPACK_U64)item->text().toULongLong(&ok);
            if (ok && value == m_currentPreviewIndex)
            {
                currentRow = row;
                break;
            }
        }
    }

    if (currentRow < 0)
    {
        const QList<QTableWidgetItem*> selected = m_table->selectedItems();
        if (!selected.isEmpty())
            currentRow = selected.first()->row();
    }

    if (currentRow < 0)
        currentRow = (delta > 0) ? -1 : m_table->rowCount();

    const int targetRow = currentRow + delta;
    if (targetRow < 0 || targetRow >= m_table->rowCount())
        return false;

    QTableWidgetItem* item = m_table->item(targetRow, 0);
    if (!item)
        return false;

    bool ok = false;
    const qulonglong value = item->text().toULongLong(&ok);
    if (!ok)
        return false;

    target = (IMAGEPACK_U64)value;
    return true;
}

/*
 * 功能：根据相对步长计算目标 globalIndex 并预览，实现按钮、滚轮和键盘的统一翻页逻辑。
 */
void ImagePackTesterWindow::BrowseRelative(int delta)
{
    if (!m_reader)
        return;

    IMAGEPACK_U64 target = 0;

    // 范围 1：仅在当前结果表中浏览。
    if (m_browseScope && m_browseScope->currentIndex() == 1)
    {
        if (!GetTableBrowseTarget(delta, target))
        {
            if (m_previewPosition)
                m_previewPosition->setText(delta < 0 ? "已经是当前结果的第一张" : "已经是当前结果的最后一张");
            return;
        }

        Preview(target);
        return;
    }

    // 范围 0：按整个 Pack 的 globalIndex 连续浏览。
    IMAGEPACK_U64 count = 0;
    const int countResult = ImagePack_GetImageCount(m_reader, &count);
    if (countResult != IMAGEPACK_OK || count == 0)
    {
        Log(m_readLog, countResult != IMAGEPACK_OK
            ? QString("浏览失败: GetImageCount ret=%1 %2").arg(countResult).arg(LastError(m_reader))
            : "当前包没有可浏览图片");
        return;
    }

    if (!m_hasPreview)
    {
        // 第一次点击“下一张”从第 0 张开始；第一次点击“上一张”从最后一张开始。
        Preview(delta < 0 ? count - 1 : 0);
        return;
    }

    if (delta < 0)
    {
        if (m_currentPreviewIndex == 0)
        {
            m_previewPosition->setText(QString("第 1 / %1 张　|　已经是第一张").arg(U64Text(count)));
            return;
        }
        target = m_currentPreviewIndex - 1;
    }
    else
    {
        if (m_currentPreviewIndex + 1 >= count)
        {
            m_previewPosition->setText(QString("第 %1 / %1 张　|　已经是最后一张").arg(U64Text(count)));
            return;
        }
        target = m_currentPreviewIndex + 1;
    }

    Preview(target);
}

/*
 * 功能：按预览控件尺寸等比例缩放当前 QImage，保证不拉伸、不裁剪。
 */
void ImagePackTesterWindow::FitPreviewImage()
{
    if (!m_preview || !m_hasPreview || m_previewImage.isNull())
        return;

    QSize targetSize = m_preview->contentsRect().size();
    targetSize.rwidth() = qMax(1, targetSize.width() - 12);
    targetSize.rheight() = qMax(1, targetSize.height() - 12);

    const QPixmap pixmap = QPixmap::fromImage(m_previewImage).scaled(
        targetSize,
        Qt::KeepAspectRatio,
        Qt::SmoothTransformation);

    m_preview->setPixmap(pixmap);
}

/*
 * 功能：清空当前图片、位置、详细信息及相关浏览状态。
 */
void ImagePackTesterWindow::ClearPreview()
{
    m_previewImage = QImage();
    m_currentPreviewIndex = 0;
    m_previewTotalCount = 0;
    m_hasPreview = false;

    if (m_preview)
    {
        m_preview->clear();
        m_preview->setText(
            "JPEG 图片预览\n\n"
            "双击左侧表格行加载图片\n"
            "鼠标滚轮：上一张 / 下一张\n"
            "键盘 ← →：连续浏览");
    }

    if (m_previewPosition)
        m_previewPosition->setText("未加载图片");

    if (m_previewInfo)
        m_previewInfo->setHtml("<b>图片详细信息</b><br>尚未加载图片。");

    // 即使尚未预览，也允许通过“上一张/下一张”直接开始浏览。
    if (m_prevImageButton)
        m_prevImageButton->setEnabled(true);

    if (m_nextImageButton)
        m_nextImageButton->setEnabled(true);
}

/*
 * 功能：尝试把常见 yyyyMMddHHmmsszzz 数字时间格式化为易读时间；无法识别时保留原值。
 */
QString ImagePackTesterWindow::FormatTimeValue(IMAGEPACK_U64 value) const
{
    const QString raw = U64Text(value);

    // 常见业务格式：yyyyMMddHHmmsszzz（17 位）。
    if (raw.size() == 17)
    {
        const QDateTime dt = QDateTime::fromString(raw, "yyyyMMddHHmmsszzz");
        if (dt.isValid())
            return dt.toString("yyyy-MM-dd HH:mm:ss.zzz");
    }

    return QString();
}

/*
 * 功能：根据当前 .jph 名称和 datFileNumber 推导正式 JPD 分卷显示名称。
 */
QString ImagePackTesterWindow::DataFileDisplayName(const IMAGEPACK_API_IMAGE_INFO& info) const
{
    if (!m_index)
        return QString();

    const QFileInfo indexInfo(m_index->text().trimmed());
    const QString base = indexInfo.completeBaseName();
    if (base.isEmpty())
        return QString();

    return QString("%1_%2.jpd")
        .arg(base)
        .arg((int)info.dataFileNumber, 4, 10, QChar('0'));
}

/*
 * 功能：根据当前图片索引和 Qt 解码结果刷新详细信息面板，包括业务索引、时间、分卷、偏移、大小、分辨率等。
 */
void ImagePackTesterWindow::UpdatePreviewInfo(
    const IMAGEPACK_API_IMAGE_INFO& info,
    const QImage& image,
    IMAGEPACK_U32 actualBytes)
{
    if (!m_previewInfo)
        return;

    const QString formattedTime = FormatTimeValue(info.timeValue);
    const QString jpdName = DataFileDisplayName(info);
    const double kb = (double)actualBytes / 1024.0;
    const double mb = kb / 1024.0;
    const double ratio = image.height() > 0 ? (double)image.width() / (double)image.height() : 0.0;

    QString sizeText;
    if (mb >= 1.0)
        sizeText = QString("%1 bytes（%2 MB）").arg(actualBytes).arg(mb, 0, 'f', 3);
    else
        sizeText = QString("%1 bytes（%2 KB）").arg(actualBytes).arg(kb, 0, 'f', 1);

    const IMAGEPACK_U64 position = info.globalIndex + 1;
    if (m_previewPosition)
    {
        if (m_previewTotalCount > 0)
            m_previewPosition->setText(
                QString("第 %1 / %2 张　|　globalIndex = %3")
                .arg(U64Text(position))
                .arg(U64Text(m_previewTotalCount))
                .arg(U64Text(info.globalIndex)));
        else
            m_previewPosition->setText(
                QString("globalIndex = %1").arg(U64Text(info.globalIndex)));
    }

    if (m_prevImageButton)
        m_prevImageButton->setEnabled(m_previewTotalCount == 0 || info.globalIndex > 0);

    if (m_nextImageButton)
        m_nextImageButton->setEnabled(
            m_previewTotalCount == 0 || info.globalIndex + 1 < m_previewTotalCount);

    QString html;
    html += "<table cellspacing='3' cellpadding='1'>";
    html += QString("<tr><td><b>globalIndex</b></td><td>%1</td><td><b>sourceIndex</b></td><td>%2</td></tr>")
        .arg(U64Text(info.globalIndex))
        .arg(U64Text(info.sourceIndex));
    html += QString("<tr><td><b>timeValue</b></td><td colspan='3'>%1%2</td></tr>")
        .arg(U64Text(info.timeValue))
        .arg(formattedTime.isEmpty() ? "" : QString("　（%1）").arg(formattedTime));
    html += QString("<tr><td><b>JPD 分卷</b></td><td>%1</td><td><b>分卷文件</b></td><td>%2</td></tr>")
        .arg(info.dataFileNumber)
        .arg(jpdName.toHtmlEscaped());
    html += QString("<tr><td><b>dataOffset</b></td><td>%1</td><td><b>JPEG 大小</b></td><td>%2</td></tr>")
        .arg(U64Text(info.dataOffset))
        .arg(sizeText);
    html += QString("<tr><td><b>分辨率</b></td><td>%1 × %2</td><td><b>宽高比</b></td><td>%3</td></tr>")
        .arg(image.width())
        .arg(image.height())
        .arg(ratio, 0, 'f', 4);
    html += QString("<tr><td><b>索引文件</b></td><td colspan='3'>%1</td></tr>")
        .arg(QFileInfo(m_index ? m_index->text() : QString()).fileName().toHtmlEscaped());
    html += "</table>";

    m_previewInfo->setHtml(html);
}

/*
 * 功能：当预览切换时同步选中结果表中对应 globalIndex 的行，保证表格与图片视图联动。
 */
void ImagePackTesterWindow::SyncPreviewTableSelection(IMAGEPACK_U64 globalIndex)
{
    if (!m_table)
        return;

    for (int row = 0; row < m_table->rowCount(); ++row)
    {
        QTableWidgetItem* item = m_table->item(row, 0);
        if (!item)
            continue;

        bool ok = false;
        const IMAGEPACK_U64 value = (IMAGEPACK_U64)item->text().toULongLong(&ok);
        if (ok && value == globalIndex)
        {
            m_table->selectRow(row);
            m_table->scrollToItem(item, QAbstractItemView::PositionAtCenter);
            return;
        }
    }

    m_table->clearSelection();
}

/*
 * 功能：读取 globalIndex 输入框指定的 JPEG，并复用 Preview 完成解码和显示。
 */
void ImagePackTesterWindow::ReadJpeg()
{
    IMAGEPACK_U64 index = 0;
    if (ParseU64(m_global, index, "globalIndex", m_readLog)) Preview(index);
}


/*
 * 功能：停止实时 Refresh/播放定时器，清空播放队列和计数，恢复实时浏览控件初始状态。
 */
void ImagePackTesterWindow::ResetRealtimeState()
{
    if (m_realtimeRefreshTimer) m_realtimeRefreshTimer->stop();
    if (m_realtimePlayTimer) m_realtimePlayTimer->stop();
    m_realtimeRunning = false;
    m_realtimePlayQueue.clear();
    m_realtimeLastSeenCount = 0;
    m_realtimeLastWriterCount = 0;

    if (m_realtimeStartButton) m_realtimeStartButton->setEnabled(true);
    if (m_realtimeStopButton) m_realtimeStopButton->setEnabled(false);
    if (m_realtimeState)
    {
        m_realtimeState->setText("● 未启动");
        m_realtimeState->setStyleSheet(
            "background:#f3f4f6; color:#4b5563; border:1px solid #d1d5db; "
            "border-radius:4px; padding:6px 10px; font-weight:600;");
    }
    UpdateRealtimeStatus();
}

/*
 * 功能：比较 Reader 当前 .jph 与本窗口 Writer 正在写入的 .jph 是否为同一文件，用于计算实时读写延迟。
 */
bool ImagePackTesterWindow::IsCurrentReaderSameAsWriter() const
{
    if (!m_writer || !m_index || m_writerIndexPath.isEmpty())
        return false;

    IMAGEPACK_I32 open = 0;
    IMAGEPACK_I32 mode = IMAGEPACK_API_MODE_NONE;
    if (ImagePack_IsOpen(m_writer, &open) != IMAGEPACK_OK || !open)
        return false;
    if (ImagePack_GetOpenMode(m_writer, &mode) != IMAGEPACK_OK || mode != IMAGEPACK_API_MODE_WRITE)
        return false;

    const QString readerPath = QDir::cleanPath(QFileInfo(m_index->text().trimmed()).absoluteFilePath());
    const QString writerPath = QDir::cleanPath(QFileInfo(m_writerIndexPath).absoluteFilePath());
    return QString::compare(readerPath, writerPath, Qt::CaseInsensitive) == 0;
}

/*
 * 功能：根据设定 FPS 计算连续播放定时器的毫秒间隔，并保证最小 1ms。
 */
int ImagePackTesterWindow::RealtimePlayIntervalMs() const
{
    const int fps = m_realtimeFps ? qMax(1, m_realtimeFps->value()) : 32;
    return qMax(1, qRound(1000.0 / (double)fps));
}

/*
 * 功能：启动边写边读：校验 Reader 状态，记录当前快照作为基线，并启动周期 Refresh；可选择跟随最新或连续播放新增图片。
 */
void ImagePackTesterWindow::StartRealtimeBrowse()
{
    if (!m_reader)
    {
        Log(m_readLog, "实时浏览启动失败：reader handle=NULL");
        return;
    }

    IMAGEPACK_I32 open = 0;
    IMAGEPACK_I32 mode = IMAGEPACK_API_MODE_NONE;
    if (ImagePack_IsOpen(m_reader, &open) != IMAGEPACK_OK ||
        ImagePack_GetOpenMode(m_reader, &mode) != IMAGEPACK_OK ||
        !open || mode != IMAGEPACK_API_MODE_READ)
    {
        Log(m_readLog, "实时浏览启动失败：请先选择 .jph 并点击 OpenReader。");
        return;
    }

    IMAGEPACK_U64 count = 0;
    const int countResult = ImagePack_GetImageCount(m_reader, &count);
    if (countResult != IMAGEPACK_OK)
    {
        Log(m_readLog, QString("实时浏览启动失败：GetImageCount ret=%1 %2")
            .arg(countResult).arg(LastError(m_reader)));
        return;
    }

    m_realtimePlayQueue.clear();
    m_realtimeLastSeenCount = count;
    m_realtimeRunning = true;

    m_realtimeRefreshTimer->setInterval(qMax(50, m_realtimeRefreshMs->value()));
    m_realtimeRefreshTimer->start();
    m_realtimePlayTimer->stop();

    // 启动时已有数据：显示当前最后一张作为“实时基线”，之后只追踪新增记录。
    if (count > 0)
        Preview(count - 1, false);

    m_realtimeStartButton->setEnabled(false);
    m_realtimeStopButton->setEnabled(true);
    m_realtimeState->setText(
        m_realtimeMode->currentData().toInt() == 0
        ? "● 实时运行中：跟随最新"
        : "● 实时运行中：连续播放新增图片");
    m_realtimeState->setStyleSheet(
        "background:#ecfdf3; color:#067647; border:1px solid #abefc6; "
        "border-radius:4px; padding:6px 10px; font-weight:600;");

    Log(m_readLog,
        QString("实时浏览启动：baseline=%1，Refresh=%2ms，模式=%3，播放=%4fps")
        .arg(U64Text(count))
        .arg(m_realtimeRefreshMs->value())
        .arg(m_realtimeMode->currentText())
        .arg(m_realtimeFps->value()));

    UpdateRealtimeStatus();
}

/*
 * 功能：停止实时 Refresh 和连续播放定时器，清空待播放队列并恢复按钮状态。
 */
void ImagePackTesterWindow::StopRealtimeBrowse()
{
    const bool wasRunning = m_realtimeRunning;
    if (m_realtimeRefreshTimer) m_realtimeRefreshTimer->stop();
    if (m_realtimePlayTimer) m_realtimePlayTimer->stop();
    m_realtimeRunning = false;
    m_realtimePlayQueue.clear();

    if (m_realtimeStartButton) m_realtimeStartButton->setEnabled(true);
    if (m_realtimeStopButton) m_realtimeStopButton->setEnabled(false);
    if (m_realtimeState)
    {
        m_realtimeState->setText(wasRunning ? "■ 已停止" : "● 未启动");
        m_realtimeState->setStyleSheet(
            "background:#f3f4f6; color:#4b5563; border:1px solid #d1d5db; "
            "border-radius:4px; padding:6px 10px; font-weight:600;");
    }

    if (wasRunning && m_readLog)
        Log(m_readLog, "实时浏览已停止。");

    UpdateRealtimeStatus();
}

/*
 * 功能：实时浏览核心：周期 Refresh Reader，检测 reset/新增记录；跟随模式显示最新帧，连续模式把新增 globalIndex 依次加入播放队列。
 * 并发模型：Writer 负责 Append/Flush，Reader 只读取已发布快照；Refresh 不直接访问 Writer 内部状态。
 */
void ImagePackTesterWindow::RealtimeRefreshTick()
{
    if (!m_reader)
        return;

    IMAGEPACK_I32 open = 0;
    IMAGEPACK_I32 mode = IMAGEPACK_API_MODE_NONE;
    if (ImagePack_IsOpen(m_reader, &open) != IMAGEPACK_OK ||
        ImagePack_GetOpenMode(m_reader, &mode) != IMAGEPACK_OK ||
        !open || mode != IMAGEPACK_API_MODE_READ)
    {
        if (m_realtimeRunning)
        {
            Log(m_readLog, "实时 Refresh 停止：Reader 已关闭或不在读取模式。");
            StopRealtimeBrowse();
        }
        return;
    }

    IMAGEPACK_I32 reset = 0;
    const int refreshResult = ImagePack_Refresh(m_reader, &reset);
    if (refreshResult != IMAGEPACK_OK)
    {
        if (m_realtimeState)
        {
            m_realtimeState->setText("● Refresh 失败：" + LastError(m_reader));
            m_realtimeState->setStyleSheet(
                "background:#fff1f2; color:#b42318; border:1px solid #fecdca; "
                "border-radius:4px; padding:6px 10px; font-weight:600;");
        }
        if (m_realtimeRunning)
            Log(m_readLog, QString("实时 Refresh ret=%1 %2").arg(refreshResult).arg(LastError(m_reader)));
        return;
    }

    IMAGEPACK_U64 newCount = 0;
    const int countResult = ImagePack_GetImageCount(m_reader, &newCount);
    if (countResult != IMAGEPACK_OK)
    {
        if (m_realtimeRunning)
            Log(m_readLog, QString("实时 GetImageCount ret=%1 %2").arg(countResult).arg(LastError(m_reader)));
        return;
    }

    const IMAGEPACK_U64 oldCount = m_realtimeLastSeenCount;

    // 【实时快照处理】Refresh 返回 reset 表示底层快照不再是简单追加（例如文件被重建/记录数回退）。
    // 此时旧播放队列里的 globalIndex 已不可靠，必须清空并重新以 newCount 建立基线。
    if (reset)
    {
        // 文件被重建或快照发生回退，旧的播放队列已经无效。
        m_realtimePlayQueue.clear();
        m_realtimeLastSeenCount = newCount;
        if (m_realtimeRunning && newCount > 0 && m_realtimeMode->currentData().toInt() == 0)
            Preview(newCount - 1, false);
        if (m_realtimeRunning)
            Log(m_readLog, QString("实时 Refresh 检测到 reset，新的 imageCount=%1").arg(U64Text(newCount)));
    }
    else if (newCount > oldCount)
    {
        if (m_realtimeRunning)
        {
            if (m_realtimeMode->currentData().toInt() == 0)
            {
                // 监控模式：只显示最新一张，不把中间帧加入播放队列。
                Preview(newCount - 1, false);
            }
            else
            {
                // 【连续播放核心】Refresh 可能一次发现几十张新图，不能只显示最后一张。
                // 把 [oldCount, newCount) 全部压入 FIFO，播放定时器再按 FPS 一张张消费。
                // 这样“发现新数据的周期”和“用户看到图片的播放速度”彼此解耦。
                // 连续模式：所有新发布 globalIndex 都进入播放队列，确保不会因为 Refresh 周期而跳帧。
                for (IMAGEPACK_U64 i = oldCount; i < newCount; ++i)
                    m_realtimePlayQueue.push_back(i);

                if (!m_realtimePlayQueue.empty() && !m_realtimePlayTimer->isActive())
                {
                    m_realtimePlayTimer->setInterval(RealtimePlayIntervalMs());
                    m_realtimePlayTimer->start();
                }
            }
        }
        m_realtimeLastSeenCount = newCount;
    }
    else
    {
        m_realtimeLastSeenCount = newCount;
    }

    if (m_realtimeLastRefresh)
        m_realtimeLastRefresh->setText(QDateTime::currentDateTime().toString("HH:mm:ss.zzz"));

    UpdateReadStatus();
    UpdateRealtimeStatus();
}

/*
 * 功能：连续播放模式的播放节拍：从 FIFO 队列取出下一 globalIndex 并显示，确保 Refresh 批量发现的新帧不会被跳过。
 * 队列模型：FIFO 保存 Refresh 周期内新增的 globalIndex，按设定 FPS 逐张消费，从而避免跳帧。
 */
void ImagePackTesterWindow::RealtimePlayTick()
{
    if (!m_realtimeRunning || !m_realtimeMode || m_realtimeMode->currentData().toInt() != 1)
    {
        m_realtimePlayTimer->stop();
        return;
    }

    if (m_realtimePlayQueue.empty())
    {
        m_realtimePlayTimer->stop();
        UpdateRealtimeStatus();
        return;
    }

    // 【FIFO 消费】front() 永远是最早尚未显示的新增帧，显示后立即 pop_front()。
    // 如果生产速度持续高于播放 FPS，队列会增长；界面的“待播放队列”可直接观察积压程度。
    const IMAGEPACK_U64 index = m_realtimePlayQueue.front();
    m_realtimePlayQueue.pop_front();
    Preview(index, false);
    UpdateRealtimeStatus();
}

/*
 * 功能：刷新实时浏览状态卡片：Writer 已提交、Reader 已看到、当前显示、待播放队列和读写延迟帧数。
 */
void ImagePackTesterWindow::UpdateRealtimeStatus()
{
    IMAGEPACK_U64 readerCount = 0;
    IMAGEPACK_I32 readerOpen = 0;
    IMAGEPACK_I32 readerMode = IMAGEPACK_API_MODE_NONE;
    bool readerReady = false;
    if (m_reader &&
        ImagePack_IsOpen(m_reader, &readerOpen) == IMAGEPACK_OK && readerOpen &&
        ImagePack_GetOpenMode(m_reader, &readerMode) == IMAGEPACK_OK && readerMode == IMAGEPACK_API_MODE_READ &&
        ImagePack_GetImageCount(m_reader, &readerCount) == IMAGEPACK_OK)
    {
        readerReady = true;
    }

    // 只有 Reader 与本窗口 Writer 指向同一个 .jph 时，WriterCount-ReaderCount 才有“实时延迟帧数”的意义。
    // 如果读取的是外部程序写入的包，Writer 数量不可直接取得，此时状态栏显示“-”。
    bool writerComparable = IsCurrentReaderSameAsWriter();
    IMAGEPACK_U64 writerCount = 0;
    if (writerComparable && ImagePack_GetImageCount(m_writer, &writerCount) == IMAGEPACK_OK)
        m_realtimeLastWriterCount = writerCount;
    else
        writerComparable = false;

    if (m_realtimeWriterCount)
        m_realtimeWriterCount->setText(writerComparable ? U64Text(writerCount) : "-");
    if (m_realtimeReaderCount)
        m_realtimeReaderCount->setText(readerReady ? U64Text(readerCount) : "-");
    if (m_realtimeCurrent)
    {
        if (m_hasPreview && readerReady)
            m_realtimeCurrent->setText(QString("%1 / %2")
                .arg(U64Text(m_currentPreviewIndex + 1)).arg(U64Text(readerCount)));
        else
            m_realtimeCurrent->setText("-");
    }
    if (m_realtimePending)
        m_realtimePending->setText(QString::number((qulonglong)m_realtimePlayQueue.size()));
    if (m_realtimeLag)
    {
        if (writerComparable && writerCount >= readerCount)
            m_realtimeLag->setText(U64Text(writerCount - readerCount));
        else
            m_realtimeLag->setText("-");
    }

    if (m_realtimeState && !m_realtimeRunning && readerReady)
    {
        m_realtimeState->setText(
            writerComparable
            ? "● Reader 已打开；当前 .jph 与本窗口 Writer 是同一个包，可直接测试实时延迟。"
            : "● Reader 已打开；可监控外部 Writer。外部 Writer 的提交数未知，因此延迟帧显示为 -。"
        );
    }
}

/*
 * 功能：Verify/Export 的统一进度回调：更新 QProgressDialog，并通过返回值支持用户取消。
 */
int IMAGEPACK_CALL ImagePackTesterWindow::Progress(IMAGEPACK_U64 completed, IMAGEPACK_U64 total, void* userData)
{
    ImagePackTesterWindow* window = reinterpret_cast<ImagePackTesterWindow*>(userData);
    if (!window || !window->m_progress) return 1;
    window->m_progress->setMaximum((int)qMin<IMAGEPACK_U64>(total, INT_MAX));
    window->m_progress->setValue((int)qMin<IMAGEPACK_U64>(completed, INT_MAX));
    QApplication::processEvents();
    return window->m_progress->wasCanceled() ? 0 : 1;
}

/*
 * 功能：按界面选择的校验级别调用 ImagePack_Verify，执行结构/JPEG 标记/JPEG 解码校验并显示报告。
 */
void ImagePackTesterWindow::Verify()
{
    m_progress = new QProgressDialog("Verify 正在校验...", "取消", 0, 100, this);
    m_progress->setWindowModality(Qt::WindowModal);
    IMAGEPACK_API_VERIFY_REPORT report = { sizeof(report) };
    int r = ImagePack_Verify(m_reader, m_verifyLevel->currentData().toInt(), &report, Progress, this);
    m_progress->close(); delete m_progress; m_progress = NULL;
    Log(m_readLog,
        QString("Verify ret=%1 (%2) level=%3 checked=%4/%5 failed=%6 cancelled=%7 %8")
        .arg(r).arg(ResultText(r)).arg(report.verifyLevel).arg(U64Text(report.checkedCount)).arg(U64Text(report.snapshotImageCount))
        .arg(report.failedGlobalIndex == IMAGEPACK_INVALID_INDEX ? "-" : U64Text(report.failedGlobalIndex)).arg(report.cancelled)
        .arg((r && r != IMAGEPACK_E_CANCELLED) ? LastError(m_reader) : ""));
}

/*
 * 功能：选择批量导出 JPEG 的目标目录。
 */
void ImagePackTesterWindow::SelectExportDir()
{
    m_exportDir->setText(QFileDialog::getExistingDirectory(this, "导出目录"));
}

/*
 * 功能：根据 ALL/GlobalRange/SourceList/TimeRange 构建导出请求并调用 ImagePack_ExportImages。
 */
void ImagePackTesterWindow::Export()
{
    QByteArray dir = Utf8(m_exportDir->text());
    IMAGEPACK_API_EXPORT_REQUEST request = { sizeof(request) };
    IMAGEPACK_API_EXPORT_RESULT result = { sizeof(result) };
    request.scope = m_exportScope->currentData().toInt();
    request.outputDirectoryUtf8 = dir.constData();
    std::vector<IMAGEPACK_U64> sourceValues;

    if (request.scope == IMAGEPACK_API_EXPORT_GLOBAL_INDEX_RANGE)
    {
        if (!ParseU64(m_exportBeginGlobal, request.beginGlobalIndex, "export beginGlobal", m_readLog) ||
            !ParseU64(m_exportEndGlobal, request.endGlobalIndex, "export endGlobal", m_readLog)) return;
    }
    else if (request.scope == IMAGEPACK_API_EXPORT_SOURCE_INDEX_LIST)
    {
        if (!ParseSourceList(m_exportSources->text(), sourceValues, m_readLog)) return;
        request.sourceIndexes = sourceValues.empty() ? NULL : &sourceValues[0];
        request.sourceIndexCount = (IMAGEPACK_U64)sourceValues.size();
    }
    else if (request.scope == IMAGEPACK_API_EXPORT_TIME_RANGE)
    {
        if (!ParseU64(m_exportBeginTime, request.beginTimeValue, "export beginTime", m_readLog) ||
            !ParseU64(m_exportEndTime, request.endTimeValue, "export endTime", m_readLog)) return;
    }

    m_progress = new QProgressDialog("Export 正在导出...", "取消", 0, 100, this);
    int r = ImagePack_ExportImages(m_reader, &request, &result, Progress, this);
    m_progress->close(); delete m_progress; m_progress = NULL;
    Log(m_readLog,
        QString("Export ret=%1 (%2) requested=%3 exported=%4 failed=%5 cancelled=%6 %7")
        .arg(r).arg(ResultText(r)).arg(U64Text(result.requestedCount)).arg(U64Text(result.exportedCount))
        .arg(U64Text(result.failedCount)).arg(result.cancelled)
        .arg((r && r != IMAGEPACK_E_CANCELLED) ? LastError(m_reader) : ""));
}

/*
 * 功能：停止实时浏览并关闭 Reader，清理读取预览状态。
 */
void ImagePackTesterWindow::CloseReader()
{
    StopRealtimeBrowse();
    int r = ImagePack_Close(m_reader);
    ClearPreview();
    Log(m_readLog, QString("Close ret=%1 (%2) %3").arg(r).arg(ResultText(r)).arg(r ? LastError(m_reader) : "OK"));
    UpdateReadStatus();
}

/*
 * 功能：选择压力测试输出根目录。
 */
void ImagePackTesterWindow::SelectStressOutputDir()
{
    m_stressOutputDir->setText(QFileDialog::getExistingDirectory(this, "压力测试输出根目录"));
}

/*
 * 功能：选择压力测试使用的 JPEG 样本。
 */
void ImagePackTesterWindow::SelectStressJpeg()
{
    m_stressJpegPath->setText(QFileDialog::getOpenFileName(this, "压力测试 JPEG", QString(), "JPEG (*.jpg *.jpeg)"));
}

/*
 * 功能：把预设场景（图片数/FPS 等）写入压力测试控件，便于重复对比。
 */
void ImagePackTesterWindow::ApplyStressPreset()
{
    switch (m_stressPreset->currentData().toInt())
    {
    case 1: m_stressMode->setCurrentIndex(0); m_stressFps->setValue(32); m_stressCount->setValue(1000); break;
    case 2: m_stressFps->setValue(32); m_stressCount->setValue(5000); break;
    case 3: m_stressMode->setCurrentIndex(0); m_stressFps->setValue(64); m_stressCount->setValue(5000); break;
    case 4: m_stressMode->setCurrentIndex(0); m_stressFps->setValue(100); m_stressCount->setValue(5000); break;
    case 5: m_stressMode->setCurrentIndex(0); m_stressFps->setValue(32); m_stressCount->setValue(115200); break;
    default: break;
    }
    Log(m_stressLog, QString("已应用预设: %1").arg(m_stressPreset->currentText()));
}

/*
 * 功能：初始化一次压力/基准测试会话：校验参数、加载 JPEG、创建 Writer/测试目录并启动异步写入节拍。
 */
void ImagePackTesterWindow::StartStress()
{
    if (m_stressRunning) return;
    if (m_stressOutputDir->text().trimmed().isEmpty() || !QDir(m_stressOutputDir->text()).exists())
    {
        Log(m_stressLog, "请选择有效输出根目录"); return;
    }
    if (!LoadFile(m_stressJpegPath->text(), m_stressJpeg))
    {
        Log(m_stressLog, "请选择有效 JPEG"); return;
    }
    if (!ParseU64(m_stressSourceStart, m_stressSourceStartValue, "sourceIndex起始", m_stressLog) ||
        !ParseU64(m_stressTimeStart, m_stressTimeStartValue, "timeValue起始", m_stressLog) ||
        !ParseU64(m_stressTimeStep, m_stressTimeStepValue, "timeValue步长", m_stressLog)) return;

    const QString stamp = QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss_zzz");
    m_stressSessionDir = QDir(m_stressOutputDir->text()).filePath(QString("ImagePackTest_%1").arg(stamp));
    if (!QDir().mkpath(m_stressSessionDir)) { Log(m_stressLog, "创建测试目录失败: " + m_stressSessionDir); return; }
    if (m_stressTag->text().trimmed().isEmpty()) m_stressTag->setText(QDateTime::currentDateTime().toString("yyyyMMddHHmmss"));
    m_stressIndexPath = QDir(m_stressSessionDir).filePath(QString("img_%1.jph").arg(m_stressTag->text().trimmed()));

    if (m_stressWriter) { ImagePack_Close(m_stressWriter); ImagePack_Destroy(m_stressWriter); m_stressWriter = NULL; }
    if (m_stressReader) { ImagePack_Close(m_stressReader); ImagePack_Destroy(m_stressReader); m_stressReader = NULL; }
    m_stressWriter = ImagePack_Create();
    m_stressReader = ImagePack_Create();
    if (!m_stressWriter || !m_stressReader) { FinishStress(true, "ImagePack_Create 失败"); return; }

    m_stressTargetCount = (IMAGEPACK_U64)m_stressCount->value();
    m_stressWritten = 0;
    m_stressBytesWritten = 0;
    m_stressFlushCount = 0;
    m_stressRefreshCount = 0;
    m_stressFlushTotalMs = 0.0;
    m_stressFlushMaxMs = 0.0;
    m_stressReaderOpened = false;
    m_stressStopRequested = false;

    if (m_stressMode->currentData().toInt() == 0)
    {
        QByteArray dir = Utf8(m_stressSessionDir);
        QByteArray tag = Utf8(m_stressTag->text().trimmed());
        int r = ImagePack_OpenWriter(m_stressWriter, dir.constData(), tag.constData(), m_stressTimeStartValue);
        if (r != IMAGEPACK_OK)
        {
            QString error = QString("OpenWriter ret=%1 %2").arg(r).arg(LastError(m_stressWriter));
            FinishStress(true, error); return;
        }
        if (m_stressLiveRead->isChecked())
        {
            QString error;
            if (!OpenStressReaderIfNeeded(error)) { FinishStress(true, error); return; }
        }
    }

    m_stressRunning = true;
    m_stressStartButton->setEnabled(false);
    m_stressStopButton->setEnabled(true);
    m_stressProgress->setRange(0, m_stressCount->value());
    m_stressProgress->setValue(0);
    m_stressElapsed.start();
    Log(m_stressLog, QString("开始: mode=%1 count=%2 fps=%3 jpeg=%4 bytes session=%5")
        .arg(m_stressMode->currentText()).arg(U64Text(m_stressTargetCount)).arg(m_stressFps->value()).arg(m_stressJpeg.size()).arg(m_stressSessionDir));
    UpdateStressStatus();
    m_stressTimer->start(0);
}

/*
 * 功能：请求停止压力测试；真正收尾由 StressTick/FinishStress 统一完成，避免中途资源未释放。
 */
void ImagePackTesterWindow::StopStress()
{
    if (!m_stressRunning) return;
    m_stressStopRequested = true;
    Log(m_stressLog, "已请求停止，当前批次结束后安全 Close");
}

/*
 * 功能：按需创建压力测试 Reader 并打开本次 .jph，供边写边读、最终校验和读取基准使用。
 */
bool ImagePackTesterWindow::OpenStressReaderIfNeeded(QString& errorText)
{
    if (m_stressReaderOpened) return true;
    QByteArray path = Utf8(m_stressIndexPath);
    int r = ImagePack_OpenReader(m_stressReader, path.constData());
    if (r != IMAGEPACK_OK)
    {
        errorText = QString("压力测试 OpenReader ret=%1 %2").arg(r).arg(LastError(m_stressReader));
        return false;
    }
    m_stressReaderOpened = true;
    return true;
}

/*
 * 功能：执行一次压力测试 Flush，并在启用实时读取时同步 Refresh Reader；同时统计 Flush/Refresh 次数和耗时。
 */
bool ImagePackTesterWindow::StressFlushAndRefresh(QString& errorText)
{
    QElapsedTimer timer; timer.start();
    int r = ImagePack_Flush(m_stressWriter);
    double ms = (double)timer.nsecsElapsed() / 1000000.0;
    ++m_stressFlushCount;
    m_stressFlushTotalMs += ms;
    m_stressFlushMaxMs = (std::max)(m_stressFlushMaxMs, ms);
    if (r != IMAGEPACK_OK)
    {
        errorText = QString("Flush ret=%1 %2").arg(r).arg(LastError(m_stressWriter));
        return false;
    }
    if (m_stressLiveRead->isChecked() && m_stressReaderOpened &&
        (m_stressWritten % (IMAGEPACK_U64)m_stressRefreshEvery->value()) == 0)
    {
        IMAGEPACK_I32 reset = 0;
        r = ImagePack_Refresh(m_stressReader, &reset);
        if (r != IMAGEPACK_OK)
        {
            errorText = QString("Refresh ret=%1 %2").arg(r).arg(LastError(m_stressReader));
            return false;
        }
        ++m_stressRefreshCount;
        IMAGEPACK_U64 readerCount = 0;
        ImagePack_GetImageCount(m_stressReader, &readerCount);
        if (readerCount > m_stressWritten)
        {
            errorText = QString("读取快照异常: readerCount=%1 > written=%2").arg(U64Text(readerCount)).arg(U64Text(m_stressWritten));
            return false;
        }
    }
    return true;
}

/*
 * 功能：压力测试主循环：分块写入、按 Flush 周期提交，并根据目标 FPS 计算下一次调度延时，避免阻塞 UI。
 * 调度模型：每次只写 chunk 张，然后 QTimer 再调度下一轮；目标 FPS 通过“理论耗时-实际耗时”计算延时。
 */
void ImagePackTesterWindow::StressTick()
{
    if (!m_stressRunning) return;
    if (m_stressStopRequested) { FinishStress(false, "用户停止"); return; }

    const bool packMode = m_stressMode->currentData().toInt() == 0;
    const int targetFps = m_stressFps->value();
    const IMAGEPACK_U64 loops = targetFps > 0 ? 1ULL : (IMAGEPACK_U64)m_stressChunk->value();
    QString error;

    // 【分块写入】每个 StressTick 只处理 loops 张，然后把控制权交还 Qt 事件循环。
    // 当 targetFps>0 时 loops=1，按帧率逐张调度；无限速模式则按 m_stressChunk 批量推进。
    // 这样即使写十万张图片，界面仍能响应停止、重绘和状态刷新。
    for (IMAGEPACK_U64 step = 0; step < loops && m_stressWritten < m_stressTargetCount; ++step)
    {
        if (m_stressStopRequested) break;
        const IMAGEPACK_U64 sourceIndex = m_stressSourceStartValue + m_stressWritten;
        const IMAGEPACK_U64 timeValue = m_stressTimeStartValue + m_stressWritten * m_stressTimeStepValue;

        if (packMode)
        {
            int r = ImagePack_Append(m_stressWriter, sourceIndex, timeValue,
                reinterpret_cast<const IMAGEPACK_U8*>(m_stressJpeg.constData()),
                (IMAGEPACK_U32)m_stressJpeg.size());
            if (r != IMAGEPACK_OK)
            {
                FinishStress(true, QString("Append #%1 ret=%2 %3").arg(U64Text(m_stressWritten)).arg(r).arg(LastError(m_stressWriter)));
                return;
            }
        }
        else
        {
            QString path = QDir(m_stressSessionDir).filePath(QString("%1.jpg").arg((qulonglong)m_stressWritten, 8, 10, QLatin1Char('0')));
            QFile out(path);
            if (!out.open(QIODevice::WriteOnly) || out.write(m_stressJpeg) != m_stressJpeg.size() || !out.flush())
            {
                FinishStress(true, "Single JPG 写入失败: " + path);
                return;
            }
            out.close();
        }

        ++m_stressWritten;
        m_stressBytesWritten += (IMAGEPACK_U64)m_stressJpeg.size();

        if (packMode && (m_stressWritten % (IMAGEPACK_U64)m_stressFlushEvery->value()) == 0)
        {
            if (!StressFlushAndRefresh(error)) { FinishStress(true, error); return; }
        }
    }

    UpdateStressStatus();
    if (m_stressStopRequested) { FinishStress(false, "用户停止"); return; }
    if (m_stressWritten >= m_stressTargetCount) { FinishStress(false, "写入完成"); return; }

    // 【目标 FPS 节流】用“已写数量对应的理论总耗时”减去“实际总耗时”计算下一轮等待时间。
    // 这种累计时间基准比固定 sleep(1000/fps) 更不容易产生长期漂移。
    int delayMs = 0;
    if (targetFps > 0)
    {
        const double expectedMs = (double)m_stressWritten * 1000.0 / (double)targetFps;
        const double actualMs = (double)m_stressElapsed.elapsed();
        if (expectedMs > actualMs) delayMs = (int)(expectedMs - actualMs);
    }
    m_stressTimer->start((std::max)(0, delayMs));
}

/*
 * 功能：根据已写图片、字节数和计时器实时计算 img/s、MB/s、Flush 平均/最大耗时等指标。
 */
void ImagePackTesterWindow::UpdateStressStatus()
{
    const double seconds = m_stressElapsed.isValid() ? (double)m_stressElapsed.elapsed() / 1000.0 : 0.0;
    const double imageRate = seconds > 0.0 ? (double)m_stressWritten / seconds : 0.0;
    const double mb = (double)m_stressBytesWritten / 1024.0 / 1024.0;
    const double mbRate = seconds > 0.0 ? mb / seconds : 0.0;
    const double flushAvg = m_stressFlushCount ? m_stressFlushTotalMs / (double)m_stressFlushCount : 0.0;
    m_stressProgress->setValue((int)(std::min<IMAGEPACK_U64>(m_stressWritten, (IMAGEPACK_U64)INT_MAX)));
    m_stressStatus->setText(QString("%1/%2 | %3 img/s | %4 MB/s | Flush avg/max %5/%6 ms | Refresh %7")
        .arg(U64Text(m_stressWritten)).arg(U64Text(m_stressTargetCount))
        .arg(imageRate, 0, 'f', 2).arg(mbRate, 0, 'f', 2)
        .arg(flushAvg, 0, 'f', 2).arg(m_stressFlushMaxMs, 0, 'f', 2).arg(U64Text(m_stressRefreshCount)));
}

/*
 * 功能：统一结束压力测试：最终 Flush/Close、Reader 快照一致性检查、可选 Verify、顺序/随机读取基准和报告输出。
 * 收尾顺序：最终 Flush -> Close Writer -> Refresh Reader -> 数量一致性 -> Verify -> 读基准 -> 写总结。
 */
void ImagePackTesterWindow::FinishStress(bool failed, const QString& reason)
{
    if (!m_stressRunning && !failed) return;
    m_stressTimer->stop();
    const bool packMode = m_stressMode->currentData().toInt() == 0;
    QString conclusion = reason;

    if (packMode && m_stressWriter)
    {
        if (m_stressWritten > 0 && (m_stressWritten % (IMAGEPACK_U64)m_stressFlushEvery->value()) != 0)
        {
            QString error;
            if (!StressFlushAndRefresh(error) && !failed) { failed = true; conclusion = error; }
        }
        int r = ImagePack_Close(m_stressWriter);
        if (r != IMAGEPACK_OK && !failed) { failed = true; conclusion = "CloseWriter: " + LastError(m_stressWriter); }
    }

    m_stressRunning = false;
    m_stressStartButton->setEnabled(true);
    m_stressStopButton->setEnabled(false);
    UpdateStressStatus();

    const double seconds = m_stressElapsed.isValid() ? (double)m_stressElapsed.elapsed() / 1000.0 : 0.0;
    Log(m_stressLog, QString("写入结束: %1; failed=%2; written=%3; elapsed=%4s; avg=%5 img/s; files=%6")
        .arg(conclusion).arg(failed).arg(U64Text(m_stressWritten)).arg(seconds, 0, 'f', 3)
        .arg(seconds > 0 ? (double)m_stressWritten / seconds : 0.0, 0, 'f', 2)
        .arg(QDir(m_stressSessionDir).entryList(QDir::Files | QDir::NoDotAndDotDot).size()));

    if (packMode && !failed && m_stressWritten > 0)
    {
        QString error;
        if (!OpenStressReaderIfNeeded(error))
        {
            failed = true; conclusion = error; Log(m_stressLog, error);
        }
        else
        {
            IMAGEPACK_I32 reset = 0;
            int rr = ImagePack_Refresh(m_stressReader, &reset);
            if (rr != IMAGEPACK_OK) { failed = true; conclusion = LastError(m_stressReader); Log(m_stressLog, "final Refresh failed: " + conclusion); }
        }
    }

    if (packMode && !failed && m_stressReaderOpened)
    {
        IMAGEPACK_U64 finalCount = 0;
        ImagePack_GetImageCount(m_stressReader, &finalCount);
        Log(m_stressLog, QString("最终读取快照 count=%1，写入=%2").arg(U64Text(finalCount)).arg(U64Text(m_stressWritten)));
        if (finalCount != m_stressWritten)
        {
            failed = true;
            conclusion = QString("最终快照数量不一致: reader=%1 writer=%2").arg(U64Text(finalCount)).arg(U64Text(m_stressWritten));
            Log(m_stressLog, conclusion);
        }

        if (!failed && m_stressAutoVerify->isChecked())
        {
            m_progress = new QProgressDialog("压力测试写后 Verify...", "取消", 0, 100, this);
            IMAGEPACK_API_VERIFY_REPORT report = { sizeof(report) };
            int r = ImagePack_Verify(m_stressReader, m_stressVerifyLevel->currentData().toInt(), &report, Progress, this);
            m_progress->close(); delete m_progress; m_progress = NULL;
            Log(m_stressLog, QString("Verify ret=%1 checked=%2/%3 failedIndex=%4")
                .arg(r).arg(U64Text(report.checkedCount)).arg(U64Text(report.snapshotImageCount))
                .arg(report.failedGlobalIndex == IMAGEPACK_INVALID_INDEX ? "-" : U64Text(report.failedGlobalIndex)));
            if (r != IMAGEPACK_OK) { failed = true; conclusion = "Verify failed: " + LastError(m_stressReader); }
        }

        if (!failed) RunStressReadBenchmarks(finalCount);
    }

    conclusion = failed ? ("FAIL: " + conclusion) : ("PASS: " + conclusion);
    Log(m_stressLog, conclusion);
    WriteStressSummary(conclusion);

    if (m_stressWriter) { ImagePack_Destroy(m_stressWriter); m_stressWriter = NULL; }
    if (m_stressReader) { ImagePack_Close(m_stressReader); ImagePack_Destroy(m_stressReader); m_stressReader = NULL; }
    m_stressReaderOpened = false;
}

/*
 * 功能：对写完的 Pack 执行全量顺序读取和随机读取，统计图片吞吐与 MB/s。
 */
void ImagePackTesterWindow::RunStressReadBenchmarks(IMAGEPACK_U64 imageCount)
{
    if (!m_stressReaderOpened || imageCount == 0) return;

    // 【顺序读取基准】从 globalIndex=0 连续读到最后一张，主要反映连续磁盘访问和 Pack 读取总吞吐。
    if (m_stressSequentialRead->isChecked())
    {
        QElapsedTimer timer; timer.start();
        IMAGEPACK_U64 bytes = 0;
        for (IMAGEPACK_U64 i = 0; i < imageCount; ++i)
        {
            IMAGEPACK_U32 size = 0;
            if (ImagePack_GetJpegSize(m_stressReader, i, &size) != IMAGEPACK_OK) { Log(m_stressLog, "顺序 GetJpegSize 失败: " + LastError(m_stressReader)); return; }
            QByteArray data((int)size, 0); IMAGEPACK_U32 actual = 0;
            if (ImagePack_ReadJpeg(m_stressReader, i, reinterpret_cast<IMAGEPACK_U8*>(data.data()), size, &actual) != IMAGEPACK_OK)
            {
                Log(m_stressLog, QString("顺序 ReadJpeg #%1 失败: %2").arg(U64Text(i)).arg(LastError(m_stressReader))); return;
            }
            bytes += actual;
            if ((i % 200) == 0) QApplication::processEvents();
        }
        double sec = (double)timer.elapsed() / 1000.0;
        Log(m_stressLog, QString("顺序读取: %1 张, %2 img/s, %3 MB/s")
            .arg(U64Text(imageCount)).arg(sec > 0 ? (double)imageCount / sec : 0.0, 0, 'f', 2)
            .arg(sec > 0 ? ((double)bytes / 1024.0 / 1024.0) / sec : 0.0, 0, 'f', 2));
    }

    // 【随机读取基准】固定随机种子保证多次测试可复现；随机 globalIndex 更接近浏览/跳转式访问场景。
    const int randomCount = m_stressRandomReads->value();
    if (randomCount > 0)
    {
        std::mt19937_64 rng(123456);
        QElapsedTimer timer; timer.start();
        IMAGEPACK_U64 bytes = 0;
        for (int k = 0; k < randomCount; ++k)
        {
            IMAGEPACK_U64 index = rng() % imageCount;
            IMAGEPACK_U32 size = 0;
            if (ImagePack_GetJpegSize(m_stressReader, index, &size) != IMAGEPACK_OK) { Log(m_stressLog, "随机 GetJpegSize 失败"); return; }
            QByteArray data((int)size, 0); IMAGEPACK_U32 actual = 0;
            if (ImagePack_ReadJpeg(m_stressReader, index, reinterpret_cast<IMAGEPACK_U8*>(data.data()), size, &actual) != IMAGEPACK_OK)
            {
                Log(m_stressLog, QString("随机 ReadJpeg #%1 失败").arg(U64Text(index))); return;
            }
            bytes += actual;
            if ((k % 200) == 0) QApplication::processEvents();
        }
        double sec = (double)timer.elapsed() / 1000.0;
        Log(m_stressLog, QString("随机读取: %1 次, %2 img/s, %3 MB/s")
            .arg(randomCount).arg(sec > 0 ? (double)randomCount / sec : 0.0, 0, 'f', 2)
            .arg(sec > 0 ? ((double)bytes / 1024.0 / 1024.0) / sec : 0.0, 0, 'f', 2));
    }
}

/*
 * 功能：把本次压力测试关键参数、Flush/Refresh 指标和最终结论写入 StressSummary.txt。
 */
void ImagePackTesterWindow::WriteStressSummary(const QString& conclusion)
{
    QFile file(QDir(m_stressSessionDir).filePath("StressSummary.txt"));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) return;
    const double seconds = m_stressElapsed.isValid() ? (double)m_stressElapsed.elapsed() / 1000.0 : 0.0;
    const double flushAvg = m_stressFlushCount ? m_stressFlushTotalMs / (double)m_stressFlushCount : 0.0;
    QString text;
    text += "ImagePack QtTester Stress Summary\r\n";
    text += "SDK=" + QString::fromLatin1(ImagePack_GetApiVersionString()) + "\r\n";
    text += "Mode=" + m_stressMode->currentText() + "\r\n";
    text += "Preset=" + m_stressPreset->currentText() + "\r\n";
    text += "Written=" + U64Text(m_stressWritten) + "\r\n";
    text += QString("ElapsedSec=%1\r\n").arg(seconds, 0, 'f', 3);
    text += QString("ImageRate=%1\r\n").arg(seconds > 0 ? (double)m_stressWritten / seconds : 0.0, 0, 'f', 2);
    text += QString("FlushCount=%1\r\nFlushAvgMs=%2\r\nFlushMaxMs=%3\r\nRefreshCount=%4\r\n")
        .arg(U64Text(m_stressFlushCount)).arg(flushAvg, 0, 'f', 3).arg(m_stressFlushMaxMs, 0, 'f', 3).arg(U64Text(m_stressRefreshCount));
    text += "Conclusion=" + conclusion + "\r\n";
    file.write(text.toUtf8());
    file.close();
}
