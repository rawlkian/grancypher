"""从 minidump 里把崩溃线程的栈扫出来：栈上每个「代码地址」落到哪个模块，
属于 grancypher_qt.exe 的用 nm + c++filt 翻成函数名。

Crashpad 写出的转储常常不带线程 CONTEXT（寄存器），所以这里做的是
「原始栈扫描」而不是精确回溯：从异常地址在栈上的位置开始往上读，
把每个落在模块代码段里的值列出来。真实帧和残留值会混在一起，
但外壳自己的函数名足够说明崩在哪条路径上。

用法：
    python harness/tools/read_dump_stack.py <a.dmp> [...]
"""

import bisect
import os
import re
import struct
import subprocess
import sys

MINGW_BIN = "C:/Qt/Tools/mingw1310_64/bin"
# 转储要对着「崩的那个构建」符号化。用户闪退来自发行包，默认指向发行包里的 exe；
# DUMP_EXE 可以临时换成本地构建。
EXE = os.environ.get(
    "DUMP_EXE",
    "D:/Grancypher Rewrite/dist/Grancypher-Preview-20261101-222231/grancypher_qt.exe")
IMAGE_BASE = 0x140000000


def _run(cmd, *args):
    return subprocess.run([cmd, *args], capture_output=True, text=True,
                          errors="replace").stdout


def stream_table(data):
    (count, rva) = struct.unpack_from("<II", data, 8)
    table = {}
    for i in range(count):
        (stype, size, srva) = struct.unpack_from("<III", data, rva + i * 12)
        table.setdefault(stype, (size, srva))
    return table


def read_wstring(data, offset):
    (length,) = struct.unpack_from("<I", data, offset)
    return data[offset + 4: offset + 4 + length].decode("utf-16-le", "replace")


def modules_of(data, table):
    if 4 not in table:
        return []
    (_size, rva) = table[4]
    (count,) = struct.unpack_from("<I", data, rva)
    out = []
    for i in range(count):
        base = rva + 4 + i * 108
        image_base, image_size = struct.unpack_from("<QI", data, base)
        name = read_wstring(data, struct.unpack_from("<I", data, base + 20)[0])
        out.append((image_base, image_size, name.replace("/", "\\")))
    return out


def exception_record(data, table):
    if 6 not in table:
        return None, None
    (_size, rva) = table[6]
    (thread_id,) = struct.unpack_from("<I", data, rva)
    code, flags, _rec, address, params = struct.unpack_from("<IIQQI", data, rva + 8)
    info = struct.unpack_from("<15Q", data, rva + 8 + 28)
    return (thread_id, code, address, params, info), rva


def thread_stack(data, table, want_id):
    if 3 not in table:
        return None
    (size, rva) = table[3]
    (count,) = struct.unpack_from("<I", data, rva)
    # MINIDUMP_THREAD 的步长不是固定 64：Crashpad 写的是 48。按流大小反推，
    # 否则从第二条记录起全部错位，就会「找不到崩溃线程的栈」。
    stride = (size - 4) // count if count else 0
    if stride < 40:
        return None
    for i in range(count):
        base = rva + 4 + i * stride
        thread_id = struct.unpack_from("<I", data, base)[0]
        if thread_id != want_id:
            continue
        start, dsize, srva = struct.unpack_from("<QII", data, base + 24)
        return start, dsize, srva
    return None


def exe_symbols():
    raw = _run(f"{MINGW_BIN}/nm.exe", "--defined-only", EXE)
    pairs = []
    for line in raw.splitlines():
        m = re.match(r"^([0-9a-fA-F]{8,16}) ([tTwW]) (\S+)$", line)
        if not m:
            continue
        name = m.group(3)
        # .text$/.pdata$ 之类是分段符号，不是函数本体；带 $_ 前缀的才是
        # 跨段 thunk，地址区间重叠会干扰就近匹配。
        if name.startswith((".text", ".pdata", ".xdata", ".idata", ".rdata",
                            ".bss", ".data", ".eh_fram")):
            continue
        pairs.append((int(m.group(1), 16), name))
    pairs.sort()
    if not pairs:
        return [], []
    fed = subprocess.run([f"{MINGW_BIN}/c++filt.exe"], input="\n".join(p[1] for p in pairs),
                         capture_output=True, text=True, errors="replace").stdout.splitlines()
    names = fed if len(fed) == len(pairs) else [p[1] for p in pairs]
    return [p[0] for p in pairs], names


def main(paths):
    addrs, names = exe_symbols()
    if not addrs:
        print("没拿到 exe 符号（nm 的 .text$ 条目为空）")
        return
    for path in paths:
        with open(path, "rb") as handle:
            data = handle.read()
        if data[:4] != b"MDMP":
            print(f"{path}: 不是 minidump")
            continue
        table = stream_table(data)
        mods = modules_of(data, table)
        # 用户开了「伪装进程名」时，主镜像叫 chrome.exe，按名字找会找不到外壳模块。
        exe_mod = next((m for m in mods if m[2].lower().endswith("grancypher_qt.exe")),
                       mods[0] if mods else None)
        record = exception_record(data, table)
        print(f"=== {path} ===")
        if record[0] is None or exe_mod is None:
            print("  缺异常流或外壳模块")
            continue
        (thread_id, code, address, params, info) = record[0]
        print(f"  thread={thread_id} code=0x{code:08x} 异常地址=0x{address:x} "
              f"主镜像={exe_mod[2].split(chr(92))[-1]}")
        stack = thread_stack(data, table, thread_id)
        if stack is None:
            print("  找不到崩溃线程的栈")
            continue
        start, size, srva = stack
        blob = data[srva: srva + size]

        def owner(value):
            return next((m for m in mods if m[0] <= value < m[0] + m[1]), None)

        # 找异常返回地址在栈上的最靠下（最接近栈顶）出现位置，从那里往上读
        anchor = None
        for i in range(0, len(blob) - 7, 8):
            if struct.unpack_from("<Q", blob, i)[0] == address:
                anchor = i
                break
        if anchor is None:
            for i in range(0, len(blob) - 7, 8):
                if owner(struct.unpack_from("<Q", blob, i)[0]):
                    anchor = i
                    break
        print(f"  栈 {start:#x}+{size:#x}，从栈内 +0x{anchor or 0:x} 起扫")
        shown = 0
        for i in range(anchor or 0, len(blob) - 7, 8):
            value = struct.unpack_from("<Q", blob, i)[0]
            mod = owner(value)
            if mod is None:
                continue
            offset = value - mod[0]
            short = mod[2].split("\\")[-1]
            if mod is exe_mod:
                idx = bisect.bisect_right(addrs, offset + IMAGE_BASE) - 1
                name = names[idx] if idx >= 0 else "?"
                print(f"    +0x{i:06x}  exe+0x{offset:07x}  {name}")
            elif short.lower().endswith((".dll", ".exe")) and offset < mod[1]:
                print(f"    +0x{i:06x}  {short}+0x{offset:x}")
            shown += 1
            if shown >= 60:
                break


if __name__ == "__main__":
    main(sys.argv[1:])
