import struct
import sys

path = sys.argv[1]
d = open(path, 'rb').read()
pe = struct.unpack_from('<I', d, 0x3C)[0]
assert d[pe:pe+4] == b'PE\0\0'
coff = pe + 4
nsects = struct.unpack_from('<H', d, coff + 2)[0]
sizeopt = struct.unpack_from('<H', d, coff + 16)[0]
opt = coff + 20
magic = struct.unpack_from('<H', d, opt)[0]
entry = struct.unpack_from('<I', d, opt + 16)[0]
imagebase = struct.unpack_from('<Q', d, opt + 24)[0]
import_rva, import_size = struct.unpack_from('<II', d, opt + 112 + 1 * 8)

secs = []
so = opt + sizeopt
for i in range(nsects):
    b = so + i * 40
    name = d[b:b+8].rstrip(b'\0').decode('ascii', 'replace')
    vsize, va, rawsize, rawptr = struct.unpack_from('<IIII', d, b + 8)
    secs.append((name, va, vsize, rawptr, rawsize))

def rva2off(rva):
    for name, va, vsize, rawptr, rawsize in secs:
        if va <= rva < va + max(vsize, rawsize):
            return rawptr + (rva - va)
    return None

print('file', path)
print('entry rva', hex(entry), 'imagebase', hex(imagebase))
for s in secs:
    print('section', s[0], 'va', hex(s[1]), 'vsize', hex(s[2]), 'raw', hex(s[3]), hex(s[4]))

off = rva2off(entry)
print('entry file offset', hex(off) if off is not None else None)
if off is not None:
    print('entry bytes', d[off:off+64].hex(' '))

print('import dir', hex(import_rva), hex(import_size))
iats = []
if import_rva:
    o = rva2off(import_rva)
    idx = 0
    while o is not None:
        oft, ts, fc, name_rva, ft_rva = struct.unpack_from('<IIIII', d, o + idx * 20)
        if not (oft or name_rva or ft_rva):
            break
        no = rva2off(name_rva)
        dll = d[no:d.index(b'\0', no)].decode('ascii', 'replace')
        print(' dll', dll, 'oft', hex(oft), 'iat', hex(ft_rva))
        to = rva2off(oft)
        k = 0
        while to is not None:
            v = struct.unpack_from('<Q', d, to + k * 8)[0]
            if v == 0:
                break
            if v & (1 << 63):
                print('   ordinal', v & 0xFFFF, 'iat', hex(ft_rva + k * 8))
            else:
                ho = rva2off(v)
                nm = d[ho+2:d.index(b'\0', ho+2)].decode('ascii', 'replace')
                print('  ', nm, 'iat', hex(ft_rva + k * 8))
                iats.append((nm, ft_rva + k * 8))
            k += 1
        idx += 1

# Scan .text for FF 25 thunks.
for name, va, vsize, rawptr, rawsize in secs:
    if name != '.text':
        continue
    code = d[rawptr:rawptr+rawsize]
    found = []
    for i in range(len(code) - 5):
        if code[i] == 0xFF and code[i+1] == 0x25:
            disp = struct.unpack_from('<i', code, i + 2)[0]
            target = va + i + 6 + disp
            found.append((va + i, target))
    print('ff25 thunks', len(found))
    thunk_names = {}
    for fr, to in found:
        names = [n for n, r in iats if r == to]
        thunk_names[fr] = names[0] if names else '?'
    for fr, to in found[:40]:
        names = [n for n, r in iats if r == to]
        print('  from', hex(fr), '-> iat', hex(to), names)

    code = d[rawptr:rawptr+rawsize]
    print('entry calls')
    for i in range(min(256, len(code) - 4)):
        if code[i] == 0xE8:
            rel = struct.unpack_from('<i', code, i + 1)[0]
            target = va + i + 5 + rel
            print('  at', hex(va + i), '->', hex(target), thunk_names.get(target, ''))
