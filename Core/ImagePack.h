#pragma once

// Fixed-width types without depending on <stdint.h> in MSVC/v140 builds.
// This avoids conflicts when old/new Visual C++ standard headers are mixed.
#if defined(_MSC_VER)
typedef unsigned __int64 IMAGE_PACK_U64;
typedef unsigned __int32 IMAGE_PACK_U32;
#else
#  include <stdint.h>
typedef uint64_t IMAGE_PACK_U64;
typedef uint32_t IMAGE_PACK_U32;
#endif

static const IMAGE_PACK_U64 IMAGE_PACK_INVALID_INDEX_VALUE = (IMAGE_PACK_U64)(~(IMAGE_PACK_U64)0);
#include <string>
#include <vector>

// 一个 .jpd 数据分卷最多保存的 JPEG 图像数量。
static const unsigned int IMAGE_PACK_FRAME_COUNT = 10000;

// 当前已打开包的基本信息。
struct IMAGE_PACK_INFO
{
    IMAGE_PACK_U64 createTimeValue;      // 包创建时间，格式通常为 yyyyMMddHHmmssfff。
    IMAGE_PACK_U64 imageCount;           // 当前读取快照中已提交的图像数量。
    unsigned int dataFileCount;    // 当前已经声明的数据分卷数量。
    std::string indexPath;         // .jph 索引文件完整路径。
};

// 单张图像在包内的定位和业务信息。
struct IMAGE_PACK_IMAGE_INFO
{
    IMAGE_PACK_U64 globalIndex;          // 从 0 开始的稳定写入顺序号。
    IMAGE_PACK_U64 sourceIndex;          // 调用方业务帧号，允许重复或乱序。
    IMAGE_PACK_U64 timeValue;            // 图像时间值，由调用方约定，通常为 yyyyMMddHHmmssfff。
    unsigned int dataFileNumber;   // 所在 .jpd 分卷编号，从 1 开始。
    IMAGE_PACK_U64 dataOffset;           // 帧头在分卷中的字节偏移。
    IMAGE_PACK_U32 jpegSize;             // JPEG 二进制数据字节数。
};

// 批量导出时选择图像的范围。
enum IMAGE_PACK_EXPORT_SCOPE
{
    IMAGE_PACK_EXPORT_ALL = 0,
    IMAGE_PACK_EXPORT_GLOBAL_INDEX_RANGE = 1,
    IMAGE_PACK_EXPORT_SOURCE_INDEX_LIST = 2,
    IMAGE_PACK_EXPORT_TIME_RANGE = 3
};

struct IMAGE_PACK_EXPORT_REQUEST
{
    IMAGE_PACK_EXPORT_SCOPE scope;
    std::string outputDirectory;
    IMAGE_PACK_U64 beginGlobalIndex;
    IMAGE_PACK_U64 endGlobalIndex;
    std::vector<IMAGE_PACK_U64> sourceIndexes;
    IMAGE_PACK_U64 beginTimeValue;
    IMAGE_PACK_U64 endTimeValue;
};

struct IMAGE_PACK_EXPORT_FAILURE
{
    IMAGE_PACK_U64 globalIndex;
    std::string errorMessage;
};

struct IMAGE_PACK_EXPORT_RESULT
{
    IMAGE_PACK_U64 snapshotImageCount;
    IMAGE_PACK_U64 requestedCount;
    IMAGE_PACK_U64 exportedCount;
    bool cancelled;
    std::vector<IMAGE_PACK_EXPORT_FAILURE> failures;
};

typedef bool (*IMAGE_PACK_EXPORT_PROGRESS_CALLBACK)(IMAGE_PACK_U64 completedCount, IMAGE_PACK_U64 totalCount, void* userData);

// Verify 分级：级别越高，检查越深入、耗时越长。
enum IMAGE_PACK_VERIFY_LEVEL
{
    IMAGE_PACK_VERIFY_STRUCTURE = 0,       // 索引、分卷、偏移、帧头、长度一致性。
    IMAGE_PACK_VERIFY_JPEG_MARKER = 1,     // STRUCTURE + JPEG SOI/EOI 标记检查。
    IMAGE_PACK_VERIFY_JPEG_DECODE = 2      // MARKER + 使用 Windows WIC 真正解码 JPEG 像素。
};

struct IMAGE_PACK_VERIFY_RESULT
{
    IMAGE_PACK_VERIFY_RESULT()
        : verifyLevel(IMAGE_PACK_VERIFY_STRUCTURE), snapshotImageCount(0), checkedCount(0),
          failedGlobalIndex(IMAGE_PACK_INVALID_INDEX_VALUE), cancelled(false) {}

    IMAGE_PACK_VERIFY_LEVEL verifyLevel;
    IMAGE_PACK_U64 snapshotImageCount;
    IMAGE_PACK_U64 checkedCount;
    IMAGE_PACK_U64 failedGlobalIndex;             // 成功时为 IMAGE_PACK_INVALID_INDEX_VALUE。
    bool cancelled;
};

