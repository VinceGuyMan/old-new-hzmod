#!/usr/bin/env python3
"""
Extract unencrypted 3DS homebrew CIA files into segmented ARMv6K ELF32 images
suitable for REA + Ghidra analysis, and audit BASE/HIMEM memory budgets.
"""
import argparse
import hashlib
import json
import os
import struct
import sys

SVC_NAMES = {
    0x01: "svcControlMemory",
    0x02: "svcQueryMemory",
    0x03: "svcExitProcess",
    0x04: "svcGetProcessAffinityMask",
    0x05: "svcSetProcessAffinityMask",
    0x06: "svcGetProcessIdealProcessor",
    0x07: "svcSetProcessIdealProcessor",
    0x08: "svcCreateThread",
    0x09: "svcExitThread",
    0x0A: "svcSleepThread",
    0x0B: "svcGetThreadPriority",
    0x0C: "svcSetThreadPriority",
    0x0D: "svcGetThreadAffinityMask",
    0x0E: "svcSetThreadAffinityMask",
    0x0F: "svcGetThreadIdealProcessor",
    0x10: "svcSetThreadIdealProcessor",
    0x11: "svcGetCurrentProcessorNumber",
    0x12: "svcRun",
    0x13: "svcCreateMutex",
    0x14: "svcReleaseMutex",
    0x15: "svcCreateSemaphore",
    0x16: "svcReleaseSemaphore",
    0x17: "svcCreateEvent",
    0x18: "svcSignalEvent",
    0x19: "svcClearEvent",
    0x1A: "svcCreateTimer",
    0x1B: "svcSetTimer",
    0x1C: "svcCancelTimer",
    0x1D: "svcClearTimer",
    0x1E: "svcCreateMemoryBlock",
    0x1F: "svcMapMemoryBlock",
    0x20: "svcUnmapMemoryBlock",
    0x21: "svcCreateAddressArbiter",
    0x22: "svcArbitrateAddress",
    0x23: "svcCloseHandle",
    0x24: "svcWaitSynchronization1",
    0x25: "svcWaitSynchronizationN",
    0x26: "svcSignalAndWait",
    0x27: "svcDuplicateHandle",
    0x28: "svcGetSystemTick",
    0x29: "svcGetHandleInfo",
    0x2A: "svcGetSystemInfo",
    0x2B: "svcGetProcessInfo",
    0x2C: "svcGetThreadInfo",
    0x2D: "svcConnectToPort",
    0x2E: "svcSendSyncRequest1",
    0x2F: "svcSendSyncRequest2",
    0x30: "svcSendSyncRequest3",
    0x31: "svcSendSyncRequest4",
    0x32: "svcSendSyncRequest",
    0x33: "svcOpenProcess",
    0x34: "svcOpenThread",
    0x35: "svcGetProcessId",
    0x36: "svcGetProcessIdOfThread",
    0x37: "svcGetThreadId",
    0x38: "svcGetResourceLimit",
    0x39: "svcGetResourceLimitLimitValues",
    0x3A: "svcGetResourceLimitCurrentValues",
    0x3B: "svcGetThreadContext",
    0x3C: "svcBreak",
    0x3D: "svcOutputDebugString",
    0x4E: "svcInvalidateProcessDataCache",
    0x50: "svcStoreProcessDataCache",
    0x52: "svcFlushProcessDataCache",
    0x54: "svcFlushProcessDataCache_alt",
    0x55: "svcStartInterProcessDma",
    0x56: "svcStopDma",
    0x57: "svcGetDmaState",
    0x58: "svcRestartDma",
    0x59: "svcSetGpuProt",
    0x5A: "svcSetWifiEnabled",
    0x60: "svcDebugActiveProcess",
    0x61: "svcBreakDebugProcess",
    0x62: "svcTerminateDebugProcess",
    0x63: "svcGetProcessDebugEvent",
    0x64: "svcContinueDebugEvent",
    0x65: "svcGetProcessList",
    0x66: "svcGetThreadList",
    0x67: "svcGetDebugThreadContext",
    0x68: "svcSetDebugThreadContext",
    0x69: "svcQueryDebugProcessMemory",
    0x6A: "svcReadProcessMemory",
    0x6B: "svcWriteProcessMemory",
    0x70: "svcControlProcessMemory",
    0x71: "svcMapProcessMemory",
    0x72: "svcUnmapProcessMemory",
    0x7B: "svcBackdoor",
}

