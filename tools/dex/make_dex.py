#!/usr/bin/env python3
"""Builds the tiny DEX file the mod loads to get a Java Runnable it can post to the UI thread.

    python3 tools/dex/make_dex.py                 writes mod/src/UiTaskDex.hpp  (class notebook.UiTask)
    python3 tools/dex/make_dex.py --verify        checks that mod/src/UiTaskDex.hpp is what this generator produces
    python3 tools/dex/make_dex.py --check FILE    builds BedrockTools' class name and compares with its dex bytes

The class is the equivalent of
    package notebook; public final class UiTask implements Runnable { public UiTask() {} public native void run(); }
The mod defines it with an InMemoryDexClassLoader, registers a C++ function as `run` (RegisterNatives) and hands an
instance to Activity.runOnUiThread, so native code can run something on the UI thread from any thread. The technique
(and the first version of this DEX layout) is from BedrockTools' launcher/OverlayBridge (MIT, github.com/QYCottage/BedrockTools);
this generator reproduces that file byte for byte for the same class name, which is how it was checked.
"""
import hashlib
import re
import struct
import sys
import zlib
from pathlib import Path

NO_INDEX = 0xFFFFFFFF


def uleb(n):
    out = bytearray()
    while True:
        b = n & 0x7F
        n >>= 7
        out.append(b | (0x80 if n else 0))
        if not n:
            return bytes(out)


def align4(buf):
    while len(buf) % 4:
        buf.append(0)


def build(descriptor):
    """descriptor like 'Lnotebook/UiTask;'"""
    strings = sorted({"<init>", descriptor, "Ljava/lang/Object;", "Ljava/lang/Runnable;", "V", "run"}, key=lambda s: s.encode())
    sidx = {s: i for i, s in enumerate(strings)}
    types = sorted([descriptor, "Ljava/lang/Object;", "Ljava/lang/Runnable;", "V"], key=lambda s: sidx[s])
    tidx = {t: i for i, t in enumerate(types)}
    methods = sorted([("Ljava/lang/Object;", "<init>"), (descriptor, "<init>"), (descriptor, "run")],
                     key=lambda m: (tidx[m[0]], sidx[m[1]]))
    midx = {m: i for i, m in enumerate(methods)}

    n_str, n_type, n_proto, n_meth = len(strings), len(types), 1, len(methods)
    off_str = 0x70
    off_type = off_str + 4 * n_str
    off_proto = off_type + 4 * n_type
    off_meth = off_proto + 12 * n_proto
    off_class = off_meth + 8 * n_meth
    off_data = off_class + 32

    data = bytearray()
    str_offs = []
    for s in strings:
        str_offs.append(off_data + len(data))
        raw = s.encode()
        data += uleb(len(raw)) + raw + b"\0"
    align4(data)
    type_list_off = off_data + len(data)
    data += struct.pack("<IHH", 1, tidx["Ljava/lang/Runnable;"], 0)
    annot_off = off_data + len(data)  # two empty annotation sets, as the Android tools emit them
    data += struct.pack("<II", 0, 0)
    code_off = off_data + len(data)
    init_obj = midx[("Ljava/lang/Object;", "<init>")]
    # code_item: registers=1 ins=1 outs=1 tries=0 debug_off=0 insns_size=4 units;
    # insns: invoke-direct {v0}, Object.<init>  (0x1070, method index, 0x0000)  then return-void (0x000e)
    data += struct.pack("<HHHHII", 1, 1, 1, 0, 0, 4) + struct.pack("<HHHH", 0x1070, init_obj, 0x0000, 0x000E)
    align4(data)
    class_data_off = off_data + len(data)
    init_id, run_id = midx[(descriptor, "<init>")], midx[(descriptor, "run")]
    data += b"\x00\x00\x01\x01" + uleb(init_id) + uleb(0x10001) + uleb(code_off) + uleb(run_id) + uleb(0x101) + uleb(0)
    align4(data)
    map_off = off_data + len(data)

    map_items = [
        (0x0000, 1, 0), (0x0001, n_str, off_str), (0x0002, n_type, off_type), (0x0003, n_proto, off_proto),
        (0x0005, n_meth, off_meth), (0x0006, 1, off_class), (0x2002, n_str, str_offs[0]), (0x1001, 1, type_list_off),
        (0x1003, 2, annot_off), (0x2001, 1, code_off), (0x2000, 1, class_data_off), (0x1000, 1, map_off),
    ]
    data += struct.pack("<I", len(map_items)) + b"".join(struct.pack("<HHII", t, 0, n, o) for t, n, o in map_items)

    file_size = off_data + len(data)
    ids = b"".join(struct.pack("<I", o) for o in str_offs)
    ids += b"".join(struct.pack("<I", sidx[t]) for t in types)
    ids += struct.pack("<III", sidx["V"], tidx["V"], 0)  # the one proto: shorty "V", returns V, no parameters
    ids += b"".join(struct.pack("<HHI", tidx[c], 0, sidx[n]) for c, n in methods)
    ids += struct.pack("<IIIIIIII", tidx[descriptor], 0x11, tidx["Ljava/lang/Object;"], type_list_off, NO_INDEX, 0, class_data_off, 0)

    header = struct.pack("<8sI20sIIIIIIIIIIIIIIIIIIII", b"dex\n035\0", 0, b"\0" * 20, file_size, 0x70, 0x12345678, 0, 0, map_off,
                         n_str, off_str, n_type, off_type, n_proto, off_proto, 0, 0, n_meth, off_meth, 1, off_class,
                         len(data), off_data)
    body = bytearray(header + ids + data)
    body[12:32] = hashlib.sha1(bytes(body[32:])).digest()
    body[8:12] = struct.pack("<I", zlib.adler32(bytes(body[12:])) & 0xFFFFFFFF)
    return bytes(body)


def main():
    if len(sys.argv) == 3 and sys.argv[1] == "--check":
        text = Path(sys.argv[2]).read_text()
        ref = bytes(int(x, 16) for x in re.findall(r"0x([0-9a-f]{2})", text))
        mine = build("Lbedrocktools/OverlayTask;")
        print("identical to the reference dex:", mine == ref, f"({len(mine)} / {len(ref)} bytes)")
        sys.exit(0 if mine == ref else 1)
    dex = build("Lnotebook/UiTask;")
    out = Path(__file__).resolve().parents[2] / "mod/src/UiTaskDex.hpp"
    rows = [", ".join(f"0x{b:02x}" for b in dex[i:i + 16]) for i in range(0, len(dex), 16)]
    text = ("// Generated by tools/dex/make_dex.py: public final class notebook.UiTask implements Runnable { native void run(); }\n"
            "#pragma once\n\nnamespace nb::jni {\n\ninline constexpr unsigned char kUiTaskDex[] = {\n    " + ",\n    ".join(rows) + "\n};\n\n}  // namespace nb::jni\n")
    if len(sys.argv) == 2 and sys.argv[1] == "--verify":
        same = out.exists() and out.read_text() == text
        print("UiTaskDex.hpp is up to date:", same)
        sys.exit(0 if same else 1)
    out.write_text(text)
    print("wrote", out, len(dex), "bytes")


if __name__ == "__main__":
    main()