typedef bool (*IMAGE_PACK_VERIFY_PROGRESS_CALLBACK)(IMAGE_PACK_U64 completedCount, IMAGE_PACK_U64 totalCount, void* userData);

// 当前对象模式，便于上层判断状态。
enum IMAGE_PACK_OPEN_MODE
{
    IMAGE_PACK_OPEN_NONE = 0,
    IMAGE_PACK_OPEN_WRITE = 1,
    IMAGE_PACK_OPEN_READ = 2
};

struct IMAGE_PACK_IMPL;

// JPEG 包的核心 C++ 读写类。
// SDK 对外发布时建议使用 ImagePackApi.h / ImagePack.dll，而不是直接跨模块传递本类或 STL 容器。
class CImagePack
{
public:
    CImagePack();
    ~CImagePack();

    bool OpenImagePack(const std::string& outputDir, const std::string& fileTimeTag,
                       IMAGE_PACK_U64 createTimeValue, std::string& errorMessage);
    bool OpenForRead(const std::string& indexPath, std::string& errorMessage);
    bool Append(IMAGE_PACK_U64 sourceIndex, IMAGE_PACK_U64 timeValue, const unsigned char* jpegData,
                IMAGE_PACK_U32 jpegSize, std::string& errorMessage);
    bool Flush(std::string& errorMessage);
    bool CloseImagePack(std::string& errorMessage);
    bool Refresh(bool& outWasReset, std::string& errorMessage);

    bool GetPackInfo(IMAGE_PACK_INFO& outInfo, std::string& errorMessage) const;
    IMAGE_PACK_U64 GetImageCount() const;
    IMAGE_PACK_OPEN_MODE GetOpenMode() const;
    bool IsOpen() const;

    bool GetImageInfo(IMAGE_PACK_U64 globalIndex, IMAGE_PACK_IMAGE_INFO& outInfo, std::string& errorMessage) const;
    bool GetFirstImageInfo(IMAGE_PACK_IMAGE_INFO& outInfo, std::string& errorMessage) const;
    bool GetLastImageInfo(IMAGE_PACK_IMAGE_INFO& outInfo, std::string& errorMessage) const;
    bool GetImageList(IMAGE_PACK_U64 beginGlobalIndex, IMAGE_PACK_U64 maximumCount,
                      std::vector<IMAGE_PACK_IMAGE_INFO>& outImages, std::string& errorMessage) const;
    bool GetAllImageList(std::vector<IMAGE_PACK_IMAGE_INFO>& outImages, std::string& errorMessage) const;

    bool FindBySourceIndex(IMAGE_PACK_U64 sourceIndex, std::vector<IMAGE_PACK_IMAGE_INFO>& outImages,
                           std::string& errorMessage) const;
    bool FindByTimeValue(IMAGE_PACK_U64 timeValue, std::vector<IMAGE_PACK_IMAGE_INFO>& outImages,
                         std::string& errorMessage) const;
    bool FindByTimeRange(IMAGE_PACK_U64 beginTimeValue, IMAGE_PACK_U64 endTimeValue,
                         std::vector<IMAGE_PACK_IMAGE_INFO>& outImages, std::string& errorMessage) const;

    // 仅返回 JPEG 大小，不读取正文，便于 DLL/调用方先分配缓冲区。
    bool GetJpegSize(IMAGE_PACK_U64 globalIndex, IMAGE_PACK_U32& outJpegSize, std::string& errorMessage) const;
    bool ReadJpeg(IMAGE_PACK_U64 globalIndex, std::vector<unsigned char>& outJpegData,
                  std::string& errorMessage) const;

    // 新版 Verify：支持进度、取消和详细结果。
    bool Verify(IMAGE_PACK_VERIFY_LEVEL verifyLevel, IMAGE_PACK_VERIFY_RESULT& outResult,
                IMAGE_PACK_VERIFY_PROGRESS_CALLBACK progressCallback, void* userData,
                std::string& errorMessage) const;

    // 兼容旧调用。false=STRUCTURE，true=JPEG_MARKER。
    bool Verify(bool deepJpegCheck, std::string& errorMessage) const;

    bool ExportImages(const IMAGE_PACK_EXPORT_REQUEST& request, IMAGE_PACK_EXPORT_RESULT& outResult,
                      IMAGE_PACK_EXPORT_PROGRESS_CALLBACK progressCallback, void* userData,
                      std::string& errorMessage) const;

private:
    CImagePack(const CImagePack&);
    CImagePack& operator=(const CImagePack&);
    bool FlushInternal(std::string& errorMessage);
    bool LoadCommittedRecords(bool& outWasReset, std::string& errorMessage);
    bool EnsureReadMode(std::string& errorMessage) const;
    bool ReadJpegByInfo(const IMAGE_PACK_IMAGE_INFO& imageInfo, std::vector<unsigned char>& outJpegData,
                        std::string& errorMessage) const;

    IMAGE_PACK_IMPL* m_impl;
};