MEM_TYPES = {1: "Application", 2: "System", 3: "Base"}
SYS_MODES = {0: "64MB (Prod)", 1: "Unknown(1)", 2: "96MB (Dev1)", 3: "80MB (Dev2)", 4: "72MB (Dev3)", 5: "32MB (Dev4)"}


def align64(x: int) -> int:
    return (x + 63) & ~63


def align4k(x: int) -> int:
    return (x + 0xFFF) & ~0xFFF


def blz_decompress(data: bytes) -> bytes:
    """Decompress 3DS ExeFS .code backward-LZSS (BLZ) stream."""
    if len(data) < 8:
        raise ValueError("Compressed .code too short")
    buf_top_and_bottom, orig_bottom = struct.unpack_from("<II", data, len(data) - 8)
    comp_len = len(data)
    header_len = buf_top_and_bottom >> 24
    index_off = buf_top_and_bottom & 0x00FFFFFF
    if index_off > comp_len or header_len < 8 or header_len > index_off:
        raise ValueError(f"Invalid BLZ footer: top_bot=0x{buf_top_and_bottom:08x}, comp_len={comp_len}")

    out_len = comp_len + orig_bottom
    out = bytearray(out_len)
    # Prefix before compressed block is copied verbatim
    prefix_len = comp_len - index_off
    out[:prefix_len] = data[:prefix_len]

    in_pos = comp_len - header_len
    out_pos = out_len
    stop_pos = prefix_len

    while in_pos > stop_pos:
        in_pos -= 1
        flags = data[in_pos]
        for _ in range(8):
            if in_pos <= stop_pos:
                break
            if flags & 0x80:
                if in_pos < 2:
                    raise ValueError("BLZ truncated backreference")
                in_pos -= 2
                val = data[in_pos] | (data[in_pos + 1] << 8)
                length = ((val >> 12) & 0xF) + 3
                disp = (val & 0xFFF) + 3
                for _ in range(length):
                    out_pos -= 1
                    out[out_pos] = out[out_pos + disp]
            else:
                in_pos -= 1
                out_pos -= 1
                out[out_pos] = data[in_pos]
            flags = (flags << 1) & 0xFF
    return bytes(out)


