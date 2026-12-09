#include "ImagePack.h"
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <algorithm>
#include <chrono>
#include <thread>
#if defined(_WIN32)
#include <windows.h>
#include <share.h>
#include <io.h>
#include <objbase.h>
#include <wincodec.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#include <turbojpeg.h>
#endif
#include <limits>

namespace
{
// 内部文件适配。Windows 保留共享打开语义，Linux 使用 UTF-8 路径和 POSIX 文件接口。
class hnImagePackFileTool
{
public:
    FILE* Open(const char* pPath, const char* pMode) const
    {
        // Writer 与 Reader 可同时打开同一个索引或分卷。
#if defined(_WIN32)
        return _fsopen(pPath, pMode, _SH_DENYNO);
#else
        return fopen(pPath, pMode);
#endif
    }

    int Seek(FILE* pFile, long long offset, int nOrigin) const
    {
        // 分卷偏移按 64 位处理，不经由可能只有 32 位的 long。
#if defined(_WIN32)
        return _fseeki64(pFile, offset, nOrigin);
#else
        static_assert(sizeof(off_t) >= sizeof(long long), "ImagePack requires 64-bit file offsets");
        return fseeko(pFile, static_cast<off_t>(offset), nOrigin);
#endif
    }

    long long Tell(FILE* pFile) const
    {
        // 保留运行库的负数错误返回，调用方不写入无效偏移。
#if defined(_WIN32)
        return _ftelli64(pFile);
#else
        return ftello(pFile);
#endif
    }

    bool Sync(FILE* pFile) const
    {
        // 先刷新 C 运行库缓冲，再请求操作系统落盘。
        if (pFile == NULL || fflush(pFile) != 0)
            return false;
#if defined(_WIN32)
        intptr_t handle = _get_osfhandle(_fileno(pFile));
        return handle == -1 || FlushFileBuffers(reinterpret_cast<HANDLE>(handle)) != FALSE;
#else
        int nResult;
        do
        {
            nResult = fsync(fileno(pFile));
        }
        while (nResult < 0 && errno == EINTR);
        return nResult == 0;
#endif
    }

    void GetPathState(const char* pPath, bool& bExists, bool& bDirectory) const
    {
        // 区分不存在和目录，供索引诊断、分卷回退及导出使用。
#if defined(_WIN32)
        DWORD attributes = GetFileAttributesA(pPath);
        bExists = attributes != INVALID_FILE_ATTRIBUTES;
        bDirectory = bExists && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
#else
        struct stat info;
        bExists = stat(pPath, &info) == 0;
        bDirectory = bExists && S_ISDIR(info.st_mode);
#endif
    }

    bool Exists(const char* pPath) const
    {
        // 查找分卷与导出重名检查只需确认路径是否存在。
        bool bExists, bDirectory;
        GetPathState(pPath, bExists, bDirectory);
        return bExists;
    }

    bool IsDirectory(const char* pPath) const
    {
        // 导出不创建目录，必须检查调用方传入的目标。
        bool bExists, bDirectory;
        GetPathState(pPath, bExists, bDirectory);
        return bDirectory;
    }

    void RemoveIncompleteExport(const char* pPath) const
    {
        // 只删除写失败的 JPEG，不使用可删除目录的 remove。
#if defined(_WIN32)
        DeleteFileA(pPath);
#else
        unlink(pPath);
#endif
    }
};

const hnImagePackFileTool packFiles = hnImagePackFileTool();
#if defined(_WIN32)
const char PACK_PATH_SEPARATOR = '\\';
const char PACK_PATH_SEPARATORS[] = "\\/";
#else
const char PACK_PATH_SEPARATOR = '/';
const char PACK_PATH_SEPARATORS[] = "/";
#endif
}

