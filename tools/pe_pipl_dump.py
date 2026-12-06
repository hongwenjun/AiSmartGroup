import struct, sys

def parse(path):
    d = open(path,'rb').read()
    if d[:2] != b'MZ': return None
    e_lfanew = struct.unpack_from('<I', d, 0x3C)[0]
    if d[e_lfanew:e_lfanew+4] != b'PE\0\0': return None
    coff = e_lfanew + 4
    nsec, = struct.unpack_from('<H', d, coff+2)
    optsize, = struct.unpack_from('<H', d, coff+16)
    opt = coff + 20
    magic, = struct.unpack_from('<H', d, opt)
    dd = opt + (112 if magic == 0x20b else 96)
    res_rva, res_size = struct.unpack_from('<II', d, dd + 2*8)
    sec = opt + optsize
    secs = []
    for i in range(nsec):
        o = sec + i*40
        name = d[o:o+8].rstrip(b'\0').decode('latin1')
        vsize, vaddr, rsize, raddr = struct.unpack_from('<IIII', d, o+8)
        secs.append((vaddr, vsize, raddr, rsize, name))
    def off(rva):
        for vaddr, vsize, raddr, rsize, name in secs:
            if vaddr <= rva < vaddr + max(vsize, rsize):
                return raddr + (rva - vaddr)
        return None
    base = off(res_rva)
    out = []
    def walk(o, level, path_):
        nnamed, nid = struct.unpack_from('<HH', d, o+12)
        for i in range(nnamed + nid):
            e = o + 16 + i*8
            nm, target = struct.unpack_from('<II', d, e)
            is_dir = bool(target & 0x80000000)
            t = target & 0x7fffffff
            if level < 2:
                if nm & 0x80000000:
                    so = base + (nm & 0x7fffffff)
                    ln, = struct.unpack_from('<H', d, so)
                    label = d[so+2:so+2+ln*2].decode('utf-16le', 'replace')
                else:
                    label = '#%d' % nm
                walk(base + t, level+1, path_ + [label])
            else:
                de = base + t
                data_rva, data_size = struct.unpack_from('<II', d, de)
                out.append((path_, data_rva, data_size))
    walk(base, 0, [])
    return [ (p, off(r), s) for p, r, s in out ]

if __name__ == '__main__':
    p = sys.argv[1]
    for path_, o, s in parse(p):
        print('/'.join(path_), 'off=%s size=%s' % (o, s))
