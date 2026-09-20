#include "ImagePackApi.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <chrono>
#include <random>
#include <string>
#include <vector>

static std::string ErrorText(IMAGEPACK_HANDLE handle)
{
    IMAGEPACK_U32 required = 0;
    ImagePack_GetLastError(handle, NULL, 0, &required);
    std::vector<char> buffer(required ? required : 1, 0);
    ImagePack_GetLastError(handle, &buffer[0], (IMAGEPACK_U32)buffer.size(), NULL);
    return std::string(&buffer[0]);
}

static bool ReadOne(IMAGEPACK_HANDLE handle, IMAGEPACK_U64 index, IMAGEPACK_U64& bytes)
{
    IMAGEPACK_U32 size = 0;
    if (ImagePack_GetJpegSize(handle, index, &size) != IMAGEPACK_OK) return false;
    std::vector<unsigned char> data(size);
    IMAGEPACK_U32 actual = 0;
    if (ImagePack_ReadJpeg(handle, index, data.empty() ? NULL : &data[0], size, &actual) != IMAGEPACK_OK) return false;
    bytes += actual;
    return actual == size;
}

static bool FileExists(const std::string& path)
{
    DWORD attributes = GetFileAttributesA(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

static bool WriteInvalidFile(const std::string& path)
{
    FILE* file = NULL;
    const unsigned char invalidData[] = { 0x00, 0x01, 0x02, 0x03 };
    bool ok = fopen_s(&file, path.c_str(), "wb") == 0 && file != NULL;
    if (ok) ok = fwrite(invalidData, 1, sizeof(invalidData), file) == sizeof(invalidData);
    if (file != NULL && fclose(file) != 0) ok = false;
    return ok;
}

static void CleanupNamingTestFiles(const std::string& directory)
{
    const char* names[] =
    {
        "img_naming_self_test.jph",
        "img_naming_self_test_0001.jpd",
        "img_naming_self_test_0002.jpd",
        "img-naming_self_test.jph",
        "0001-img-naming_self_test.jpd",
        "0002-img-naming_self_test.jpd"
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
        DeleteFileA((directory + "\\" + names[i]).c_str());
    const std::string exportDirectory = directory + "\\export";
    DeleteFileA((exportDirectory + "\\0_0_20260828000000000.jpg").c_str());
    RemoveDirectoryA(exportDirectory.c_str());
    RemoveDirectoryA(directory.c_str());
}

static bool OpenAndReadNamingTest(const std::string& indexPath, IMAGEPACK_U64 expectedCount)
{
    IMAGEPACK_HANDLE reader = ImagePack_Create();
    if (!reader) return false;
    int r = ImagePack_OpenReader(reader, indexPath.c_str());
    IMAGEPACK_U64 count = 0;
    IMAGEPACK_U64 bytes = 0;
    bool ok = r == IMAGEPACK_OK &&
              ImagePack_GetImageCount(reader, &count) == IMAGEPACK_OK &&
              count == expectedCount &&
              ReadOne(reader, 0, bytes) &&
              ReadOne(reader, expectedCount - 1, bytes);
    if (!ok) printf("Naming self-test reader failed: %s\n", ErrorText(reader).c_str());
    ImagePack_Close(reader);
    ImagePack_Destroy(reader);
    return ok;
}

static bool VerifyAndExportNamingTest(const std::string& indexPath, const std::string& directory)
{
    const std::string exportDirectory = directory + "\\export";
    if (!CreateDirectoryA(exportDirectory.c_str(), NULL)) return false;

    IMAGEPACK_HANDLE reader = ImagePack_Create();
    if (!reader) return false;
    int r = ImagePack_OpenReader(reader, indexPath.c_str());

    IMAGEPACK_API_VERIFY_REPORT report = { sizeof(report) };
    if (r == IMAGEPACK_OK)
        r = ImagePack_Verify(reader, IMAGEPACK_API_VERIFY_JPEG_MARKER, &report, NULL, NULL);

    IMAGEPACK_API_EXPORT_REQUEST request = { sizeof(request) };
    request.scope = IMAGEPACK_API_EXPORT_GLOBAL_INDEX_RANGE;
    request.outputDirectoryUtf8 = exportDirectory.c_str();
    request.beginGlobalIndex = 0;
    request.endGlobalIndex = 0;
    IMAGEPACK_API_EXPORT_RESULT result = { sizeof(result) };
    if (r == IMAGEPACK_OK)
        r = ImagePack_ExportImages(reader, &request, &result, NULL, NULL);

    const bool ok = r == IMAGEPACK_OK && report.checkedCount == 10001 &&
                    result.exportedCount == 1 &&
                    FileExists(exportDirectory + "\\0_0_20260828000000000.jpg");
    if (!ok) printf("Naming self-test Verify/Export failed: %s\n", ErrorText(reader).c_str());
    ImagePack_Close(reader);
    ImagePack_Destroy(reader);
    return ok;
}

static bool RunNamingSelfTest()
{
    char tempPath[MAX_PATH] = {0};
    if (GetTempPathA(MAX_PATH, tempPath) == 0) return false;

    char directoryName[96] = {0};
    sprintf_s(directoryName, sizeof(directoryName), "ImagePackNaming_%lu_%lu",
              (unsigned long)GetCurrentProcessId(), (unsigned long)GetTickCount());
    const std::string directory = std::string(tempPath) + directoryName;
    if (!CreateDirectoryA(directory.c_str(), NULL)) return false;

    const std::string newIndex = directory + "\\img_naming_self_test.jph";
    const std::string newData1 = directory + "\\img_naming_self_test_0001.jpd";
    const std::string newData2 = directory + "\\img_naming_self_test_0002.jpd";
    const std::string oldIndex = directory + "\\img-naming_self_test.jph";
    const std::string oldData1 = directory + "\\0001-img-naming_self_test.jpd";
    const std::string oldData2 = directory + "\\0002-img-naming_self_test.jpd";
    const unsigned char jpegMarker[] = { 0xFF, 0xD8, 0xFF, 0xD9 };
    const IMAGEPACK_U64 imageCount = 10001;

    IMAGEPACK_HANDLE writer = ImagePack_Create();
    if (!writer)
    {
        CleanupNamingTestFiles(directory);
        return false;
    }
    int r = ImagePack_OpenWriter(writer, directory.c_str(), "naming_self_test", 20260828000000000ULL);
    for (IMAGEPACK_U64 i = 0; r == IMAGEPACK_OK && i < imageCount; ++i)
        r = ImagePack_Append(writer, i, 20260828000000000ULL + i, jpegMarker, (IMAGEPACK_U32)sizeof(jpegMarker));
    if (r == IMAGEPACK_OK) r = ImagePack_Close(writer);
    if (r != IMAGEPACK_OK) printf("Naming self-test writer failed: %s\n", ErrorText(writer).c_str());
    ImagePack_Destroy(writer);

    bool ok = r == IMAGEPACK_OK && FileExists(newIndex) && FileExists(newData1) && FileExists(newData2) &&
              !FileExists(oldIndex) && !FileExists(oldData1) && !FileExists(oldData2);
    if (ok) ok = OpenAndReadNamingTest(newIndex, imageCount);
    if (ok) ok = VerifyAndExportNamingTest(newIndex, directory);

    // 新旧候选同时存在时，img_ 索引必须优先读取新命名分卷。
    if (ok) ok = WriteInvalidFile(oldData1) && OpenAndReadNamingTest(newIndex, imageCount);
    DeleteFileA(oldData1.c_str());

    if (ok) ok = MoveFileA(newIndex.c_str(), oldIndex.c_str()) != FALSE &&
                 MoveFileA(newData1.c_str(), oldData1.c_str()) != FALSE &&
                 MoveFileA(newData2.c_str(), oldData2.c_str()) != FALSE;
    if (ok) ok = OpenAndReadNamingTest(oldIndex, imageCount);

    // 新旧候选同时存在时，img- 索引必须优先读取旧命名分卷。
    if (ok) ok = WriteInvalidFile(newData1) && OpenAndReadNamingTest(oldIndex, imageCount);
    DeleteFileA(newData1.c_str());

    // 首选分卷不存在时，Reader 应回退到另一种命名。
    if (ok) ok = MoveFileA(oldData1.c_str(), newData1.c_str()) != FALSE &&
                 OpenAndReadNamingTest(oldIndex, imageCount);

    CleanupNamingTestFiles(directory);
    printf(ok ? "Naming self-test PASS\n" : "Naming self-test FAIL\n");
    return ok;
}

static int CheckMetadataApis(IMAGEPACK_HANDLE handle, IMAGEPACK_U64 count)
{
    IMAGEPACK_API_PACK_INFO pack = { sizeof(pack) };
    int r = ImagePack_GetPackInfo(handle, &pack);
    if (r != IMAGEPACK_OK) return r;
    printf("PackInfo: count=%llu dataFiles=%u create=%llu\n",
           (unsigned long long)pack.imageCount, pack.dataFileCount, (unsigned long long)pack.createTimeValue);
    if (pack.imageCount != count) return IMAGEPACK_E_INTERNAL;
    if (count == 0) return IMAGEPACK_OK;

    IMAGEPACK_API_IMAGE_INFO first = { sizeof(first) };
    IMAGEPACK_API_IMAGE_INFO last = { sizeof(last) };
    if ((r = ImagePack_GetFirstImageInfo(handle, &first)) != IMAGEPACK_OK) return r;
    if ((r = ImagePack_GetLastImageInfo(handle, &last)) != IMAGEPACK_OK) return r;
    if (first.globalIndex != 0 || last.globalIndex != count - 1) return IMAGEPACK_E_INTERNAL;

    IMAGEPACK_U64 written = 0, total = 0;
    if ((r = ImagePack_GetImageList(handle, 0, count > 100 ? 100 : count, NULL, 0, &written, &total)) != IMAGEPACK_OK) return r;
    std::vector<IMAGEPACK_API_IMAGE_INFO> list((size_t)total);
    if ((r = ImagePack_GetImageList(handle, 0, count > 100 ? 100 : count,
                                     list.empty() ? NULL : &list[0], total, &written, &total)) != IMAGEPACK_OK) return r;
    if (written == 0) return IMAGEPACK_E_INTERNAL;

    IMAGEPACK_U64 matched = 0;
    if ((r = ImagePack_FindBySourceIndex(handle, first.sourceIndex, NULL, 0, &written, &matched)) != IMAGEPACK_OK) return r;
    if (matched == 0) return IMAGEPACK_E_INTERNAL;
    if ((r = ImagePack_FindByTimeValue(handle, first.timeValue, NULL, 0, &written, &matched)) != IMAGEPACK_OK) return r;
    if (matched == 0) return IMAGEPACK_E_INTERNAL;
    if ((r = ImagePack_FindByTimeRange(handle, first.timeValue, last.timeValue, NULL, 0, &written, &matched)) != IMAGEPACK_OK) return r;

    IMAGEPACK_API_IMAGE_INFO nearest = { sizeof(nearest) };
    IMAGEPACK_U64 diff = 0;
    if ((r = ImagePack_FindNearestByTimeValue(handle, first.timeValue, &nearest, &diff)) != IMAGEPACK_OK) return r;
    if (diff != 0) return IMAGEPACK_E_INTERNAL;
    return IMAGEPACK_OK;
}

int main(int argc, char** argv)
{
    if (argc == 2 && strcmp(argv[1], "--naming-self-test") == 0)
        return RunNamingSelfTest() ? 0 : 10;

    if (argc < 2)
    {
        printf("Usage: ImagePackRegressionTest <img_xxx.jph> [randomCount]\n");
        printf("       ImagePackRegressionTest --naming-self-test\n");
        return 2;
    }
    const int randomCount = argc > 2 ? atoi(argv[2]) : 1000;
    printf("ImagePack SDK %s\n", ImagePack_GetApiVersionString());

    IMAGEPACK_HANDLE handle = ImagePack_Create();
    if (!handle) return 3;
    int r = ImagePack_OpenReader(handle, argv[1]);
    if (r != IMAGEPACK_OK)
    {
        printf("FAIL OpenReader: %s\n", ErrorText(handle).c_str());
        ImagePack_Destroy(handle);
        return 4;
    }

    IMAGEPACK_U64 count = 0;
    if ((r = ImagePack_GetImageCount(handle, &count)) != IMAGEPACK_OK)
    {
        printf("FAIL GetImageCount: %s\n", ErrorText(handle).c_str());
        return 5;
    }
    printf("ImageCount=%llu\n", (unsigned long long)count);

    r = CheckMetadataApis(handle, count);
    if (r != IMAGEPACK_OK)
    {
        printf("FAIL metadata API checks: ret=%d %s\n", r, ErrorText(handle).c_str());
        return 6;
    }

    IMAGEPACK_API_VERIFY_REPORT verify = { sizeof(verify) };
    r = ImagePack_Verify(handle, IMAGEPACK_API_VERIFY_JPEG_DECODE, &verify, NULL, NULL);
    printf("VerifyDecode ret=%d checked=%llu/%llu failedIndex=%llu %s\n",
           r,
           (unsigned long long)verify.checkedCount,
           (unsigned long long)verify.snapshotImageCount,
           (unsigned long long)verify.failedGlobalIndex,
           r ? ErrorText(handle).c_str() : "OK");
    if (r != IMAGEPACK_OK) return 7;

    IMAGEPACK_U64 bytes = 0;
    std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
    for (IMAGEPACK_U64 i = 0; i < count; ++i)
    {
        if (!ReadOne(handle, i, bytes))
        {
            printf("FAIL sequential #%llu: %s\n", (unsigned long long)i, ErrorText(handle).c_str());
            return 8;
        }
    }
    std::chrono::steady_clock::time_point t1 = std::chrono::steady_clock::now();
    double seconds = std::chrono::duration<double>(t1 - t0).count();
    printf("Sequential: %.2f img/s, %.2f MB/s\n",
           seconds > 0 ? (double)count / seconds : 0.0,
           seconds > 0 ? ((double)bytes / 1024.0 / 1024.0) / seconds : 0.0);

    std::mt19937_64 rng(123456);
    bytes = 0;
    t0 = std::chrono::steady_clock::now();
    for (int k = 0; k < randomCount && count; ++k)
    {
        IMAGEPACK_U64 index = rng() % count;
        if (!ReadOne(handle, index, bytes))
        {
            printf("FAIL random #%llu: %s\n", (unsigned long long)index, ErrorText(handle).c_str());
            return 9;
        }
    }
    t1 = std::chrono::steady_clock::now();
    seconds = std::chrono::duration<double>(t1 - t0).count();
    printf("Random: %.2f img/s, %.2f MB/s\n",
           seconds > 0 ? (double)randomCount / seconds : 0.0,
           seconds > 0 ? ((double)bytes / 1024.0 / 1024.0) / seconds : 0.0);

    ImagePack_Close(handle);
    ImagePack_Destroy(handle);
    printf("PASS\n");
    return 0;
}