#pragma pack(push, 1)
struct PACK_IDX_FILE_HEADER { char magic[8]; IMAGE_PACK_U32 version; IMAGE_PACK_U32 headerSize; IMAGE_PACK_U32 recordSize; IMAGE_PACK_U32 datFileCount; IMAGE_PACK_U64 recordCount; IMAGE_PACK_U64 createTimeValue; IMAGE_PACK_U64 reserved[4]; };
struct PACK_IDX_RECORD { IMAGE_PACK_U64 sourceIndex; IMAGE_PACK_U64 timeValue; IMAGE_PACK_U32 datNo; IMAGE_PACK_U64 datOffset; IMAGE_PACK_U32 jpgSize; IMAGE_PACK_U32 reserved; };
struct PACK_DAT_FRAME_HEADER { IMAGE_PACK_U32 magic; IMAGE_PACK_U32 headerSize; IMAGE_PACK_U64 sourceIndex; IMAGE_PACK_U64 timeValue; IMAGE_PACK_U32 jpgSize; IMAGE_PACK_U32 reserved; };
#pragma pack(pop)
static const IMAGE_PACK_U32 PACK_DAT_MAGIC = 0x3147504A;
static const IMAGE_PACK_U32 PACK_MAX_JPEG_SIZE = 512U * 1024U * 1024U;
static_assert(sizeof(PACK_IDX_FILE_HEADER) == 72, "bad index header");
static_assert(sizeof(PACK_IDX_RECORD) == 36, "bad index record");
static_assert(sizeof(PACK_DAT_FRAME_HEADER) == 32, "bad data header");
enum IMAGE_PACK_MODE { IMAGE_PACK_MODE_NONE, IMAGE_PACK_MODE_WRITE, IMAGE_PACK_MODE_READ };
struct IMAGE_PACK_IMPL
{
    IMAGE_PACK_IMPL() : indexFile(NULL), dataFile(NULL), mode(IMAGE_PACK_MODE_NONE), currentDataNo(0), currentDataFrames(0), dataFileCount(0), totalFrames(0), committedFrames(0), pendingFrames(0), opened(false), failed(false), legacyFileNames(false), createTimeValue(0) {}
    FILE* indexFile; FILE* dataFile; IMAGE_PACK_MODE mode; std::string outputDirectory; std::string fileTimeTag; std::string indexPath;
    unsigned int currentDataNo; unsigned int currentDataFrames; unsigned int dataFileCount; IMAGE_PACK_U64 totalFrames; IMAGE_PACK_U64 committedFrames; unsigned int pendingFrames; bool opened; bool failed; bool legacyFileNames; IMAGE_PACK_U64 createTimeValue; std::vector<IMAGE_PACK_IMAGE_INFO> records;
};
static std::string ErrorText(const char* action, const std::string& path)
{
    // 同时报告出错动作、路径和运行库错误码。
    char b[640] = {0}; snprintf(b, sizeof(b), "%s失败，文件=%s，errno=%d", action, path.c_str(), errno); return b;
}
static std::string MakeDataPath(const std::string& dir, const std::string& tag, unsigned int no, bool legacyFileNames)
{
    // 新旧命名只更换平台目录分隔符，不改变分卷文件名。
    char b[96] = {0};
    if (legacyFileNames)
        snprintf(b, sizeof(b), "%c%04u-img-%s.jpd", PACK_PATH_SEPARATOR, no, tag.c_str());
    else
        snprintf(b, sizeof(b), "%cimg_%s_%04u.jpd", PACK_PATH_SEPARATOR, tag.c_str(), no);
    return dir + b;
}
static bool PublishHeader(FILE* file, unsigned int datCount, IMAGE_PACK_U64 count, IMAGE_PACK_U64 time, std::string& error)
{
    // 写回已提交数量后恢复到记录尾，供后续 Append 使用。
    PACK_IDX_FILE_HEADER h; memset(&h, 0, sizeof(h)); memcpy(h.magic, "IOVIDX2", 7); h.version=2; h.headerSize=sizeof(h); h.recordSize=sizeof(PACK_IDX_RECORD); h.datFileCount=datCount; h.recordCount=count; h.createTimeValue=time;
    long long end = packFiles.Tell(file);
    const long long restorePosition = end < (long long)sizeof(h) ? (long long)sizeof(h) : end;
    if (end < 0 || packFiles.Seek(file, 0, SEEK_SET) != 0 || fwrite(&h, 1, sizeof(h), file) != sizeof(h) || !packFiles.Sync(file) || packFiles.Seek(file, restorePosition, SEEK_SET) != 0) { error=ErrorText("发布索引文件头", ""); return false; }
    return true;
}
static bool IsHeaderValid(const PACK_IDX_FILE_HEADER& h) { return memcmp(h.magic,"IOVIDX2",7)==0 && h.version==2 && h.headerSize==sizeof(h) && h.recordSize==sizeof(PACK_IDX_RECORD); }
static bool IsJpegMarkerValid(const std::vector<unsigned char>& data)
{
    return data.size() >= 4 && data[0] == 0xFF && data[1] == 0xD8 &&
           data[data.size() - 2] == 0xFF && data[data.size() - 1] == 0xD9;
}

