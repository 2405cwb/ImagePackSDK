#ifndef IMAGEPACK_DLL_EXPORTS
#define IMAGEPACK_DLL_EXPORTS
#endif
#include "ImagePackApi.h"
#include "../Core/ImagePack.h"

#if defined(_WIN32)
#include <windows.h>
#endif
#include <algorithm>
#include <string>
#include <string.h>
#include <vector>

struct API_CONTEXT
{
    CImagePack pack;
    std::string lastErrorUtf8;
};

static API_CONTEXT* Ctx(IMAGEPACK_HANDLE handle)
{
    return reinterpret_cast<API_CONTEXT*>(handle);
}

// Windows 的窄字符串文件 API 仍使用系统代码页，Linux 则直接传递 UTF-8。
static std::string Utf8ToAnsi(const char* text)
{
    // Windows 先转 Unicode，再转为现有 Core 使用的系统代码页。
    if (!text) return std::string();
#if defined(_WIN32)
    int wideCount = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, NULL, 0);
    if (wideCount <= 0) return std::string();
    std::vector<wchar_t> wide((size_t)wideCount);
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, &wide[0], wideCount)) return std::string();
    int ansiCount = WideCharToMultiByte(CP_ACP, 0, &wide[0], -1, NULL, 0, NULL, NULL);
    if (ansiCount <= 0) return std::string();
    std::vector<char> ansi((size_t)ansiCount);
    if (!WideCharToMultiByte(CP_ACP, 0, &wide[0], -1, &ansi[0], ansiCount, NULL, NULL)) return std::string();
    return std::string(&ansi[0]);
#else
    return std::string(text);
#endif
}

static std::string AnsiToUtf8(const std::string& text)
{
    // 只有 Windows 的 Core 内部消息和路径需要转回 UTF-8。
#if defined(_WIN32)
    if (text.empty()) return std::string();
    int wideCount = MultiByteToWideChar(CP_ACP, 0, text.c_str(), -1, NULL, 0);
    if (wideCount <= 0) return text;
    std::vector<wchar_t> wide((size_t)wideCount);
    if (!MultiByteToWideChar(CP_ACP, 0, text.c_str(), -1, &wide[0], wideCount)) return text;
    int utf8Count = WideCharToMultiByte(CP_UTF8, 0, &wide[0], -1, NULL, 0, NULL, NULL);
    if (utf8Count <= 0) return text;
    std::vector<char> utf8((size_t)utf8Count);
    if (!WideCharToMultiByte(CP_UTF8, 0, &wide[0], -1, &utf8[0], utf8Count, NULL, NULL)) return text;
    return std::string(&utf8[0]);
#else
    return text;
#endif
}

static int Fail(API_CONTEXT* ctx, int code, const std::string& messageAnsi)
{
    if (ctx) ctx->lastErrorUtf8 = AnsiToUtf8(messageAnsi);
    return code;
}

static int FailUtf8(API_CONTEXT* ctx, int code, const char* messageUtf8)
{
    if (ctx) ctx->lastErrorUtf8 = messageUtf8 ? messageUtf8 : "";
    return code;
}

static void Clear(API_CONTEXT* ctx)
{
    if (ctx) ctx->lastErrorUtf8.clear();
}

static int RequireOpen(API_CONTEXT* ctx)
{
    if (!ctx->pack.IsOpen()) return FailUtf8(ctx, IMAGEPACK_E_NOT_OPEN, "ImagePack handle is not open");
    return IMAGEPACK_OK;
}

static int RequireMode(API_CONTEXT* ctx, IMAGE_PACK_OPEN_MODE expected)
{
    int r = RequireOpen(ctx);
    if (r != IMAGEPACK_OK) return r;
    if (ctx->pack.GetOpenMode() != expected)
        return FailUtf8(ctx, IMAGEPACK_E_WRONG_MODE, expected == IMAGE_PACK_OPEN_READ ? "read mode required" : "write mode required");
    return IMAGEPACK_OK;
}

static bool StructSizeOk(IMAGEPACK_U32 actual, size_t expected)
{
    return actual >= expected;
}

static void FillInfo(const IMAGE_PACK_IMAGE_INFO& src, IMAGEPACK_API_IMAGE_INFO& dst)
{
    dst.structSize = sizeof(dst);
    dst.globalIndex = src.globalIndex;
    dst.sourceIndex = src.sourceIndex;
    dst.timeValue = src.timeValue;
    dst.dataFileNumber = src.dataFileNumber;
    dst.dataOffset = src.dataOffset;
    dst.jpegSize = src.jpegSize;
}

