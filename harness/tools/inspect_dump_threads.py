"""一次性检查：这几个转储里到底有没有崩溃线程的栈、崩在哪个进程。

用法：python harness/tools/inspect_dump_threads.py <a.dmp> [...]
"""
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from read_dump_stack import modules_of, read_wstring, stream_table  # noqa: E402

STREAM_NAMES = {3: "ThreadList", 4: "ModuleList", 5: "MemoryList",
               6: "Exception", 7: "Security", 15: "Handle", 16: "System",
               17: "ThreadEx", 19: "Memory64", 24: "CommentA", 25: "CommentW",
               27: "Misc", 31: "CrashpadInfo", 33: "MemoryInfoList",
               37: "UnloadedModule", 39: "HandleDataList", 40: "FunctionRange"}


def main(paths):
    out = []
    for path in paths:
        data = Path(path).read_bytes()
        table = stream_table(data)
        out.append("=== {} ({} 字节) ===".format(Path(path).name, len(data)))
        out.append("  流: " + ", ".join(
            "{}({})".format(STREAM_NAMES.get(t, "?"), size)
            for t, (size, _rva) in sorted(table.items())))
        if 6 in table:
            (_size, rva) = table[6]
            (thread_id,) = struct.unpack_from("<I", data, rva)
            (code, flags, _rec, address, params) = struct.unpack_from("<IIQQI", data, rva + 8)
            out.append("  异常: thread={} code=0x{:08x} addr=0x{:x}".format(
                thread_id, code, address))
        else:
            out.append("  异常: 没有 Exception 流")
        mods = modules_of(data, table)
        names = [m[2].split("\\")[-1] for m in mods]
        out.append("  模块数={} 前 6 个: {}".format(len(mods), names[:6]))
        if 3 in table:
            (size, rva) = table[3]
            (count,) = struct.unpack_from("<I", data, rva)
            stride = (size - 4) // count if count else 0
            out.append("  线程数={} 流大小={} 推出步长={}".format(count, size, stride))
            for i in range(min(count, 40)):
                base = rva + 4 + i * stride
                tid = struct.unpack_from("<I", data, base)[0]
                cand = []
                for off in (20, 24):
                    start, dsize, srva = struct.unpack_from("<QII", data, base + off)
                    if 0 < srva < len(data) and 0 < dsize <= 0x400000:
                        cand.append("@{}:{:x}+{:#x}".format(off, start, dsize))
                out.append("    thread={} {}".format(tid, " ".join(cand) or "无栈"))
        else:
            out.append("  没有 ThreadList 流")
    Path("harness/out/dump_threads.txt").write_text("\n".join(out), encoding="utf-8")
    print("wrote harness/out/dump_threads.txt")


if __name__ == "__main__":
    main(sys.argv[1:])
