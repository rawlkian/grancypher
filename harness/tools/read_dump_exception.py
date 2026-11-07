"""读 Windows 小转储的异常流：异常码、出错地址、落在哪个模块的哪个偏移。

用法：python harness/tools/read_dump_exception.py <a.dmp> [...]
"""

import struct
import sys

STREAM_NAMES = {
    3: "ThreadList",
    4: "ModuleList",
    5: "MemoryList",
    6: "Exception",
    7: "SystemInfo",
    15: "MemoryInfoList",
}

EXCEPTION_CODES = {
    0x80000003: "BREAKPOINT（int 3 / __debugbreak）",
    0x80000004: "SINGLE_STEP",
    0x80000100: "INVALID_HANDLE",
    0xC0000005: "ACCESS_VIOLATION",
    0xC0000006: "IN_PAGE_ERROR",
    0xC0000007: "PACKAGE_NOT_VALID",
    0xC0000017: "NO_UNICODE_TRANSLATION",
    0xC000001D: "ILLEGAL_INSTRUCTION",
    0xC0000025: "NONCONTINUABLE_EXCEPTION",
    0xC0000096: "PRIVILEGED_INSTRUCTION",
    0xC00000FD: "STACK_OVERFLOW",
    0xC0000409: "STACK_BUFFER_OVERRUN / FAST_FAIL（__fastfail）",
    0xC000041D: "CPP_UNWIND_FAILURE",
    0xE06D7363: "C++ 未捕获异常（MSVC）",
    0x40010006: "OUTPUT_DEBUG_STRING",
}


def read_string(data, offset):
    (length,) = struct.unpack_from("<I", data, offset)
    raw = data[offset + 4: offset + 4 + length]
    try:
        return raw.decode("utf-16-le", "replace")
    except Exception:
        return repr(raw)


def modules(data, directory):
    for stream_type, _size, rva in directory:
        if stream_type != 4:
            continue
        (count,) = struct.unpack_from("<I", data, rva)
        out = []
        # MINIDUMP_MODULE = 108 字节：BaseOfImage(8) SizeOfImage(4) CheckSum(4)
        # TimeDateStamp(4) ModuleNameRva(4) VS_FIXEDFILEINFO(52) Cv(8) Misc(8) R0(8) R1(8)
        for i in range(count):
            base = rva + 4 + i * 108
            image_base, image_size = struct.unpack_from("<QI", data, base)
            name_rva, = struct.unpack_from("<I", data, base + 20)
            out.append((image_base, image_size, read_string(data, name_rva)))
        return out
    return []


def main(paths):
    for path in paths:
        with open(path, "rb") as handle:
            data = handle.read()
        if data[:4] != b"MDMP":
            print(f"{path}: 不是 minidump")
            continue
        (streams, directory_rva) = struct.unpack_from("<II", data, 8)
        raw = [struct.unpack_from("<III", data, directory_rva + i * 12)
               for i in range(streams)]
        directory = [(t, s, r) for (t, s, r) in raw]
        found = [d for d in directory if d[0] == 6]
        print(f"=== {path} ===")
        if not found:
            print("  没有异常流（进程被外部终止 / 非崩溃转储）")
            print("  流：" + ", ".join(STREAM_NAMES.get(t, str(t)) for (t, _s, _r) in directory))
            continue
        _, _, rva = found[0]
        thread_id, _ = struct.unpack_from("<II", data, rva)
        record = rva + 8
        (code, flags, _, address, params) = struct.unpack_from("<IIQQI", data, record)
        info = struct.unpack_from("<15Q", data, record + 32)
        mods = modules(data, directory)
        owner = next((m for m in mods if m[0] <= address < m[0] + m[1]), None)
        print(f"  thread={thread_id} code=0x{code:08x} "
              f"{EXCEPTION_CODES.get(code & 0xFFFFFFFF, '未知')} flags=0x{flags:x}")
        print(f"  addr=0x{address:016x}", end="")
        if owner:
            print(f"  -> {owner[2]} +0x{address - owner[0]:x}")
        else:
            print("  -> 不在任何模块内（跳飞到野地址）")
        print("  params=" + ", ".join(f"0x{v:x}" for v in info[:params]))
        for i in range(params):
            hit = next((m for m in mods if m[0] <= info[i] < m[0] + m[1]), None)
            if hit:
                print(f"    param{i} -> {hit[2]} +0x{info[i] - hit[0]:x}")
            elif info[i] in (0x8, 0x20, 0x0):
                print(f"    param{i} = 0x{info[i]:x}（读/写 空指针附近）")


if __name__ == "__main__":
    main(sys.argv[1:])