def parse_cia(cia_path: str):
    raw = open(cia_path, "rb").read()
    sha256 = hashlib.sha256(raw).hexdigest()
    header_size, cia_type, cia_ver, cert_size, tik_size, tmd_size, meta_size, content_size = struct.unpack_from(
        "<IHHIIIIQ", raw, 0
    )
    content_off = align64(header_size) + align64(cert_size) + align64(tik_size) + align64(tmd_size)

    # Locate NCCH magic at content_off + 0x100
    if raw[content_off + 0x100 : content_off + 0x104] != b"NCCH":
        raise ValueError(f"Expected NCCH magic at 0x{content_off + 0x100:x}")

    ncch = raw[content_off:]
    partition_id, = struct.unpack_from("<Q", ncch, 0x108)
    program_id, = struct.unpack_from("<Q", ncch, 0x118)
    exheader_size, = struct.unpack_from("<I", ncch, 0x180)
    ncch_flags7 = ncch[0x18F]
    exefs_off_mu, exefs_size_mu = struct.unpack_from("<II", ncch, 0x1A0)
    if not (ncch_flags7 & 0x04):
        raise ValueError("NCCH appears encrypted (NoCrypto flag not set)")

    exh = ncch[0x200 : 0x200 + 0x800]
    app_name = exh[0x00:0x08].rstrip(b"\x00").decode("ascii", errors="replace")
    sci_flags = exh[0x0D]
    compressed_code = bool(sci_flags & 0x01)

    text_addr, text_pages, text_size = struct.unpack_from("<III", exh, 0x10)
    stack_size, = struct.unpack_from("<I", exh, 0x1C)
    ro_addr, ro_pages, ro_size = struct.unpack_from("<III", exh, 0x20)
    data_addr, data_pages, data_size = struct.unpack_from("<III", exh, 0x30)
    bss_size, = struct.unpack_from("<I", exh, 0x3C)

    aci_program_id, = struct.unpack_from("<Q", exh, 0x200)
    flag1, flag2, flag0, priority = struct.unpack_from("<BBBB", exh, 0x20C)
    ideal_proc = flag0 & 0x03
    affinity = (flag0 >> 2) & 0x03
    sys_mode_id = (flag0 >> 4) & 0x0F
    reslimit_cat = exh[0x36F]

    services = []
    for i in range(32):
        s = exh[0x250 + i * 8 : 0x258 + i * 8].rstrip(b"\x00")
        if s:
            services.append(s.decode("ascii", errors="replace"))

    # Kernel capabilities (28 x uint32 at 0x370)
    mem_type = "Unknown"
    allowed_svcs = []
    for i in range(28):
        desc, = struct.unpack_from("<I", exh, 0x370 + i * 4)
        if desc == 0xFFFFFFFF:
            continue
        if (desc & 0xFE000000) == 0xFE000000:
            # Handle table / memory type: 0xFF000000 is handle table, 0xFE000000..0xFEFFFFFF is other flags
            if (desc & 0xFF000000) == 0xFE000000:
                mt = (desc >> 8) & 0xF
                mem_type = MEM_TYPES.get(mt, f"Unknown({mt})")
        elif (desc & 0xF8000000) == 0xF0000000:
            idx = (desc >> 24) & 0x7
            mask = desc & 0xFFFFFF
            for bit in range(24):
                if mask & (1 << bit):
                    allowed_svcs.append(idx * 24 + bit)

    # Parse ExeFS
    exefs_off = exefs_off_mu * 0x200
    exefs_hdr = ncch[exefs_off : exefs_off + 0x200]
    code_raw = None
    exefs_files = []
    for i in range(10):
        fname = exefs_hdr[i * 16 : i * 16 + 8].rstrip(b"\x00").decode("ascii", errors="replace")
        foff, fsize = struct.unpack_from("<II", exefs_hdr, i * 16 + 8)
        if fname:
            exefs_files.append({"name": fname, "offset": foff, "size": fsize})
            if fname == ".code":
                code_raw = ncch[exefs_off + 0x200 + foff : exefs_off + 0x200 + foff + fsize]

    if code_raw is None:
        raise ValueError("No .code found in ExeFS")

    code = blz_decompress(code_raw) if compressed_code else code_raw
    expected_code_len = (text_pages + ro_pages + data_pages) * 0x1000
    if len(code) < expected_code_len:
        code = code + b"\x00" * (expected_code_len - len(code))

    text_bytes = code[: text_pages * 0x1000]
    ro_bytes = code[text_pages * 0x1000 : (text_pages + ro_pages) * 0x1000]
    data_bytes = code[(text_pages + ro_pages) * 0x1000 : expected_code_len]

    total_static_mem = (text_pages + ro_pages + data_pages) * 0x1000 + align4k(bss_size) + align4k(stack_size)

    meta = {
        "source_cia": os.path.abspath(cia_path),
        "cia_size": len(raw),
        "cia_sha256": sha256,
        "code_sha256": hashlib.sha256(code).hexdigest(),
        "app_name": app_name,
        "title_id": f"{program_id:016X}",
        "compressed_code": compressed_code,
        "memory_type": mem_type,
        "old3ds_system_mode": SYS_MODES.get(sys_mode_id, f"Mode({sys_mode_id})"),
        "ideal_processor": ideal_proc,
        "affinity_mask": affinity,
        "priority": priority,
        "reslimit_category": reslimit_cat,
        "stack_size": stack_size,
        "segments": {
            "text": {"addr": f"0x{text_addr:08x}", "pages": text_pages, "size": text_size, "mapped": text_pages * 0x1000},
            "rodata": {"addr": f"0x{ro_addr:08x}", "pages": ro_pages, "size": ro_size, "mapped": ro_pages * 0x1000},
            "data": {"addr": f"0x{data_addr:08x}", "pages": data_pages, "size": data_size, "mapped": data_pages * 0x1000},
            "bss": {"addr": f"0x{data_addr + data_pages * 0x1000:08x}", "size": bss_size, "mapped": align4k(bss_size)},
        },
        "total_static_bytes": total_static_mem,
        "total_static_kib": round(total_static_mem / 1024.0, 1),
        "services": services,
        "allowed_svc_count": len(allowed_svcs),
        "exefs_files": exefs_files,
    }
    return meta, (text_addr, text_bytes, ro_addr, ro_bytes, data_addr, data_bytes, bss_size)


