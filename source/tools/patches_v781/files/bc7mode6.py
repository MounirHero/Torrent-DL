# Encoder BC7 mode 6 minimale ma corretto.
# Mode 6: 1 subset, endpoint RGBAP 7777.1 x2, indici 4 bit (16).
# Blocco 128 bit little-endian: [mode(1)=0b1000000][R0 R1 G0 G1 B0 B1 A0 A1 (7 bit each)][P0 P1][index 63 bit]
import struct, sys
from PIL import Image
import numpy as np

def encode_block(px):  # px: 16x4 uint8 RGBA (16 pixel)
    # endpoint: min e max per canale sui 16 pixel
    mn = px.min(axis=0).astype(np.int32)
    mx = px.max(axis=0).astype(np.int32)
    # quantizza endpoint a 7 bit (+ p-bit = 8 bit effettivi). Scegliamo p-bit=0/1 per migliore fit.
    # valore 8-bit ricostruito = (q7<<1)|p ; approssimiamo q7 = round(v/255*127)
    def q7(v): return np.clip(np.round(v.astype(np.float64)/255.0*127.0),0,127).astype(np.int32)
    e0 = q7(mn); e1 = q7(mx)
    p0 = 1 if (mn.mean() % 2) else 0
    p1 = 1 if (mx.mean() % 2) else 0
    # ricostruzione 8-bit degli endpoint
    c0 = ((e0<<1)|p0).astype(np.float64)
    c1 = ((e1<<1)|p1).astype(np.float64)
    # per ogni pixel, scegli l'indice 0..15 che minimizza l'errore su RGBA
    # interp: c = round(((64-w)*c0 + w*c1)/64) con w = BC7 mode6 weights (4-bit)
    W = np.array([0,4,9,13,17,21,26,30,34,38,43,47,51,55,60,64],dtype=np.float64)
    # costruisci le 16 colori candidate [16x4]
    cand = np.round((( (64.0-W)[:,None]*c0[None,:] + W[:,None]*c1[None,:] )/64.0))
    # per ogni pixel distanza a ogni candidate
    # px:16x4, cand:16x4 -> dist 16(pixel)x16(cand)
    d = ((px[:,None,:].astype(np.float64)-cand[None,:,:])**2).sum(axis=2)
    idx = d.argmin(axis=1).astype(np.int64)  # 16 indici
    # BC7 richiede: il primo indice ha il bit alto implicito 0 -> se idx[0] high bit set, swap endpoint
    if idx[0] >= 8:
        # swap e0<->e1, p0<->p1, idx = 15-idx
        e0,e1 = e1,e0; p0,p1 = p1,p0; idx = 15-idx
    # assembla 128 bit
    bits = 0; pos = 0
    def put(val, n):
        nonlocal bits, pos
        bits |= (int(val) & ((1<<n)-1)) << pos; pos += n
    put(1<<6, 7)  # mode 6: 7 bit, 0b1000000 (bit6 = 1)
    # ordine canali BC7 mode6: R G B A, ogni endpoint 7 bit: R0 R1 G0 G1 B0 B1 A0 A1
    for ch in range(4):
        put(e0[ch],7); put(e1[ch],7)
    put(p0,1); put(p1,1)
    # 16 indici da 4 bit, ma il primo indice usa 3 bit (high bit implicito)
    put(idx[0],3)
    for i in range(1,16):
        put(idx[i],4)
    return bits.to_bytes(16,'little')

def main(src,dst):
    im = Image.open(src).convert('RGBA').resize((3840,2160), Image.LANCZOS)
    W,H = im.size
    a = np.asarray(im,dtype=np.uint8)  # H x W x 4
    out = bytearray()
    for by in range(0,H,4):
        for bx in range(0,W,4):
            blk = a[by:by+4, bx:bx+4, :].reshape(16,4)
            out += encode_block(blk)
    # header DDS + DX10 BC7
    flags = 0x1|0x2|0x4|0x80000|0x1000  # CAPS HEIGHT WIDTH LINEARSIZE PIXELFORMAT
    linsize = (W//4)*(H//4)*16
    head = struct.pack('<7I',124,flags,H,W,linsize,0,1) + b'\x00'*44
    head += struct.pack('<2I4s5I',32,0x4,b'DX10',0,0,0,0,0)
    head += struct.pack('<5I',0x1000,0,0,0,0)
    dx10 = struct.pack('<5I',98,3,0,1,0)  # BC7_UNORM=98
    open(dst,'wb').write(b'DDS '+head+dx10+bytes(out))
    print('scritto',dst,len(out)+148,'byte; atteso',148+linsize)

main(sys.argv[1],sys.argv[2])
