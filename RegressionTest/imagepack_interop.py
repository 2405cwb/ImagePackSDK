"""Run 'write' with one platform's SDK and 'read' with the other."""

import argparse
import ctypes as c
from pathlib import Path


class ImageInfo(c.Structure):
    _fields_ = [
        ("structSize", c.c_uint32), ("globalIndex", c.c_uint64),
        ("sourceIndex", c.c_uint64), ("timeValue", c.c_uint64),
        ("dataFileNumber", c.c_uint32), ("dataOffset", c.c_uint64),
        ("jpegSize", c.c_uint32),
    ]


class VerifyReport(c.Structure):
    _fields_ = [
        ("structSize", c.c_uint32), ("verifyLevel", c.c_int32),
        ("snapshotImageCount", c.c_uint64), ("checkedCount", c.c_uint64),
        ("failedGlobalIndex", c.c_uint64), ("cancelled", c.c_int32),
    ]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=["write", "read"])
    parser.add_argument("library", type=Path)
    parser.add_argument("pack_dir", type=Path)
    parser.add_argument("jpeg", type=Path)
    args = parser.parse_args()
    sdk = c.CDLL(str(args.library.resolve()))
    handle, u32, u64, text = c.c_void_p, c.c_uint32, c.c_uint64, c.c_char_p

    def bind(name, result, *params):
        fn = getattr(sdk, "ImagePack_" + name)
        fn.argtypes, fn.restype = params, result
        return fn

    create = bind("Create", handle)
    destroy = bind("Destroy", None, handle)
    last_error = bind("GetLastError", c.c_int, handle, handle, u32, c.POINTER(u32))
    opened = bind("OpenWriter", c.c_int, handle, text, text, u64)
    append = bind("Append", c.c_int, handle, u64, u64, text, u32)
    flush = bind("Flush", c.c_int, handle)
    close = bind("Close", c.c_int, handle)
    open_reader = bind("OpenReader", c.c_int, handle, text)
    refresh = bind("Refresh", c.c_int, handle, c.POINTER(c.c_int32))
    count = bind("GetImageCount", c.c_int, handle, c.POINTER(u64))
    info = bind("GetImageInfo", c.c_int, handle, u64, c.POINTER(ImageInfo))
    read = bind("ReadJpeg", c.c_int, handle, u64, handle, u32, c.POINTER(u32))
    verify = bind("Verify", c.c_int, handle, c.c_int, c.POINTER(VerifyReport), handle, handle)

    def call(fn, instance, *values):
        result = fn(instance, *values)
        if result != 0:
            size = u32()
            last_error(instance, None, 0, c.byref(size))
            message = c.create_string_buffer(size.value or 1)
            last_error(instance, message, len(message), None)
            raise RuntimeError(f"{fn.__name__}: {result} {message.value.decode('utf8', 'replace')}")

    def check_count(instance, expected):
        size = u64()
        call(count, instance, c.byref(size))
        assert size.value == expected, (size.value, expected)

    directory = args.pack_dir.resolve()
    jpeg = args.jpeg.read_bytes()
    directory_utf8 = str(directory).encode("utf8")
    instance = create()
    assert instance
    try:
        if args.action == "write":
            directory.mkdir()
            call(opened, instance, directory_utf8, b"interop", 123)
            reader = create()
            assert reader
            try:
                call(open_reader, reader, str(directory / "img_interop.jph").encode("utf8"))
                call(append, instance, 100, 200, jpeg, len(jpeg))
                call(refresh, reader, c.byref(c.c_int32()))
                check_count(reader, 0)
                call(flush, instance)
                call(refresh, reader, c.byref(c.c_int32()))
                check_count(reader, 1)
                call(close, reader)
            finally:
                destroy(reader)
            for index in range(1, 10001):
                call(append, instance, 100 + index, 200 + index, jpeg, len(jpeg))
            call(close, instance)
            call(opened, instance, directory_utf8, b"reuse", 456)
            call(append, instance, 100, 200, jpeg, len(jpeg))
            call(close, instance)
        else:
            for name, expected in [("interop", 10001), ("reuse", 1)]:
                call(open_reader, instance, str(directory / f"img_{name}.jph").encode("utf8"))
                check_count(instance, expected)
                indices = (0, 9999, 10000) if expected > 1 else (0,)
                for index in indices:
                    image = ImageInfo(c.sizeof(ImageInfo))
                    call(info, instance, index, c.byref(image))
                    assert (image.globalIndex, image.sourceIndex, image.timeValue) == (index, 100 + index, 200 + index)
                    assert image.dataFileNumber == index // 10000 + 1
                    data = c.create_string_buffer(image.jpegSize)
                    actual = u32()
                    call(read, instance, index, data, len(data), c.byref(actual))
                    assert actual.value == len(jpeg) and data.raw == jpeg
                report = VerifyReport(c.sizeof(VerifyReport))
                call(verify, instance, 2 if expected == 1 else 0, c.byref(report), None, None)
                assert report.checkedCount == expected
                call(close, instance)
    finally:
        destroy(instance)
    print(f"{args.action} OK: {directory}")


if __name__ == "__main__":
    main()