// 使用 Windows Imaging Component 真正解码 JPEG。GetSize 只解析头部，不足以证明像素可解码，
// 因此这里统一转换到 32bpp BGRA 并 CopyPixels，确保压缩数据完整可解码。
namespace
{
// Level 2 始终进行像素解码；两端使用各自平台提供的解码器。
class hnImagePackJpegTool
{
public:
    bool Decode(const std::vector<unsigned char>& data, std::string& error) const;
};

bool hnImagePackJpegTool::Decode(const std::vector<unsigned char>& data, std::string& error) const
{
#if defined(_WIN32)
    if (data.empty() || data.size() > (size_t)MAXDWORD) { error = "JPEG 数据大小不适合 WIC 解码"; return false; }
    HRESULT initHr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    const bool needUninit = SUCCEEDED(initHr);
    if (FAILED(initHr) && initHr != RPC_E_CHANGED_MODE) { error = "初始化 COM 失败"; return false; }

    IWICImagingFactory* factory = NULL;
    IWICStream* stream = NULL;
    IWICBitmapDecoder* decoder = NULL;
    IWICBitmapFrameDecode* frame = NULL;
    IWICFormatConverter* converter = NULL;
    bool ok = false;

    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(&factory));
    if (SUCCEEDED(hr)) hr = factory->CreateStream(&stream);
    if (SUCCEEDED(hr)) hr = stream->InitializeFromMemory((BYTE*)&data[0], (DWORD)data.size());
    if (SUCCEEDED(hr)) hr = factory->CreateDecoderFromStream(stream, NULL, WICDecodeMetadataCacheOnLoad, &decoder);
    if (SUCCEEDED(hr)) hr = decoder->GetFrame(0, &frame);

    UINT width = 0, height = 0;
    if (SUCCEEDED(hr)) hr = frame->GetSize(&width, &height);
    if (SUCCEEDED(hr) && (width == 0 || height == 0 || width > 100000 || height > 100000)) hr = E_FAIL;
    if (SUCCEEDED(hr)) hr = factory->CreateFormatConverter(&converter);
    if (SUCCEEDED(hr)) hr = converter->Initialize(frame, GUID_WICPixelFormat32bppBGRA,
                                                   WICBitmapDitherTypeNone, NULL, 0.0,
                                                   WICBitmapPaletteTypeCustom);
    if (SUCCEEDED(hr))
    {
        const IMAGE_PACK_U64 stride64 = (IMAGE_PACK_U64)width * 4ULL;
        const IMAGE_PACK_U64 bytes64 = stride64 * (IMAGE_PACK_U64)height;
        if (stride64 > MAXDWORD || bytes64 > MAXDWORD || bytes64 == 0) hr = E_OUTOFMEMORY;
        else
        {
            std::vector<unsigned char> pixels;
            try { pixels.resize((size_t)bytes64); } catch (...) { hr = E_OUTOFMEMORY; }
            if (SUCCEEDED(hr)) hr = converter->CopyPixels(NULL, (UINT)stride64, (UINT)bytes64, &pixels[0]);
        }
    }
    ok = SUCCEEDED(hr);
    if (!ok) { char b[96] = {0}; snprintf(b, sizeof(b), "JPEG WIC 解码失败，HRESULT=0x%08X", (unsigned int)hr); error = b; }

    if (converter) converter->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    if (stream) stream->Release();
    if (factory) factory->Release();
    if (needUninit) CoUninitialize();
    return ok;
#else
    // 使用 TurboJPEG 读取尺寸并完整解码，避免把仅通过 Marker 检查的图片判为正常。
    if (data.empty())
    {
        error = "JPEG payload is empty";
        return false;
    }
    tjhandle decoder = tjInitDecompress();
    if (decoder == NULL)
    {
        error = "Cannot initialize TurboJPEG decoder";
        return false;
    }

    int nWidth = 0, nHeight = 0, nSubsampling = 0, nColorSpace = 0;
    int nResult = tjDecompressHeader3(decoder, &data[0], static_cast<unsigned long>(data.size()),
        &nWidth, &nHeight, &nSubsampling, &nColorSpace);

    // 与 Windows 解码路径使用相同的单边及最大解码字节数上限。
    if (nResult == 0 && nWidth > 0 && nHeight > 0 && nWidth <= 100000 && nHeight <= 100000 &&
        static_cast<IMAGE_PACK_U64>(nWidth) * nHeight * 4ULL <= 0xFFFFFFFFULL)
    {
        try
        {
            std::vector<unsigned char> vecPixels(static_cast<size_t>(nWidth) * nHeight * 4);
            nResult = tjDecompress2(decoder, &data[0], static_cast<unsigned long>(data.size()),
                &vecPixels[0], nWidth, 0, nHeight, TJPF_BGRA, TJFLAG_FASTDCT);
            if (nResult != 0)
                error = std::string("TurboJPEG decode failed: ") + tjGetErrorStr();
        }
        catch (...)
        {
            nResult = -1;
            error = "Cannot allocate JPEG pixel buffer";
        }
    }
    else
    {
        if (nResult == 0)
            error = "JPEG dimensions exceed the decode limit";
        else
            error = std::string("TurboJPEG header decode failed: ") + tjGetErrorStr();
        nResult = -1;
    }

