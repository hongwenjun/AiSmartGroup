#!/usr/bin/env python
# -*- coding: utf-8 -*-
"""
make_pipl.py -- 生成 Illustrator 插件 (*.aip) 必需的 PiPL 资源

为什么需要它：
    .aip 其实就是个 DLL，但 Illustrator 只有在 DLL 里找到 'PIPL' 资源
    （内容为 PiPL 属性表）时才会加载它。SDK 自带的做法是用 Rez 编译
    PiPL.r，但 Rez 只在部分 SDK 版本/平台里提供，路径也各不相同。

    本脚本直接按 PiPL 的二进制格式生成一个 Windows .res 资源文件，
    link.exe 会把它合并进 DLL，不依赖任何 SDK 工具。

    PiPL 二进制格式（已用 Illustrator 2023 自带插件逐一比对确认）：
        大端
        int32 version = 1
        int32 reserved = 0
        int32 propCount
        propCount 次:
            char  key[8]        例如 "ADBEwx86"
            int32 reserved = 0
            int32 size
            char  data[size]，4 字节对齐补 0

用法：
    python tools/make_pipl.py --name "AI Smart Group" --entry PluginMain \
                              --out build/PiPL.res
    （生成后把 PiPL.res 加入链接器输入即可，见 README）
"""

import argparse
import os
import struct
import sys

# PiPL 属性表：与 Illustrator 2023 自带插件的顺序保持一致
KIND_AI_PLUGIN = b'SPEA'        # AI 插件的 kind 值
PIPL_SPEC_VERSION = 2           # "ADBEivrs"，官方插件实测为 2


def _pad4(data):
    return data + b'\0' * ((4 - len(data) % 4) % 4)


def build_pipl(name, entry, extra_props=None):
    """返回 PiPL 属性的字节流（大端）"""
    props = [
        ('ADBEivrs', struct.pack('>I', PIPL_SPEC_VERSION)),
        ('ADBEwx86', entry.encode('ascii')),      # 64 位 Windows 也用 wx86 这个键
        ('ADBEkind', KIND_AI_PLUGIN),
        ('ADBEpinm', name.encode('utf-8')),
    ]
    if extra_props:
        props.extend(extra_props)

    out = struct.pack('>III', 1, 0, len(props))
    for key, data in props:
        if len(key) > 8:
            raise ValueError('PiPL 属性键最多 8 个字符: %r' % key)
        out += key.encode('ascii').ljust(8, b'\0')
        out += struct.pack('>II', 0, len(data))
        out += _pad4(data)
    return out


def _wstr(s):
    """Windows 资源里的名字都是 UTF-16LE + NUL"""
    return s.encode('utf-16-le') + b'\0\0'


def write_res(path, res_type, res_name, data, langid=0x0409, memflags=0x1030):
    """写一个 .res 文件（COFF 资源），只含一个资源"""
    type_bytes = _wstr(res_type)
    name_bytes = _wstr(res_name)

    # 空资源头：32 字节，link.exe 要求存在
    null_header = (struct.pack('<II', 0, 0x20)
                   + struct.pack('<HH', 0xFFFF, 0)
                   + struct.pack('<HH', 0xFFFF, 0)
                   + struct.pack('<IHHII', 0, 0, 0, 0, 0))

    # 字符串形式（非序号）的 Type/Name 直接写 NUL 结尾的 UTF-16，
    # 不要加 0xFFFF 前缀——那个前缀只用于序号形式的资源 ID。
    header_size = (4 + 4                       # DataSize + HeaderSize
                   + len(type_bytes)           # Type
                   + len(name_bytes)           # Name
                   + 4 + 2 + 2 + 4 + 4)        # DataVersion/MemFlags/LangId/Version/Chars

    body = struct.pack('<II', len(data), header_size)
    body += type_bytes
    body += name_bytes
    body += struct.pack('<IHHII', 0, memflags, langid, 0, 0)
    body += _pad4(data)

    d = os.path.dirname(os.path.abspath(path))
    if d and not os.path.isdir(d):
        os.makedirs(d)

    with open(path, 'wb') as f:
        f.write(null_header)
        f.write(body)


def main(argv=None):
    ap = argparse.ArgumentParser(description='生成 Illustrator 插件的 PiPL 资源 (.res)')
    ap.add_argument('--name', default='AI Smart Group', help='插件显示名（写进 ADBEpinm）')
    ap.add_argument('--entry', default='PluginMain', help='插件入口函数名，默认 PluginMain')
    ap.add_argument('--out', default='build/PiPL.res', help='输出的 .res 路径')
    ap.add_argument('--dump', action='store_true', help='同时打印 PiPL 十六进制，便于排查')
    args = ap.parse_args(argv)

    pipl = build_pipl(args.name, args.entry)
    write_res(args.out, 'PIPL', 'PLUGIN', pipl)

    print('[make_pipl] 插件名 : %s' % args.name)
    print('[make_pipl] 入口   : %s' % args.entry)
    print('[make_pipl] PiPL   : %d 字节' % len(pipl))
    print('[make_pipl] 输出   : %s' % os.path.abspath(args.out))

    if args.dump:
        for i in range(0, len(pipl), 16):
            chunk = pipl[i:i + 16]
            print('  %04X  %-48s %s' % (
                i,
                ' '.join('%02X' % b for b in chunk),
                ''.join(chr(b) if 32 <= b < 127 else '.' for b in chunk)))

    return 0


if __name__ == '__main__':
    sys.exit(main())
