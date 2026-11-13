#!/usr/bin/env python3
"""Costruisce due eseguibili Windows a 64 bit minimi, per provare il caricatore PE su PS5.

Sono scritti byte per byte (niente compilatore Windows): contengono le stesse strutture di un
.exe vero, cosi' il caricatore esercita il percorso completo.

  test1.exe  codice puro: restituisce 0x5AFE.
  test2.exe  usa una RILOCAZIONE (indirizzo assoluto a 64 bit di una stringa) e una
             IMPORTAZIONE (PSPLAY.DLL!pp_print): chiama la funzione dell'ospite passandole la
             stringa, poi restituisce 0x1234.
"""
import struct, sys, os

IMAGE_BASE = 0x140000000
SECT_ALIGN = 0x1000
FILE_ALIGN = 0x200


def align(v, a):
    return (v + a - 1) // a * a


def build(sections, entry_rva, dirs, nsect):
    """sections: lista di (nome, rva, dati, caratteristiche)"""
    hdr_size = align(0x40 + 4 + 20 + 0xF0 + 40 * nsect, FILE_ALIGN)
    out = bytearray()
    # intestazione DOS
    dos = bytearray(0x40)
    dos[0:2] = b'MZ'
    struct.pack_into('<I', dos, 0x3C, 0x40)
    out += dos
    # firma PE + intestazione COFF
    out += b'PE\0\0'
    out += struct.pack('<HHIIIHH', 0x8664, nsect, 0, 0, 0, 0xF0, 0x0022)
    size_img = align(max(r + len(d) for _, r, d, _ in sections), SECT_ALIGN)
    # intestazione opzionale PE32+
    opt = struct.pack('<HBBIIIII', 0x20B, 14, 0, 0, 0, 0, entry_rva, 0)
    opt += struct.pack('<Q', IMAGE_BASE)
    opt += struct.pack('<IIHHHHHHIIIIHH', SECT_ALIGN, FILE_ALIGN, 6, 0, 0, 0, 6, 0, 0,
                       size_img, hdr_size, 0, 3, 0x0160)
    opt += struct.pack('<QQQQ', 0x100000, 0x1000, 0x100000, 0x1000)
    opt += struct.pack('<II', 0, 16)
    for i in range(16):
        opt += struct.pack('<II', *dirs.get(i, (0, 0)))
    assert len(opt) == 0xF0, len(opt)
    out += opt
    # tabella delle sezioni
    file_off = hdr_size
    offs = []
    for name, rva, data, chars in sections:
        raw = align(len(data), FILE_ALIGN)
        out += name.encode().ljust(8, b'\0')
        out += struct.pack('<IIII', len(data), rva, raw, file_off)
        out += struct.pack('<IIHHI', 0, 0, 0, 0, chars)
        offs.append((file_off, data, raw))
        file_off += raw
    out = out.ljust(hdr_size, b'\0')
    for off, data, raw in offs:
        out = out.ljust(off, b'\0')
        out += data.ljust(raw, b'\0')
    return bytes(out)


def test1(path):
    # mov eax, 0x5AFE ; ret
    code = bytes([0xB8, 0xFE, 0x5A, 0x00, 0x00, 0xC3])
    pe = build([('.text', 0x1000, code, 0x60000020)], 0x1000, {}, 1)
    open(path, 'wb').write(pe)
    return len(pe)


def test2(path):
    text_rva, data_rva, reloc_rva = 0x1000, 0x2000, 0x3000
    msg = b'ciao dal programma Windows\0'
    # .rdata: messaggio | IAT | tabella import | nome DLL | hint/nome
    msg_off = 0
    iat_off = 0x40                       # slot a 64 bit, riempito dal caricatore
    idt_off = 0x50                       # descrittore di importazione (20 byte x 2)
    ilt_off = 0x80                       # lookup table
    dll_off = 0xA0
    hint_off = 0xC0
    data = bytearray(0x100)
    data[msg_off:msg_off + len(msg)] = msg
    # le voci di ILT e IAT contengono un RVA (non un indirizzo assoluto)
    struct.pack_into('<Q', data, iat_off, data_rva + hint_off)
    struct.pack_into('<Q', data, ilt_off, data_rva + hint_off)
    struct.pack_into('<IIIII', data, idt_off, data_rva + ilt_off, 0, 0,
                     data_rva + dll_off, data_rva + iat_off)
    dll = b'PSPLAY.DLL\0'
    data[dll_off:dll_off + len(dll)] = dll
    name = struct.pack('<H', 0) + b'pp_print\0'
    data[hint_off:hint_off + len(name)] = name

    # codice: sub rsp,0x28 ; mov rcx, <msg assoluto> ; call [rip+IAT] ; mov eax,0x1234 ; add rsp,0x28 ; ret
    code = bytearray()
    code += bytes([0x48, 0x83, 0xEC, 0x28])                  # sub rsp, 0x28
    code += bytes([0x48, 0xB9]) + struct.pack('<Q', IMAGE_BASE + data_rva + msg_off)  # mov rcx, imm64
    reloc_at = text_rva + 6                                   # l'imm64 va rilocato
    call_at = len(code)
    code += bytes([0xFF, 0x15, 0, 0, 0, 0])                  # call [rip+disp32]
    disp = (data_rva + iat_off) - (text_rva + call_at + 6)
    struct.pack_into('<i', code, call_at + 2, disp)
    code += bytes([0xB8, 0x34, 0x12, 0x00, 0x00])            # mov eax, 0x1234
    code += bytes([0x48, 0x83, 0xC4, 0x28, 0xC3])            # add rsp, 0x28 ; ret

    # .reloc: un blocco per la pagina di .text, una voce DIR64 (tipo 10)
    page = reloc_at & ~0xFFF
    entries = [((10 << 12) | (reloc_at & 0xFFF))]
    block = struct.pack('<II', page, 8 + 2 * len(entries))
    for e in entries:
        block += struct.pack('<H', e)
    if len(block) % 4:
        block += b'\0\0'

    secs = [('.text', text_rva, bytes(code), 0x60000020),
            ('.rdata', data_rva, bytes(data), 0x40000040),
            ('.reloc', reloc_rva, block, 0x42000040)]
    dirs = {1: (data_rva + idt_off, 40), 5: (reloc_rva, len(block))}
    pe = build(secs, text_rva, dirs, 3)
    open(path, 'wb').write(pe)
    return len(pe)


if __name__ == '__main__':
    d = sys.argv[1] if len(sys.argv) > 1 else '.'
    os.makedirs(d, exist_ok=True)
    print('test1.exe:', test1(os.path.join(d, 'test1.exe')), 'byte')
    print('test2.exe:', test2(os.path.join(d, 'test2.exe')), 'byte')