def detect_svc_symbols(text_addr: int, text_bytes: bytes):
    """Scan ARM32 .text for standard 3DS SVC syscall stubs to aid Ghidra decompilation."""
    syms = []
    seen_names = {}
    # Pattern 1: direct `svc #imm; bx lr` (ef0000XX e12fff1e)
    # Pattern 2: `str r0, [sp, #-4]!; svc #imm; ldr r2, [sp], #4; str r1, [r2]; bx lr`
    n = len(text_bytes)
    for off in range(0, n - 4, 4):
        ins, = struct.unpack_from("<I", text_bytes, off)
        if (ins & 0xFF000000) == 0xEF000000:
            svc_num = ins & 0xFF
            if svc_num not in SVC_NAMES:
                continue
            # Check if preceding instruction is push/str (wrapper start) or if this is stub start
            start_off = off
            if off >= 4:
                prev, = struct.unpack_from("<I", text_bytes, off - 4)
                # e52d0004 = str r0, [sp, #-4]! or e92dXXXX = push {...}
                if prev == 0xE52D0004 or (prev & 0xFFFF0000) == 0xE92D0000:
                    start_off = off - 4
                elif off >= 8:
                    prev2, = struct.unpack_from("<I", text_bytes, off - 8)
                    if (prev2 & 0xFFFF0000) == 0xE92D0000:
                        start_off = off - 8
            base_name = SVC_NAMES[svc_num]
            count = seen_names.get(base_name, 0)
            seen_names[base_name] = count + 1
            sym_name = base_name if count == 0 else f"{base_name}_{count}"
            syms.append((sym_name, text_addr + start_off, 1, 0x12))  # STT_FUNC | STB_GLOBAL
    return syms