static int CopyList(API_CONTEXT* ctx,
                    const std::vector<IMAGE_PACK_IMAGE_INFO>& list,
                    IMAGEPACK_API_IMAGE_INFO* items,
                    IMAGEPACK_U64 capacity,
                    IMAGEPACK_U64* outWritten,
                    IMAGEPACK_U64* outTotalMatched)
{
    if (outWritten) *outWritten = 0;
    if (outTotalMatched) *outTotalMatched = (IMAGEPACK_U64)list.size();
    if (!items || capacity == 0) return IMAGEPACK_OK;

    IMAGEPACK_U64 n = (std::min)(capacity, (IMAGEPACK_U64)list.size());
    for (IMAGEPACK_U64 i = 0; i < n; ++i) FillInfo(list[(size_t)i], items[i]);
    if (outWritten) *outWritten = n;
    if (n < (IMAGEPACK_U64)list.size())
        return FailUtf8(ctx, IMAGEPACK_E_BUFFER_TOO_SMALL, "result buffer is smaller than matched record count");
    Clear(ctx);
    return IMAGEPACK_OK;
}

struct ProgressBridge
{
    IMAGEPACK_PROGRESS_CALLBACK callback;
    void* userData;
};

static bool CoreProgress(IMAGEPACK_U64 completed, IMAGEPACK_U64 total, void* user)
{
    ProgressBridge* bridge = reinterpret_cast<ProgressBridge*>(user);
    return !bridge || !bridge->callback || bridge->callback(completed, total, bridge->userData) != 0;
}