    // 头解析失败、像素分配失败或解码失败均释放解码器。
    tjDestroy(decoder);
    return nResult == 0;
#endif
}

}

CImagePack::CImagePack() : m_impl(new IMAGE_PACK_IMPL()) {}
CImagePack::~CImagePack() { std::string ignored; CloseImagePack(ignored); delete m_impl; m_impl=NULL; }
bool CImagePack::OpenImagePack(const std::string& dir,const std::string& tag,IMAGE_PACK_U64 time,std::string& error)
{
    error.clear(); if(m_impl->opened||dir.empty()||tag.empty()){error=m_impl->opened?"pack 已经打开，请先 CloseImagePack":"outputDirectory 和 fileTimeTag 不能为空";return false;}
    m_impl->outputDirectory=dir;m_impl->fileTimeTag=tag;m_impl->legacyFileNames=false;m_impl->createTimeValue=time;m_impl->indexPath=dir+PACK_PATH_SEPARATOR+"img_"+tag+".jph";
    m_impl->indexFile=packFiles.Open(m_impl->indexPath.c_str(),"wb+");if(m_impl->indexFile==NULL){error=ErrorText("创建索引文件",m_impl->indexPath);return false;}
    if(!PublishHeader(m_impl->indexFile,0,0,time,error)){fclose(m_impl->indexFile);m_impl->indexFile=NULL;return false;}
    // 每次打开新包时丢弃上一会话的分卷、计数和错误状态。
    m_impl->currentDataNo = 0;
    m_impl->currentDataFrames = 0;
    m_impl->dataFileCount = 0;
    m_impl->totalFrames = 0;
    m_impl->committedFrames = 0;
    m_impl->pendingFrames = 0;
    m_impl->failed = false;
    m_impl->mode = IMAGE_PACK_MODE_WRITE;
    m_impl->opened = true;
    return true;
}
bool CImagePack::OpenForRead(const std::string& path,std::string& error)
{
    error.clear();if(m_impl->opened||path.empty()){error=m_impl->opened?"pack 已经打开，请先 CloseImagePack":"indexPath 不能为空";return false;}size_t slash=path.find_last_of(PACK_PATH_SEPARATORS);std::string file=slash==std::string::npos?path:path.substr(slash+1);
    const bool newFileNames=file.size()>=9&&file.substr(0,4)=="img_"&&file.substr(file.size()-4)==".jph";
    const bool legacyFileNames=file.size()>=9&&file.substr(0,4)=="img-"&&file.substr(file.size()-4)==".jph";
    if(!newFileNames&&!legacyFileNames){error="索引文件名必须为 img_时间标签.jph（兼容旧格式 img-时间标签.jph）";return false;}m_impl->indexPath=path;m_impl->outputDirectory=slash==std::string::npos?".":path.substr(0,slash);m_impl->fileTimeTag=file.substr(4,file.size()-8);m_impl->legacyFileNames=legacyFileNames;m_impl->mode=IMAGE_PACK_MODE_READ;m_impl->opened=true;bool reset=false;if(!LoadCommittedRecords(reset,error)){m_impl->opened=false;m_impl->mode=IMAGE_PACK_MODE_NONE;return false;}return true;
}
bool CImagePack::EnsureReadMode(std::string& error) const { if(!m_impl->opened||m_impl->mode!=IMAGE_PACK_MODE_READ){error="pack 未按读取模式打开";return false;}return true; }
bool CImagePack::LoadCommittedRecords(bool& reset,std::string& error)
{
    reset=false;FILE* f=packFiles.Open(m_impl->indexPath.c_str(),"rb");if(f==NULL){error=ErrorText("打开索引文件",m_impl->indexPath);return false;}PACK_IDX_FILE_HEADER h;
    if(fread(&h,1,sizeof(h),f)!=sizeof(h)||!IsHeaderValid(h)){fclose(f);error="索引文件头不完整或格式不受支持";return false;}packFiles.Seek(f,0,SEEK_END);long long length=packFiles.Tell(f);
    if(length<(long long)sizeof(h)||(IMAGE_PACK_U64)h.recordCount>((IMAGE_PACK_U64)length-sizeof(h))/sizeof(PACK_IDX_RECORD)||h.recordCount>(IMAGE_PACK_U64)(size_t)-1){fclose(f);error="索引文件未包含全部已提交记录或记录数异常";return false;}if(packFiles.Seek(f,sizeof(h),SEEK_SET)!=0){fclose(f);error="定位索引记录失败";return false;}std::vector<IMAGE_PACK_IMAGE_INFO> all;try{all.reserve((size_t)h.recordCount);}catch(...){fclose(f);error="索引记录数量过大，无法分配内存";return false;}
    for(IMAGE_PACK_U64 i=0;i<h.recordCount;++i){PACK_IDX_RECORD r;if(fread(&r,1,sizeof(r),f)!=sizeof(r)||r.datNo==0||r.datNo>h.datFileCount||r.jpgSize==0||r.jpgSize>PACK_MAX_JPEG_SIZE){fclose(f);error="索引记录无效或不完整";return false;}IMAGE_PACK_IMAGE_INFO x;x.globalIndex=i;x.sourceIndex=r.sourceIndex;x.timeValue=r.timeValue;x.dataFileNumber=r.datNo;x.dataOffset=r.datOffset;x.jpegSize=r.jpgSize;all.push_back(x);}fclose(f);reset=!m_impl->records.empty()&&(h.recordCount<m_impl->records.size()||h.createTimeValue!=m_impl->createTimeValue);if(!reset){const size_t count=(std::min)(m_impl->records.size(),all.size());for(size_t i=0;i<count;++i){const IMAGE_PACK_IMAGE_INFO& oldInfo=m_impl->records[i];const IMAGE_PACK_IMAGE_INFO& newInfo=all[i];if(oldInfo.sourceIndex!=newInfo.sourceIndex||oldInfo.timeValue!=newInfo.timeValue||oldInfo.dataFileNumber!=newInfo.dataFileNumber||oldInfo.dataOffset!=newInfo.dataOffset||oldInfo.jpegSize!=newInfo.jpegSize){reset=true;break;}}}m_impl->records.swap(all);m_impl->createTimeValue=h.createTimeValue;m_impl->dataFileCount=h.datFileCount;m_impl->committedFrames=h.recordCount;return true;
}
bool CImagePack::Refresh(bool& reset,std::string& error)
{
    // Writer 更新索引头时允许短暂重试。
    error.clear();if(!EnsureReadMode(error))return false;for(unsigned int attempt=0;attempt<3;++attempt){if(LoadCommittedRecords(reset,error))return true;std::this_thread::sleep_for(std::chrono::milliseconds(5));}return false;
}
bool CImagePack::Append(IMAGE_PACK_U64 source,IMAGE_PACK_U64 time,const unsigned char* jpeg,IMAGE_PACK_U32 size,std::string& error)
{
    // 分卷按帧数切换，索引保存完整的分卷偏移。
    error.clear();if(!m_impl->opened||m_impl->mode!=IMAGE_PACK_MODE_WRITE||m_impl->failed){error="pack 未处于可写状态";return false;}if(jpeg==NULL||size==0){error="JPEG 数据为空";return false;}
    if(size>PACK_MAX_JPEG_SIZE){error="JPEG 数据超过允许上限";return false;}if(m_impl->dataFile==NULL||m_impl->currentDataFrames>=IMAGE_PACK_FRAME_COUNT){if(m_impl->dataFile!=NULL&&fclose(m_impl->dataFile)!=0){m_impl->failed=true;error="关闭旧数据分卷失败";return false;}m_impl->dataFile=NULL;unsigned int no=m_impl->dataFileCount+1;std::string path=MakeDataPath(m_impl->outputDirectory,m_impl->fileTimeTag,no,false);m_impl->dataFile=packFiles.Open(path.c_str(),"wb");if(m_impl->dataFile==NULL){m_impl->failed=true;error=ErrorText("创建数据分卷",path);return false;}m_impl->currentDataNo=no;m_impl->currentDataFrames=0;m_impl->dataFileCount=no;}
    long long offset=packFiles.Tell(m_impl->dataFile);PACK_DAT_FRAME_HEADER dh;dh.magic=PACK_DAT_MAGIC;dh.headerSize=sizeof(dh);dh.sourceIndex=source;dh.timeValue=time;dh.jpgSize=size;dh.reserved=0;
    if(offset<0||fwrite(&dh,1,sizeof(dh),m_impl->dataFile)!=sizeof(dh)||fwrite(jpeg,1,size,m_impl->dataFile)!=size){m_impl->failed=true;error="写入 JPEG 数据分卷失败";return false;}PACK_IDX_RECORD ir;ir.sourceIndex=source;ir.timeValue=time;ir.datNo=m_impl->currentDataNo;ir.datOffset=(IMAGE_PACK_U64)offset;ir.jpgSize=size;ir.reserved=0;
    if(fwrite(&ir,1,sizeof(ir),m_impl->indexFile)!=sizeof(ir)){m_impl->failed=true;error="写入索引记录失败";return false;}++m_impl->currentDataFrames;++m_impl->totalFrames;++m_impl->pendingFrames;if(m_impl->pendingFrames<20)return true;if(!FlushInternal(error)){m_impl->failed=true;return false;}return true;
}
bool CImagePack::FlushInternal(std::string& error)
{
    // 先刷新数据和索引记录，再发布 Reader 可见的索引头。
    if(m_impl->dataFile!=NULL&&!packFiles.Sync(m_impl->dataFile)){error="刷新数据分卷失败";return false;}if(!packFiles.Sync(m_impl->indexFile)){error="刷新索引记录失败";return false;}if(!PublishHeader(m_impl->indexFile,m_impl->dataFileCount,m_impl->totalFrames,m_impl->createTimeValue,error))return false;m_impl->committedFrames=m_impl->totalFrames;m_impl->pendingFrames=0;return true;
}
bool CImagePack::Flush(std::string& error){error.clear();if(!m_impl->opened||m_impl->mode!=IMAGE_PACK_MODE_WRITE){error="pack 未按写入模式打开";return false;}return FlushInternal(error);}
bool CImagePack::CloseImagePack(std::string& error){error.clear();if(!m_impl->opened)return true;bool ok=!m_impl->failed;if(m_impl->mode==IMAGE_PACK_MODE_WRITE&&!m_impl->failed&&!FlushInternal(error))ok=false;if(m_impl->failed&&error.empty())error="pack 处于失败状态，未发布的图像已丢弃";if(m_impl->dataFile!=NULL){if(fclose(m_impl->dataFile)!=0&&error.empty())error="关闭数据分卷失败";m_impl->dataFile=NULL;}if(m_impl->indexFile!=NULL){if(fclose(m_impl->indexFile)!=0&&error.empty())error="关闭索引文件失败";m_impl->indexFile=NULL;}m_impl->opened=false;m_impl->mode=IMAGE_PACK_MODE_NONE;m_impl->records.clear();return ok;}
bool CImagePack::GetPackInfo(IMAGE_PACK_INFO& out,std::string& error)const{error.clear();if(!EnsureReadMode(error))return false;out.createTimeValue=m_impl->createTimeValue;out.imageCount=m_impl->records.size();out.dataFileCount=m_impl->dataFileCount;out.indexPath=m_impl->indexPath;return true;}
IMAGE_PACK_U64 CImagePack::GetImageCount()const{return m_impl->mode==IMAGE_PACK_MODE_READ?(IMAGE_PACK_U64)m_impl->records.size():m_impl->committedFrames;}
IMAGE_PACK_OPEN_MODE CImagePack::GetOpenMode()const{if(!m_impl->opened)return IMAGE_PACK_OPEN_NONE;return m_impl->mode==IMAGE_PACK_MODE_WRITE?IMAGE_PACK_OPEN_WRITE:(m_impl->mode==IMAGE_PACK_MODE_READ?IMAGE_PACK_OPEN_READ:IMAGE_PACK_OPEN_NONE);}
bool CImagePack::IsOpen()const{return m_impl->opened;}
bool CImagePack::GetImageInfo(IMAGE_PACK_U64 index,IMAGE_PACK_IMAGE_INFO& out,std::string& error)const{error.clear();if(!EnsureReadMode(error))return false;if(index>=m_impl->records.size()){error="图像序号超出当前已提交范围";return false;}out=m_impl->records[(size_t)index];return true;}
bool CImagePack::GetFirstImageInfo(IMAGE_PACK_IMAGE_INFO& out,std::string& error)const{if(GetImageCount()==0){error="当前包中没有已提交图像";return false;}return GetImageInfo(0,out,error);}
bool CImagePack::GetLastImageInfo(IMAGE_PACK_IMAGE_INFO& out,std::string& error)const{IMAGE_PACK_U64 n=GetImageCount();if(n==0){error="当前包中没有已提交图像";return false;}return GetImageInfo(n-1,out,error);}
bool CImagePack::GetImageList(IMAGE_PACK_U64 begin,IMAGE_PACK_U64 maximum,std::vector<IMAGE_PACK_IMAGE_INFO>& out,std::string& error)const{out.clear();error.clear();if(!EnsureReadMode(error))return false;if(begin>=m_impl->records.size()||maximum==0)return true;IMAGE_PACK_U64 available=m_impl->records.size()-begin;IMAGE_PACK_U64 n=(std::min)(maximum,available);out.insert(out.end(),m_impl->records.begin()+(size_t)begin,m_impl->records.begin()+(size_t)(begin+n));return true;}
bool CImagePack::GetAllImageList(std::vector<IMAGE_PACK_IMAGE_INFO>& out,std::string& error)const{return GetImageList(0,m_impl->records.size(),out,error);}
bool CImagePack::FindBySourceIndex(IMAGE_PACK_U64 key,std::vector<IMAGE_PACK_IMAGE_INFO>& out,std::string& error)const{out.clear();error.clear();if(!EnsureReadMode(error))return false;for(size_t i=0;i<m_impl->records.size();++i)if(m_impl->records[i].sourceIndex==key)out.push_back(m_impl->records[i]);return true;}
bool CImagePack::FindByTimeValue(IMAGE_PACK_U64 key,std::vector<IMAGE_PACK_IMAGE_INFO>& out,std::string& error)const{out.clear();error.clear();if(!EnsureReadMode(error))return false;for(size_t i=0;i<m_impl->records.size();++i)if(m_impl->records[i].timeValue==key)out.push_back(m_impl->records[i]);return true;}
bool CImagePack::FindByTimeRange(IMAGE_PACK_U64 a,IMAGE_PACK_U64 b,std::vector<IMAGE_PACK_IMAGE_INFO>& out,std::string& error)const{out.clear();error.clear();if(!EnsureReadMode(error))return false;if(a>b){error="时间范围无效";return false;}for(size_t i=0;i<m_impl->records.size();++i)if(m_impl->records[i].timeValue>=a&&m_impl->records[i].timeValue<=b)out.push_back(m_impl->records[i]);return true;}
bool CImagePack::ReadJpegByInfo(const IMAGE_PACK_IMAGE_INFO& x,std::vector<unsigned char>& out,std::string& error)const
{
    // 使用索引的 64 位偏移访问分卷，并核对帧头与数据范围。
    out.clear();if(x.jpegSize==0||x.jpegSize>PACK_MAX_JPEG_SIZE){error="JPEG 大小超过允许范围";return false;}std::string path=MakeDataPath(m_impl->outputDirectory,m_impl->fileTimeTag,x.dataFileNumber,m_impl->legacyFileNames);if(!packFiles.Exists(path.c_str())){const std::string fallbackPath=MakeDataPath(m_impl->outputDirectory,m_impl->fileTimeTag,x.dataFileNumber,!m_impl->legacyFileNames);if(packFiles.Exists(fallbackPath.c_str()))path=fallbackPath;}FILE* f=packFiles.Open(path.c_str(),"rb");if(f==NULL){error=ErrorText("打开数据分卷",path);return false;}packFiles.Seek(f,0,SEEK_END);long long length=packFiles.Tell(f);
    if(length<0||x.dataOffset>(IMAGE_PACK_U64)length||(IMAGE_PACK_U64)length-x.dataOffset<sizeof(PACK_DAT_FRAME_HEADER)||(IMAGE_PACK_U64)length-x.dataOffset-sizeof(PACK_DAT_FRAME_HEADER)<x.jpegSize||packFiles.Seek(f,(long long)x.dataOffset,SEEK_SET)!=0){fclose(f);error="数据分卷偏移或大小无效";return false;}PACK_DAT_FRAME_HEADER dh;if(fread(&dh,1,sizeof(dh),f)!=sizeof(dh)||dh.magic!=PACK_DAT_MAGIC||dh.headerSize!=sizeof(dh)||dh.sourceIndex!=x.sourceIndex||dh.timeValue!=x.timeValue||dh.jpgSize!=x.jpegSize){fclose(f);error="数据帧头与索引记录不一致";return false;}out.resize(x.jpegSize);if(fread(&out[0],1,x.jpegSize,f)!=x.jpegSize){out.clear();fclose(f);error="JPEG 数据已截断";return false;}fclose(f);return true;
}
bool CImagePack::GetJpegSize(IMAGE_PACK_U64 index,IMAGE_PACK_U32& outSize,std::string& error)const{IMAGE_PACK_IMAGE_INFO x;if(!GetImageInfo(index,x,error))return false;outSize=x.jpegSize;return true;}
bool CImagePack::ReadJpeg(IMAGE_PACK_U64 index,std::vector<unsigned char>& out,std::string& error)const{IMAGE_PACK_IMAGE_INFO x;if(!GetImageInfo(index,x,error))return false;return ReadJpegByInfo(x,out,error);}
bool CImagePack::Verify(IMAGE_PACK_VERIFY_LEVEL level,IMAGE_PACK_VERIFY_RESULT& result,IMAGE_PACK_VERIFY_PROGRESS_CALLBACK callback,void* user,std::string& error)const
{
    error.clear(); result=IMAGE_PACK_VERIFY_RESULT(); result.verifyLevel=level;
    if(!EnsureReadMode(error))return false;
    if(level<IMAGE_PACK_VERIFY_STRUCTURE||level>IMAGE_PACK_VERIFY_JPEG_DECODE){error="Verify 校验级别无效";return false;}
    result.snapshotImageCount=m_impl->records.size();
    for(size_t i=0;i<m_impl->records.size();++i)
    {
        if(callback!=NULL&&!callback((IMAGE_PACK_U64)i,(IMAGE_PACK_U64)m_impl->records.size(),user)){result.cancelled=true;return true;}
        std::vector<unsigned char> data;
        if(!ReadJpegByInfo(m_impl->records[i],data,error)){result.failedGlobalIndex=m_impl->records[i].globalIndex;return false;}
        if(level>=IMAGE_PACK_VERIFY_JPEG_MARKER&&!IsJpegMarkerValid(data)){result.failedGlobalIndex=m_impl->records[i].globalIndex;error="JPEG SOI/EOI 起止标记无效";return false;}
        if(level>=IMAGE_PACK_VERIFY_JPEG_DECODE&&!hnImagePackJpegTool().Decode(data,error)){result.failedGlobalIndex=m_impl->records[i].globalIndex;return false;}
        result.checkedCount=(IMAGE_PACK_U64)i+1;
        if(callback!=NULL&&!callback(result.checkedCount,(IMAGE_PACK_U64)m_impl->records.size(),user)){result.cancelled=true;return true;}
    }
    return true;
}
bool CImagePack::Verify(bool deep,std::string& error)const{IMAGE_PACK_VERIFY_RESULT result;return Verify(deep?IMAGE_PACK_VERIFY_JPEG_MARKER:IMAGE_PACK_VERIFY_STRUCTURE,result,NULL,NULL,error);}
bool CImagePack::ExportImages(const IMAGE_PACK_EXPORT_REQUEST& request,IMAGE_PACK_EXPORT_RESULT& result,IMAGE_PACK_EXPORT_PROGRESS_CALLBACK callback,void* user,std::string& error)const
{
    // 先检查目标目录，再按请求范围读取并写出独立 JPEG。
    error.clear();result.snapshotImageCount=0;result.requestedCount=0;result.exportedCount=0;result.cancelled=false;result.failures.clear();if(!EnsureReadMode(error))return false;if(request.outputDirectory.empty()||!packFiles.IsDirectory(request.outputDirectory.c_str())){error="导出目标目录不存在";return false;}std::vector<IMAGE_PACK_IMAGE_INFO> items;for(size_t i=0;i<m_impl->records.size();++i){const IMAGE_PACK_IMAGE_INFO& x=m_impl->records[i];bool take=request.scope==IMAGE_PACK_EXPORT_ALL;if(request.scope==IMAGE_PACK_EXPORT_GLOBAL_INDEX_RANGE)take=x.globalIndex>=request.beginGlobalIndex&&x.globalIndex<=request.endGlobalIndex;else if(request.scope==IMAGE_PACK_EXPORT_TIME_RANGE)take=x.timeValue>=request.beginTimeValue&&x.timeValue<=request.endTimeValue;else if(request.scope==IMAGE_PACK_EXPORT_SOURCE_INDEX_LIST)take=std::find(request.sourceIndexes.begin(),request.sourceIndexes.end(),x.sourceIndex)!=request.sourceIndexes.end();if(take)items.push_back(x);}result.snapshotImageCount=m_impl->records.size();result.requestedCount=items.size();
    for(size_t i=0;i<items.size();++i){if(callback!=NULL&&!callback(i,items.size(),user)){result.cancelled=true;break;}std::vector<unsigned char> jpeg;std::string one;if(!ReadJpegByInfo(items[i],jpeg,one)){IMAGE_PACK_EXPORT_FAILURE fail;fail.globalIndex=items[i].globalIndex;fail.errorMessage=one;result.failures.push_back(fail);continue;}char name[192];snprintf(name,sizeof(name),"%c%llu_%llu_%llu.jpg",PACK_PATH_SEPARATOR,(unsigned long long)items[i].globalIndex,(unsigned long long)items[i].sourceIndex,(unsigned long long)items[i].timeValue);std::string path=request.outputDirectory+name;if(packFiles.Exists(path.c_str())){IMAGE_PACK_EXPORT_FAILURE fail;fail.globalIndex=items[i].globalIndex;fail.errorMessage="导出目标文件已存在，拒绝覆盖";result.failures.push_back(fail);continue;}FILE* o=packFiles.Open(path.c_str(),"wb");bool ok=o!=NULL&&fwrite(&jpeg[0],1,jpeg.size(),o)==jpeg.size();if(o!=NULL&&fclose(o)!=0)ok=false;if(!ok){packFiles.RemoveIncompleteExport(path.c_str());IMAGE_PACK_EXPORT_FAILURE fail;fail.globalIndex=items[i].globalIndex;fail.errorMessage=ErrorText("导出 JPEG",path);result.failures.push_back(fail);continue;}++result.exportedCount;if(callback!=NULL&&!callback(i+1,items.size(),user)){result.cancelled=true;break;}}return true;
}
