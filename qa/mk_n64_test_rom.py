#!/usr/bin/env python3
"""Writes a tiny original N64 test ROM (public domain, hand-assembled MIPS, runs from the IPL3 slot, no Nintendo code): fills a 320x240 RGBA5551 framebuffer
with a gradient, programs the VI to show it and spins. Enough for `n64run --headless` smoke runs on a machine without ROMs.
Usage: python3 qa/mk_n64_test_rom.py out.z64"""
import struct, sys

def lui(rt, i):   return (0x0F << 26) | (rt << 16) | (i & 0xFFFF)
def ori(rt, rs, i): return (0x0D << 26) | (rs << 21) | (rt << 16) | (i & 0xFFFF)
def addiu(rt, rs, i): return (0x09 << 26) | (rs << 21) | (rt << 16) | (i & 0xFFFF)
def sw(rt, off, rs): return (0x2B << 26) | (rs << 21) | (rt << 16) | (off & 0xFFFF)
def bne(rs, rt, off): return (0x05 << 26) | (rs << 21) | (rt << 16) | (off & 0xFFFF)
def xori(rt, rs, i): return (0x0E << 26) | (rs << 21) | (rt << 16) | (i & 0xFFFF)
def j(addr): return (0x02 << 26) | ((addr >> 2) & 0x3FFFFFF)
NOP = 0
T0, T1, T2, T3, T4 = 8, 9, 10, 11, 12

def li32(rt, v): return [lui(rt, v >> 16), ori(rt, rt, v & 0xFFFF)]

# The core's HLE boot ROM copies ROM[0:0x1000] to SP DMEM and jumps to 0xA4000040 (where the real IPL3 starts); this ROM has no
# IPL3, its program simply lives there (unknown boot code -> the core warns and assumes CIC 6102).
BASE = 0xA4000040
code = []
code += li32(T1, 0xA0100000)          # uncached framebuffer at RDRAM 0x00100000
code += li32(T2, 320 * 240 // 2)      # words (two 16-bit pixels each)
code += li32(T3, 0x07C107C1)          # start colour
loop = len(code)
code += [sw(T3, 0, T1), addiu(T1, T1, 4), addiu(T3, T3, 0x0041), addiu(T2, T2, -1)]
code += [bne(T2, 0, (loop - (len(code) + 1)) & 0xFFFF), NOP]
code += li32(T1, 0xA0180000)          # second framebuffer (VI origin alternates: GLideN64 only redraws when the origin changes)
code += li32(T2, 320 * 240 // 2)
code += li32(T3, 0x003F003F)
loop2 = len(code)
code += [sw(T3, 0, T1), addiu(T1, T1, 4), addiu(T3, T3, 0x0801), addiu(T2, T2, -1)]
code += [bne(T2, 0, (loop2 - (len(code) + 1)) & 0xFFFF), NOP]
code += li32(T0, 0xA4400000)          # VI registers
vi = [(0x00, 0x3002), (0x04, 0x00100000), (0x08, 320), (0x0C, 2), (0x10, 0), (0x14, 0x03E52239), (0x18, 0x20D), (0x1C, 0x00000C15),
      (0x20, 0x0C150C15), (0x24, 0x006C02EC), (0x28, 0x002501FF), (0x2C, 0x000E0204), (0x30, 0x200), (0x34, 0x400)]
for off, val in vi:
    code += li32(T4, val)
    code += [sw(T4, off, T0)]
# controller poll (n64run's boot watchdog needs the game to read the pad): JoyBus "read buttons" command block in RDRAM 0x00200000,
# written to PIF RAM and read back through SI DMA, forever.
T5, T6, T7, T8, T9 = 13, 14, 15, 24, 25
code += li32(T6, 0xA0200000)
for idx, val in ((0, 0xFF010401), (1, 0xFFFFFFFF), (2, 0xFE000000), (15, 0x00000001)):
    code += li32(T4, val) + [sw(T4, 4 * idx, T6)]
# a tiny F3DEX2 display list (fill the framebuffer red through the RDP) + an OSTask in DMEM, so the core runs a real graphics task
# every loop (the core counts a "frame" per graphics task; GLideN64 identifies the microcode from the version string below)
def put(base, words, tmp=T4, basereg=T6):
    c = li32(basereg, base)
    for i, w in enumerate(words): c += li32(tmp, w) + [sw(tmp, 4 * i, basereg)]
    return c
dl = [0xE7000000, 0, 0xEF300000, 0, 0xFF000000 | (2 << 19) | 319, 0x00100000, 0xF7000000, 0xF801F801, 0xF64FC3BC, 0, 0xE9000000, 0, 0xDF000000, 0]
code += put(0xA0300000, dl)
txt = b"RSP Gfx ucode F3DZEX.NoN  fifo 2.06H Yoshitaka Yasumoto 1998 Nintendo.\0"
txt += b"\0" * (-len(txt) % 4)
code += put(0xA0301000, [struct.unpack(">I", txt[i:i + 4])[0] for i in range(0, len(txt), 4)])
task = [1, 0, 0x00302000, 0x1000, 0x00302000, 0x1000, 0x00301000, 0x800, 0, 0, 0, 0, 0x00300000, 0x100, 0, 0]
code += put(0xA4000FC0, task)
code += li32(T9, 0xA4040000)          # SP registers
code += li32(T0, 0xA4800000)           # SI registers
code += li32(T4, 0x00200000) + [sw(T4, 0x00, T0)]   # SI_DRAM_ADDR
def delay(n):
    c = li32(T5, n)
    return c + [addiu(T5, T5, -1), bne(T5, 0, 0xFFFE), NOP]
code += li32(T7, 0xA4400000) + li32(T8, 0x00100000)
pollstart = len(code)
code += [xori(T8, T8, 0x8000)] if False else []
code += li32(T4, 0x00080000) + [(0x00 << 26) | (T8 << 21) | (T4 << 16) | (T8 << 11) | 0x26]   # xor t8,t8,t4: flip the displayed buffer
code += [sw(T8, 0x04, T7)]                                 # VI_ORIGIN
code += li32(T4, 0x00000005) + [sw(T4, 0x10, T9)]          # SP_STATUS: clear halt + clear broke -> runs the graphics task
code += li32(T4, 0x1FC007C0) + [sw(T4, 0x10, T0)]   # SI_PIF_ADDR_WR64B: RDRAM -> PIF RAM
code += delay(20000)
code += li32(T4, 0x1FC007C0) + [sw(T4, 0x04, T0)]   # SI_PIF_ADDR_RD64B: PIF RAM -> RDRAM
code += delay(20000)
code += [j(BASE + 4 * pollstart), NOP]

rom = bytearray(0x101000)
rom[0:4] = struct.pack(">I", 0x80371240)
rom[4:8] = struct.pack(">I", 0x0000000F)
rom[8:12] = struct.pack(">I", 0x80000400)
rom[0x20:0x20 + 20] = b"RETROHUB TEST ROM   "
rom[0x3B:0x3F] = b"NRHE"
rom[0x3F] = 0
for i, w in enumerate(code):
    rom[0x40 + 4 * i:0x40 + 4 * i + 4] = struct.pack(">I", w & 0xFFFFFFFF)
open(sys.argv[1], "wb").write(rom)
print("wrote", sys.argv[1], len(rom), "bytes,", len(code), "instructions")