extern "C" {

IMAGEPACK_U32 IMAGEPACK_CALL ImagePack_GetApiVersion(void)
{
    return IMAGEPACK_API_VERSION;
}

const char* IMAGEPACK_CALL ImagePack_GetApiVersionString(void)
{
    return "1.1.1";
}

const char* IMAGEPACK_CALL ImagePack_GetResultDescription(IMAGEPACK_I32 code)
{
    switch (code)
    {
    case IMAGEPACK_OK: return "OK";
    case IMAGEPACK_E_INVALID_ARGUMENT: return "invalid argument";
    case IMAGEPACK_E_INVALID_HANDLE: return "invalid handle";
    case IMAGEPACK_E_NOT_OPEN: return "handle is not open";
    case IMAGEPACK_E_WRONG_MODE: return "wrong open mode";
    case IMAGEPACK_E_STRUCT_SIZE_MISMATCH: return "structSize is too small for this API version";
    case IMAGEPACK_E_OPEN_FAILED: return "open failed";
    case IMAGEPACK_E_READ_FAILED: return "read failed";
    case IMAGEPACK_E_WRITE_FAILED: return "write failed";
    case IMAGEPACK_E_BUFFER_TOO_SMALL: return "buffer too small";
    case IMAGEPACK_E_INDEX_OUT_OF_RANGE: return "globalIndex out of range";
    case IMAGEPACK_E_VERIFY_FAILED: return "verify failed";
    case IMAGEPACK_E_EXPORT_FAILED: return "export failed";
    case IMAGEPACK_E_CANCELLED: return "operation cancelled";
    case IMAGEPACK_E_INTERNAL: return "internal error";
    default: return "unknown result code";
    }
}

IMAGEPACK_HANDLE IMAGEPACK_CALL ImagePack_Create(void)
{
    try { return new API_CONTEXT(); }
    catch (...) { return NULL; }
}

void IMAGEPACK_CALL ImagePack_Destroy(IMAGEPACK_HANDLE handle)
{
    delete Ctx(handle);
}

int IMAGEPACK_CALL ImagePack_GetOpenMode(IMAGEPACK_HANDLE handle, IMAGEPACK_I32* outMode)
{
    API_CONTEXT* ctx = Ctx(handle);
    if (!ctx) return IMAGEPACK_E_INVALID_HANDLE;
    if (!outMode) return FailUtf8(ctx, IMAGEPACK_E_INVALID_ARGUMENT, "outMode is null");
    *outMode = (IMAGEPACK_I32)ctx->pack.GetOpenMode();
    Clear(ctx);
    return IMAGEPACK_OK;
}

int IMAGEPACK_CALL ImagePack_IsOpen(IMAGEPACK_HANDLE handle, IMAGEPACK_I32* outIsOpen)
{
    API_CONTEXT* ctx = Ctx(handle);
    if (!ctx) return IMAGEPACK_E_INVALID_HANDLE;
    if (!outIsOpen) return FailUtf8(ctx, IMAGEPACK_E_INVALID_ARGUMENT, "outIsOpen is null");
    *outIsOpen = ctx->pack.IsOpen() ? 1 : 0;
    Clear(ctx);
    return IMAGEPACK_OK;
}

int IMAGEPACK_CALL ImagePack_GetLastError(IMAGEPACK_HANDLE handle,
                                          char* buffer,
                                          IMAGEPACK_U32 bufferSize,
                                          IMAGEPACK_U32* outRequiredSize)
{
    API_CONTEXT* ctx = Ctx(handle);
    if (!ctx) return IMAGEPACK_E_INVALID_HANDLE;
    IMAGEPACK_U32 required = (IMAGEPACK_U32)ctx->lastErrorUtf8.size() + 1;
    if (outRequiredSize) *outRequiredSize = required;
    if (!buffer || bufferSize == 0) return IMAGEPACK_OK;
    if (bufferSize < required)
    {
        buffer[0] = 0;
        return IMAGEPACK_E_BUFFER_TOO_SMALL;
    }
    memcpy(buffer, ctx->lastErrorUtf8.c_str(), required);
    return IMAGEPACK_OK;
}

int IMAGEPACK_CALL ImagePack_OpenWriter(IMAGEPACK_HANDLE handle,
                                        const char* outputDirUtf8,
                                        const char* fileTimeTagUtf8,
                                        IMAGEPACK_U64 createTimeValue)
{
    API_CONTEXT* ctx = Ctx(handle);
    if (!ctx) return IMAGEPACK_E_INVALID_HANDLE;
    if (!outputDirUtf8 || !fileTimeTagUtf8 || !outputDirUtf8[0] || !fileTimeTagUtf8[0])
        return FailUtf8(ctx, IMAGEPACK_E_INVALID_ARGUMENT, "output directory and file time tag are required");
    if (ctx->pack.IsOpen()) return FailUtf8(ctx, IMAGEPACK_E_WRONG_MODE, "handle is already open; close it before OpenWriter");
    std::string error;
    if (!ctx->pack.OpenImagePack(Utf8ToAnsi(outputDirUtf8), Utf8ToAnsi(fileTimeTagUtf8), createTimeValue, error))
        return Fail(ctx, IMAGEPACK_E_OPEN_FAILED, error);
    Clear(ctx);
    return IMAGEPACK_OK;
}

int IMAGEPACK_CALL ImagePack_Append(IMAGEPACK_HANDLE handle,
                                    IMAGEPACK_U64 sourceIndex,
                                    IMAGEPACK_U64 timeValue,
                                    const IMAGEPACK_U8* jpegData,
                                    IMAGEPACK_U32 jpegSize)
{
    API_CONTEXT* ctx = Ctx(handle);
    if (!ctx) return IMAGEPACK_E_INVALID_HANDLE;
    int mode = RequireMode(ctx, IMAGE_PACK_OPEN_WRITE);
    if (mode != IMAGEPACK_OK) return mode;
    if (!jpegData || jpegSize == 0) return FailUtf8(ctx, IMAGEPACK_E_INVALID_ARGUMENT, "JPEG buffer is empty");
    std::string error;
    if (!ctx->pack.Append(sourceIndex, timeValue, jpegData, jpegSize, error))
        return Fail(ctx, IMAGEPACK_E_WRITE_FAILED, error);
    Clear(ctx);
    return IMAGEPACK_OK;
}

int IMAGEPACK_CALL ImagePack_Flush(IMAGEPACK_HANDLE handle)
{
    API_CONTEXT* ctx = Ctx(handle);
    if (!ctx) return IMAGEPACK_E_INVALID_HANDLE;
    int mode = RequireMode(ctx, IMAGE_PACK_OPEN_WRITE);
    if (mode != IMAGEPACK_OK) return mode;
    std::string error;
    if (!ctx->pack.Flush(error)) return Fail(ctx, IMAGEPACK_E_WRITE_FAILED, error);
    Clear(ctx);
    return IMAGEPACK_OK;
}

int IMAGEPACK_CALL ImagePack_Close(IMAGEPACK_HANDLE handle)
{
    API_CONTEXT* ctx = Ctx(handle);
    if (!ctx) return IMAGEPACK_E_INVALID_HANDLE;
    std::string error;
    if (!ctx->pack.CloseImagePack(error)) return Fail(ctx, IMAGEPACK_E_INTERNAL, error);
    Clear(ctx);
    return IMAGEPACK_OK;
}

int IMAGEPACK_CALL ImagePack_OpenReader(IMAGEPACK_HANDLE handle, const char* indexPathUtf8)
{
    API_CONTEXT* ctx = Ctx(handle);
    if (!ctx) return IMAGEPACK_E_INVALID_HANDLE;
    if (!indexPathUtf8 || !indexPathUtf8[0]) return FailUtf8(ctx, IMAGEPACK_E_INVALID_ARGUMENT, "index path is required");
    if (ctx->pack.IsOpen()) return FailUtf8(ctx, IMAGEPACK_E_WRONG_MODE, "handle is already open; close it before OpenReader");
    std::string error;
    if (!ctx->pack.OpenForRead(Utf8ToAnsi(indexPathUtf8), error)) return Fail(ctx, IMAGEPACK_E_OPEN_FAILED, error);
    Clear(ctx);
    return IMAGEPACK_OK;
}

int IMAGEPACK_CALL ImagePack_Refresh(IMAGEPACK_HANDLE handle, IMAGEPACK_I32* outWasReset)
{
    API_CONTEXT* ctx = Ctx(handle);
    if (!ctx) return IMAGEPACK_E_INVALID_HANDLE;
    int mode = RequireMode(ctx, IMAGE_PACK_OPEN_READ);
    if (mode != IMAGEPACK_OK) return mode;
    bool reset = false;
    std::string error;
    if (!ctx->pack.Refresh(reset, error)) return Fail(ctx, IMAGEPACK_E_READ_FAILED, error);
    if (outWasReset) *outWasReset = reset ? 1 : 0;
    Clear(ctx);
    return IMAGEPACK_OK;
}

int IMAGEPACK_CALL ImagePack_GetPackInfo(IMAGEPACK_HANDLE handle, IMAGEPACK_API_PACK_INFO* outInfo)
{
    API_CONTEXT* ctx = Ctx(handle);
    if (!ctx) return IMAGEPACK_E_INVALID_HANDLE;
    int mode = RequireMode(ctx, IMAGE_PACK_OPEN_READ);
    if (mode != IMAGEPACK_OK) return mode;
    if (!outInfo) return FailUtf8(ctx, IMAGEPACK_E_INVALID_ARGUMENT, "outInfo is null");
    if (!StructSizeOk(outInfo->structSize, sizeof(IMAGEPACK_API_PACK_INFO)))
        return FailUtf8(ctx, IMAGEPACK_E_STRUCT_SIZE_MISMATCH, "IMAGEPACK_API_PACK_INFO.structSize is too small");
    IMAGE_PACK_INFO info;
    std::string error;
    if (!ctx->pack.GetPackInfo(info, error)) return Fail(ctx, IMAGEPACK_E_READ_FAILED, error);
    outInfo->structSize = sizeof(*outInfo);
    outInfo->createTimeValue = info.createTimeValue;
    outInfo->imageCount = info.imageCount;
    outInfo->dataFileCount = info.dataFileCount;
    Clear(ctx);
    return IMAGEPACK_OK;
}

int IMAGEPACK_CALL ImagePack_GetImageCount(IMAGEPACK_HANDLE handle, IMAGEPACK_U64* outCount)
{
    API_CONTEXT* ctx = Ctx(handle);
    if (!ctx) return IMAGEPACK_E_INVALID_HANDLE;
    int r = RequireOpen(ctx);
    if (r != IMAGEPACK_OK) return r;
    if (!outCount) return FailUtf8(ctx, IMAGEPACK_E_INVALID_ARGUMENT, "outCount is null");
    *outCount = ctx->pack.GetImageCount();
    Clear(ctx);
    return IMAGEPACK_OK;
}

int IMAGEPACK_CALL ImagePack_GetImageInfo(IMAGEPACK_HANDLE handle,
                                          IMAGEPACK_U64 globalIndex,
                                          IMAGEPACK_API_IMAGE_INFO* outInfo)
{
    API_CONTEXT* ctx = Ctx(handle);
    if (!ctx) return IMAGEPACK_E_INVALID_HANDLE;
    int mode = RequireMode(ctx, IMAGE_PACK_OPEN_READ);
    if (mode != IMAGEPACK_OK) return mode;
    if (!outInfo) return FailUtf8(ctx, IMAGEPACK_E_INVALID_ARGUMENT, "outInfo is null");
    if (!StructSizeOk(outInfo->structSize, sizeof(IMAGEPACK_API_IMAGE_INFO)))
        return FailUtf8(ctx, IMAGEPACK_E_STRUCT_SIZE_MISMATCH, "IMAGEPACK_API_IMAGE_INFO.structSize is too small");
    IMAGE_PACK_IMAGE_INFO info;
    std::string error;
    if (!ctx->pack.GetImageInfo(globalIndex, info, error)) return Fail(ctx, IMAGEPACK_E_INDEX_OUT_OF_RANGE, error);
    FillInfo(info, *outInfo);
    Clear(ctx);
    return IMAGEPACK_OK;
}

int IMAGEPACK_CALL ImagePack_GetFirstImageInfo(IMAGEPACK_HANDLE handle, IMAGEPACK_API_IMAGE_INFO* outInfo)
{
    API_CONTEXT* ctx = Ctx(handle);
    if (!ctx) return IMAGEPACK_E_INVALID_HANDLE;
    int mode = RequireMode(ctx, IMAGE_PACK_OPEN_READ);
    if (mode != IMAGEPACK_OK) return mode;
    if (!outInfo) return FailUtf8(ctx, IMAGEPACK_E_INVALID_ARGUMENT, "outInfo is null");
    if (!StructSizeOk(outInfo->structSize, sizeof(IMAGEPACK_API_IMAGE_INFO)))
        return FailUtf8(ctx, IMAGEPACK_E_STRUCT_SIZE_MISMATCH, "IMAGEPACK_API_IMAGE_INFO.structSize is too small");
    IMAGE_PACK_IMAGE_INFO info;
    std::string error;
    if (!ctx->pack.GetFirstImageInfo(info, error)) return Fail(ctx, IMAGEPACK_E_INDEX_OUT_OF_RANGE, error);
    FillInfo(info, *outInfo);
    Clear(ctx);
    return IMAGEPACK_OK;
}

int IMAGEPACK_CALL ImagePack_GetLastImageInfo(IMAGEPACK_HANDLE handle, IMAGEPACK_API_IMAGE_INFO* outInfo)
{
    API_CONTEXT* ctx = Ctx(handle);
    if (!ctx) return IMAGEPACK_E_INVALID_HANDLE;
    int mode = RequireMode(ctx, IMAGE_PACK_OPEN_READ);
    if (mode != IMAGEPACK_OK) return mode;
    if (!outInfo) return FailUtf8(ctx, IMAGEPACK_E_INVALID_ARGUMENT, "outInfo is null");
    if (!StructSizeOk(outInfo->structSize, sizeof(IMAGEPACK_API_IMAGE_INFO)))
        return FailUtf8(ctx, IMAGEPACK_E_STRUCT_SIZE_MISMATCH, "IMAGEPACK_API_IMAGE_INFO.structSize is too small");
    IMAGE_PACK_IMAGE_INFO info;
    std::string error;
    if (!ctx->pack.GetLastImageInfo(info, error)) return Fail(ctx, IMAGEPACK_E_INDEX_OUT_OF_RANGE, error);
    FillInfo(info, *outInfo);
    Clear(ctx);
    return IMAGEPACK_OK;
}

int IMAGEPACK_CALL ImagePack_GetImageList(IMAGEPACK_HANDLE handle,
                                          IMAGEPACK_U64 beginGlobalIndex,
                                          IMAGEPACK_U64 maximumCount,
                                          IMAGEPACK_API_IMAGE_INFO* items,
                                          IMAGEPACK_U64 capacity,
                                          IMAGEPACK_U64* outWritten,
                                          IMAGEPACK_U64* outTotalMatched)
{
    API_CONTEXT* ctx = Ctx(handle);
    if (!ctx) return IMAGEPACK_E_INVALID_HANDLE;
    int mode = RequireMode(ctx, IMAGE_PACK_OPEN_READ);
    if (mode != IMAGEPACK_OK) return mode;
    std::vector<IMAGE_PACK_IMAGE_INFO> list;
    std::string error;
    if (!ctx->pack.GetImageList(beginGlobalIndex, maximumCount, list, error)) return Fail(ctx, IMAGEPACK_E_READ_FAILED, error);
    Clear(ctx);
    return CopyList(ctx, list, items, capacity, outWritten, outTotalMatched);
}

int IMAGEPACK_CALL ImagePack_FindBySourceIndex(IMAGEPACK_HANDLE handle,
                                               IMAGEPACK_U64 sourceIndex,
                                               IMAGEPACK_API_IMAGE_INFO* items,
                                               IMAGEPACK_U64 capacity,
                                               IMAGEPACK_U64* outWritten,
                                               IMAGEPACK_U64* outTotalMatched)
{
    API_CONTEXT* ctx = Ctx(handle);
    if (!ctx) return IMAGEPACK_E_INVALID_HANDLE;
    int mode = RequireMode(ctx, IMAGE_PACK_OPEN_READ);
    if (mode != IMAGEPACK_OK) return mode;
    std::vector<IMAGE_PACK_IMAGE_INFO> list;
    std::string error;
    if (!ctx->pack.FindBySourceIndex(sourceIndex, list, error)) return Fail(ctx, IMAGEPACK_E_READ_FAILED, error);
    Clear(ctx);
    return CopyList(ctx, list, items, capacity, outWritten, outTotalMatched);
}

int IMAGEPACK_CALL ImagePack_FindByTimeValue(IMAGEPACK_HANDLE handle,
                                             IMAGEPACK_U64 timeValue,
                                             IMAGEPACK_API_IMAGE_INFO* items,
                                             IMAGEPACK_U64 capacity,
                                             IMAGEPACK_U64* outWritten,
                                             IMAGEPACK_U64* outTotalMatched)
{
    API_CONTEXT* ctx = Ctx(handle);
    if (!ctx) return IMAGEPACK_E_INVALID_HANDLE;
    int mode = RequireMode(ctx, IMAGE_PACK_OPEN_READ);
    if (mode != IMAGEPACK_OK) return mode;
    std::vector<IMAGE_PACK_IMAGE_INFO> list;
    std::string error;
    if (!ctx->pack.FindByTimeValue(timeValue, list, error)) return Fail(ctx, IMAGEPACK_E_READ_FAILED, error);
    Clear(ctx);
    return CopyList(ctx, list, items, capacity, outWritten, outTotalMatched);
}

int IMAGEPACK_CALL ImagePack_FindByTimeRange(IMAGEPACK_HANDLE handle,
                                             IMAGEPACK_U64 beginTimeValue,
                                             IMAGEPACK_U64 endTimeValue,
                                             IMAGEPACK_API_IMAGE_INFO* items,
                                             IMAGEPACK_U64 capacity,
                                             IMAGEPACK_U64* outWritten,
                                             IMAGEPACK_U64* outTotalMatched)
{
    API_CONTEXT* ctx = Ctx(handle);
    if (!ctx) return IMAGEPACK_E_INVALID_HANDLE;
    int mode = RequireMode(ctx, IMAGE_PACK_OPEN_READ);
    if (mode != IMAGEPACK_OK) return mode;
    std::vector<IMAGE_PACK_IMAGE_INFO> list;
    std::string error;
    if (!ctx->pack.FindByTimeRange(beginTimeValue, endTimeValue, list, error)) return Fail(ctx, IMAGEPACK_E_READ_FAILED, error);
    Clear(ctx);
    return CopyList(ctx, list, items, capacity, outWritten, outTotalMatched);
}

int IMAGEPACK_CALL ImagePack_FindNearestByTimeValue(IMAGEPACK_HANDLE handle,
                                                     IMAGEPACK_U64 targetTimeValue,
                                                     IMAGEPACK_API_IMAGE_INFO* outInfo,
                                                     IMAGEPACK_U64* outAbsoluteDifference)
{
    API_CONTEXT* ctx = Ctx(handle);
    if (!ctx) return IMAGEPACK_E_INVALID_HANDLE;
    int mode = RequireMode(ctx, IMAGE_PACK_OPEN_READ);
    if (mode != IMAGEPACK_OK) return mode;
    if (!outInfo) return FailUtf8(ctx, IMAGEPACK_E_INVALID_ARGUMENT, "outInfo is null");
    if (!StructSizeOk(outInfo->structSize, sizeof(IMAGEPACK_API_IMAGE_INFO)))
        return FailUtf8(ctx, IMAGEPACK_E_STRUCT_SIZE_MISMATCH, "IMAGEPACK_API_IMAGE_INFO.structSize is too small");

    std::vector<IMAGE_PACK_IMAGE_INFO> list;
    std::string error;
    if (!ctx->pack.GetAllImageList(list, error)) return Fail(ctx, IMAGEPACK_E_READ_FAILED, error);
    if (list.empty()) return FailUtf8(ctx, IMAGEPACK_E_INDEX_OUT_OF_RANGE, "pack has no committed images");

    size_t bestIndex = 0;
    IMAGEPACK_U64 bestDiff = list[0].timeValue >= targetTimeValue ? list[0].timeValue - targetTimeValue : targetTimeValue - list[0].timeValue;
    for (size_t i = 1; i < list.size(); ++i)
    {
        IMAGEPACK_U64 diff = list[i].timeValue >= targetTimeValue ? list[i].timeValue - targetTimeValue : targetTimeValue - list[i].timeValue;
        if (diff < bestDiff)
        {
            bestDiff = diff;
            bestIndex = i;
        }
    }
    FillInfo(list[bestIndex], *outInfo);
    if (outAbsoluteDifference) *outAbsoluteDifference = bestDiff;
    Clear(ctx);
    return IMAGEPACK_OK;
}

int IMAGEPACK_CALL ImagePack_GetJpegSize(IMAGEPACK_HANDLE handle, IMAGEPACK_U64 globalIndex, IMAGEPACK_U32* outJpegSize)
{
    API_CONTEXT* ctx = Ctx(handle);
    if (!ctx) return IMAGEPACK_E_INVALID_HANDLE;
    int mode = RequireMode(ctx, IMAGE_PACK_OPEN_READ);
    if (mode != IMAGEPACK_OK) return mode;
    if (!outJpegSize) return FailUtf8(ctx, IMAGEPACK_E_INVALID_ARGUMENT, "outJpegSize is null");
    std::string error;
    if (!ctx->pack.GetJpegSize(globalIndex, *outJpegSize, error)) return Fail(ctx, IMAGEPACK_E_INDEX_OUT_OF_RANGE, error);
    Clear(ctx);
    return IMAGEPACK_OK;
}

int IMAGEPACK_CALL ImagePack_ReadJpeg(IMAGEPACK_HANDLE handle,
                                      IMAGEPACK_U64 globalIndex,
                                      IMAGEPACK_U8* buffer,
                                      IMAGEPACK_U32 bufferSize,
                                      IMAGEPACK_U32* outActualSize)
{
    API_CONTEXT* ctx = Ctx(handle);
    if (!ctx) return IMAGEPACK_E_INVALID_HANDLE;
    int mode = RequireMode(ctx, IMAGE_PACK_OPEN_READ);
    if (mode != IMAGEPACK_OK) return mode;

    IMAGEPACK_U32 required = 0;
    std::string error;
    if (!ctx->pack.GetJpegSize(globalIndex, required, error)) return Fail(ctx, IMAGEPACK_E_INDEX_OUT_OF_RANGE, error);
    if (outActualSize) *outActualSize = required;
    if (!buffer || bufferSize < required)
        return FailUtf8(ctx, IMAGEPACK_E_BUFFER_TOO_SMALL, "JPEG buffer is too small; call ImagePack_GetJpegSize first");

    std::vector<unsigned char> jpeg;
    if (!ctx->pack.ReadJpeg(globalIndex, jpeg, error)) return Fail(ctx, IMAGEPACK_E_READ_FAILED, error);
    if (jpeg.size() != required) return FailUtf8(ctx, IMAGEPACK_E_READ_FAILED, "JPEG size changed unexpectedly while reading");
    if (!jpeg.empty()) memcpy(buffer, &jpeg[0], jpeg.size());
    Clear(ctx);
    return IMAGEPACK_OK;
}

int IMAGEPACK_CALL ImagePack_Verify(IMAGEPACK_HANDLE handle,
                                    IMAGEPACK_I32 verifyLevel,
                                    IMAGEPACK_API_VERIFY_REPORT* outReport,
                                    IMAGEPACK_PROGRESS_CALLBACK callback,
                                    void* userData)
{
    API_CONTEXT* ctx = Ctx(handle);
    if (!ctx) return IMAGEPACK_E_INVALID_HANDLE;
    int mode = RequireMode(ctx, IMAGE_PACK_OPEN_READ);
    if (mode != IMAGEPACK_OK) return mode;
    if (!outReport) return FailUtf8(ctx, IMAGEPACK_E_INVALID_ARGUMENT, "outReport is null");
    if (!StructSizeOk(outReport->structSize, sizeof(IMAGEPACK_API_VERIFY_REPORT)))
        return FailUtf8(ctx, IMAGEPACK_E_STRUCT_SIZE_MISMATCH, "IMAGEPACK_API_VERIFY_REPORT.structSize is too small");
    if (verifyLevel < IMAGEPACK_API_VERIFY_STRUCTURE || verifyLevel > IMAGEPACK_API_VERIFY_JPEG_DECODE)
        return FailUtf8(ctx, IMAGEPACK_E_INVALID_ARGUMENT, "invalid verify level");

    IMAGE_PACK_VERIFY_RESULT report;
    std::string error;
    ProgressBridge bridge = { callback, userData };
    bool ok = ctx->pack.Verify((IMAGE_PACK_VERIFY_LEVEL)verifyLevel,
                               report,
                               callback ? CoreProgress : NULL,
                               &bridge,
                               error);
    outReport->structSize = sizeof(*outReport);
    outReport->verifyLevel = (IMAGEPACK_I32)report.verifyLevel;
    outReport->snapshotImageCount = report.snapshotImageCount;
    outReport->checkedCount = report.checkedCount;
    outReport->failedGlobalIndex = report.failedGlobalIndex;
    outReport->cancelled = report.cancelled ? 1 : 0;
    if (!ok) return Fail(ctx, IMAGEPACK_E_VERIFY_FAILED, error);
    Clear(ctx);
    return report.cancelled ? IMAGEPACK_E_CANCELLED : IMAGEPACK_OK;
}

int IMAGEPACK_CALL ImagePack_ExportImages(IMAGEPACK_HANDLE handle,
                                          const IMAGEPACK_API_EXPORT_REQUEST* request,
                                          IMAGEPACK_API_EXPORT_RESULT* outResult,
                                          IMAGEPACK_PROGRESS_CALLBACK callback,
                                          void* userData)
{
    API_CONTEXT* ctx = Ctx(handle);
    if (!ctx) return IMAGEPACK_E_INVALID_HANDLE;
    int mode = RequireMode(ctx, IMAGE_PACK_OPEN_READ);
    if (mode != IMAGEPACK_OK) return mode;
    if (!request || !outResult) return FailUtf8(ctx, IMAGEPACK_E_INVALID_ARGUMENT, "request/outResult is null");
    if (!StructSizeOk(request->structSize, sizeof(IMAGEPACK_API_EXPORT_REQUEST)) ||
        !StructSizeOk(outResult->structSize, sizeof(IMAGEPACK_API_EXPORT_RESULT)))
        return FailUtf8(ctx, IMAGEPACK_E_STRUCT_SIZE_MISMATCH, "export request/result structSize is too small");
    if (!request->outputDirectoryUtf8 || !request->outputDirectoryUtf8[0])
        return FailUtf8(ctx, IMAGEPACK_E_INVALID_ARGUMENT, "output directory is required");
    if (request->scope < IMAGEPACK_API_EXPORT_ALL || request->scope > IMAGEPACK_API_EXPORT_TIME_RANGE)
        return FailUtf8(ctx, IMAGEPACK_E_INVALID_ARGUMENT, "invalid export scope");

    IMAGE_PACK_EXPORT_REQUEST coreRequest;
    coreRequest.scope = (IMAGE_PACK_EXPORT_SCOPE)request->scope;
    coreRequest.outputDirectory = Utf8ToAnsi(request->outputDirectoryUtf8);
    coreRequest.beginGlobalIndex = request->beginGlobalIndex;
    coreRequest.endGlobalIndex = request->endGlobalIndex;
    coreRequest.beginTimeValue = request->beginTimeValue;
    coreRequest.endTimeValue = request->endTimeValue;
    if (request->sourceIndexes && request->sourceIndexCount)
        coreRequest.sourceIndexes.assign(request->sourceIndexes, request->sourceIndexes + request->sourceIndexCount);

    IMAGE_PACK_EXPORT_RESULT coreResult;
    std::string error;
    ProgressBridge bridge = { callback, userData };
    if (!ctx->pack.ExportImages(coreRequest,
                                coreResult,
                                callback ? CoreProgress : NULL,
                                &bridge,
                                error))
        return Fail(ctx, IMAGEPACK_E_EXPORT_FAILED, error);

    outResult->structSize = sizeof(*outResult);
    outResult->snapshotImageCount = coreResult.snapshotImageCount;
    outResult->requestedCount = coreResult.requestedCount;
    outResult->exportedCount = coreResult.exportedCount;
    outResult->failedCount = (IMAGEPACK_U64)coreResult.failures.size();
    outResult->cancelled = coreResult.cancelled ? 1 : 0;
    Clear(ctx);
    return coreResult.cancelled ? IMAGEPACK_E_CANCELLED : IMAGEPACK_OK;
}

} // extern "C"