def write_elf32(elf_path: str, segs):
    text_addr, text_bytes, ro_addr, ro_bytes, data_addr, data_bytes, bss_size = segs
    bss_mapped = align4k(bss_size)

    # Layout:
    # 0x0000: ELF Header (52 bytes) + 3 Program Headers (3 * 32 = 96 bytes)
    # 0x1000: .text
    # next:   .rodata
    # next:   .data
    # next:   .shstrtab, .strtab, .symtab, Section Headers
    ehdr_size = 52
    phdr_size = 32
    shdr_size = 40
    num_phdrs = 3

    text_off = 0x1000
    ro_off = text_off + len(text_bytes)
    data_off = ro_off + len(ro_bytes)
    end_load = data_off + len(data_bytes)

    # Build symbol table with entry + auto-detected SVC stubs
    detected_svcs = detect_svc_symbols(text_addr, text_bytes)
    all_syms = [("_start", text_addr, 1, 0x12)] + detected_svcs

    strtab = bytearray(b"\x00")
    symtab = bytearray(struct.pack("<IIIBBH", 0, 0, 0, 0, 0, 0))  # STN_UNDEF
    for name, addr, shndx, info in all_syms:
        name_off = len(strtab)
        strtab.extend(name.encode("ascii") + b"\x00")
        symtab.extend(struct.pack("<IIIBBH", name_off, addr, 0, info, 0, shndx))

    shnames = ["", ".text", ".rodata", ".data", ".bss", ".shstrtab", ".strtab", ".symtab"]
    shstrtab = bytearray()
    sh_name_offs = []
    for nm in shnames:
        sh_name_offs.append(len(shstrtab))
        shstrtab.extend(nm.encode("ascii") + b"\x00")

    shstrtab_off = end_load
    strtab_off = shstrtab_off + len(shstrtab)
    symtab_off = (strtab_off + len(strtab) + 3) & ~3
    shdr_off = (symtab_off + len(symtab) + 3) & ~3

    # ELF32 Header (EM_ARM=40, EF_ARM_EABI_VER5=0x05000000)
    e_ident = b"\x7fELF\x01\x01\x01\x00" + b"\x00" * 8
    ehdr = struct.pack(
        "<16sHHIIIIIHHHHHH",
        e_ident,
        2,              # ET_EXEC
        40,             # EM_ARM
        1,              # EV_CURRENT
        text_addr,      # e_entry
        ehdr_size,      # e_phoff
        shdr_off,       # e_shoff
        0x05000400,     # EF_ARM_EABI_VER5 | EF_ARM_ABI_FLOAT_HARD
        ehdr_size,
        phdr_size,
        num_phdrs,
        shdr_size,
        len(shnames),
        5,              # e_shstrndx (.shstrtab)
    )

    phdrs = b"".join([
        struct.pack("<IIIIIIII", 1, text_off, text_addr, text_addr, len(text_bytes), len(text_bytes), 5, 0x1000),
        struct.pack("<IIIIIIII", 1, ro_off, ro_addr, ro_addr, len(ro_bytes), len(ro_bytes), 4, 0x1000),
        struct.pack("<IIIIIIII", 1, data_off, data_addr, data_addr, len(data_bytes), len(data_bytes) + bss_mapped, 6, 0x1000),
    ])

    # Section headers
    shdrs = b"".join([
        struct.pack("<IIIIIIIIII", sh_name_offs[0], 0, 0, 0, 0, 0, 0, 0, 0, 0),
        struct.pack("<IIIIIIIIII", sh_name_offs[1], 1, 6, text_addr, text_off, len(text_bytes), 0, 0, 4, 0),
        struct.pack("<IIIIIIIIII", sh_name_offs[2], 1, 2, ro_addr, ro_off, len(ro_bytes), 0, 0, 4, 0),
        struct.pack("<IIIIIIIIII", sh_name_offs[3], 1, 3, data_addr, data_off, len(data_bytes), 0, 0, 4, 0),
        struct.pack("<IIIIIIIIII", sh_name_offs[4], 8, 3, data_addr + len(data_bytes), end_load, bss_mapped, 0, 0, 4, 0),
        struct.pack("<IIIIIIIIII", sh_name_offs[5], 3, 0, 0, shstrtab_off, len(shstrtab), 0, 0, 1, 0),
        struct.pack("<IIIIIIIIII", sh_name_offs[6], 3, 0, 0, strtab_off, len(strtab), 0, 0, 1, 0),
        struct.pack("<IIIIIIIIII", sh_name_offs[7], 2, 0, 0, symtab_off, len(symtab), 6, 1, 4, 16),
    ])

    buf = bytearray(shdr_off + len(shdrs))
    buf[0 : len(ehdr)] = ehdr
    buf[ehdr_size : ehdr_size + len(phdrs)] = phdrs
    buf[text_off : text_off + len(text_bytes)] = text_bytes
    buf[ro_off : ro_off + len(ro_bytes)] = ro_bytes
    buf[data_off : data_off + len(data_bytes)] = data_bytes
    buf[shstrtab_off : shstrtab_off + len(shstrtab)] = shstrtab
    buf[strtab_off : strtab_off + len(strtab)] = strtab
    buf[symtab_off : symtab_off + len(symtab)] = symtab
    buf[shdr_off : shdr_off + len(shdrs)] = shdrs

    os.makedirs(os.path.dirname(os.path.abspath(elf_path)), exist_ok=True)
    with open(elf_path, "wb") as f:
        f.write(buf)
    return len(detected_svcs)


def main():
    ap = argparse.ArgumentParser(description="Convert 3DS homebrew CIA to ARMv6K ELF32 + audit BASE memory budget")
    ap.add_argument("cia", help="Input .cia file")
    ap.add_argument("-o", "--out-elf", help="Output .elf path")
    ap.add_argument("-m", "--out-meta", help="Output metadata JSON path")
    ap.add_argument("--verify-budget", type=int, default=0, help="Fail if static footprint exceeds N KiB")
    args = ap.parse_args()

    meta, segs = parse_cia(args.cia)
    if args.out_elf:
        svc_count = write_elf32(args.out_elf, segs)
        meta["elf_path"] = os.path.abspath(args.out_elf)
        meta["detected_svc_stubs"] = svc_count

    if args.out_meta:
        os.makedirs(os.path.dirname(os.path.abspath(args.out_meta)), exist_ok=True)
        with open(args.out_meta, "w") as f:
            json.dump(meta, f, indent=2)

    print(json.dumps(meta, indent=2))

    if args.verify_budget > 0 and meta["total_static_kib"] > args.verify_budget:
        print(
            f"BUDGET EXCEEDED: {meta['total_static_kib']} KiB > {args.verify_budget} KiB limit",
            file=sys.stderr,
        )
        sys.exit(2)


if __name__ == "__main__":
    main()
