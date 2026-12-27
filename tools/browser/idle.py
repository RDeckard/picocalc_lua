"""Run prompt help and the keyboard timer on a built ARM ELF, without a device.

python3 tools/browser/idle.py path/to/firmware.elf  (pyelftools and unicorn)
"""
import struct
import sys
import unicorn as u
from elftools.elf.elffile import ELFFile
from unicorn.arm_const import (UC_ARM_REG_R0 as R0, UC_ARM_REG_R1 as R1,
    UC_ARM_REG_R2 as R2, UC_ARM_REG_R3 as R3, UC_ARM_REG_SP as SP, UC_ARM_REG_PC as PC,
    UC_ARM_REG_LR as LR, UC_CPU_ARM_CORTEX_M0, UC_CPU_ARM_CORTEX_M33)

assert __debug__
m = u.Uc(u.UC_ARCH_ARM, u.UC_MODE_THUMB | u.UC_MODE_MCLASS)
with open(sys.argv[1], 'rb') as binary:
    elf = ELFFile(binary)
    sym = {s.name: s['st_value'] & (~1 if s['st_info']['type'] == 'STT_FUNC' else ~0)
           for s in elf.get_section_by_name('.symtab').iter_symbols() if s.name}
    top = sym['__StackTop']
    m33 = top == 0x20082000
    m.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M33 if m33 else UC_CPU_ARM_CORTEX_M0)
    m.mem_map(0x10000000, 0x400000 if m33 else 0x200000)
    m.mem_map(0x20000000, top - 0x20000000)
    for seg in elf.iter_segments():
        if seg['p_type'] == 'PT_LOAD' and seg['p_filesz']:
            m.mem_write(seg['p_vaddr'], seg.data())

def hook(name, fn):
    m.hook_add(u.UC_HOOK_CODE, fn, begin=sym[name], end=sym[name])

def stub(name, fn):
    def intercept(*_):
        value = fn(*(m.reg_read(reg) for reg in (R0, R1, R2, R3)))
        m.reg_write(R0, (value or 0) & 0xffffffff)
        m.reg_write(PC, m.reg_read(LR))
    hook(name, intercept)

# No card. Capture the page at the terminal boundary and leave the actual
# scanner, I2C register selection, FIFO, input filter and help loop running.
page = []
for name in ('__wrap_free', 'serial_poll', 'term_set_pos', 'serial_ctrl_c_is_key', 'free'):
    if name in sym:
        stub(name, lambda *_: 0)
# RP2040 routes these through ROM tables.
if not m33:
    stub('__wrap_memcpy', lambda d, s, n, _: m.mem_write(d, bytes(m.mem_read(s, n))) or d)
    stub('__wrap_memset', lambda d, c, n, _: m.mem_write(d, bytes([c & 255]) * n) or d)
stub('pc_open', lambda *_: 3)
stub('term_get_width', lambda *_: 53)
stub('term_get_height', lambda *_: 40)
stub('term_clear', lambda *_: page.clear())
stub('stdio_picocalc_out_chars', lambda p, n, *_: page.append(bytes(m.mem_read(p, n))))
stub('time_us_64', lambda *_: now)
m.mem_map(0xd0000000, 4096)
timer = 0x400b0000 if m33 else 0x40054000
m.mem_map(timer, 4096)
m.mem_map(0x21000000, 4096)
m.mem_write(sym['button_lock'], struct.pack('<I', 0x21000000))
m.mem_write(sym['key_fifo'], struct.pack('<IIHHHH', 0x21000010, 0x21000100, 0, 0, 4, 32))
if not m33:
    for start, end in ((0xd0000100, 0xd000017f), (0x21000000, 0x21000010)):
        m.hook_add(u.UC_HOOK_MEM_READ, lambda m, a, p, *_: m.mem_write(p, b'\1'), begin=start, end=end)

def transfer(_, addr, p, size):
    assert addr == 31 and size in (1, 2)
    if size == 1:
        assert m.mem_read(p, 1) == b'\x09'
    if fault == size:
        return -2  # PICO_ERROR_TIMEOUT
    if size == 2:
        m.mem_write(p, struct.pack('<H', event))
    return size

def reset(controller, hz, *_):
    global resets
    assert controller == sym['i2c1_inst']
    assert hz == 10000 and m.mem_read(sym['i2c_in_use'], 1) == b'\1'
    resets += 1
    return hz

stub('i2c_write_blocking_until', transfer)
stub('i2c_read_blocking_until', transfer)
stub('i2c_init', reset)
hook('session_idle', lambda *_: m.emu_stop())
end = 0x101fff00

def tick(key=0, loss=0, delay_ms=10):
    global event, fault, now
    now += delay_ms * 1000
    m.mem_write(timer + 0x28, struct.pack("<I", now))
    event, fault = (key << 8) | 1 if key else 0, loss
    context = m.context_save()
    m.reg_write(SP, top - 16)
    m.reg_write(LR, end | 1)
    m.emu_start(sym['on_keyboard_timer'] | 1, end, count=100000)
    assert m.reg_read(PC) == end
    m.context_restore(context)
    # Return from the idle callback after this simulated timer interrupt.
    assert m.reg_read(PC) == sym['session_idle']
    m.emu_start(m.reg_read(LR) | 1, end, count=500000)
    assert m.reg_read(PC) == (end if key == ESC and not loss else sym['session_idle'])

ESC, LEFT, RIGHT = 177, 180, 183
for loss in (1, 2):
    now = resets = 0
    m.mem_write(timer + 0x28, bytes(4))
    m.reg_write(SP, sym['__StackOneTop'] - 16)
    m.reg_write(LR, end | 1)
    m.reg_write(R0, 0)
    m.emu_start(sym['fm_line_help'] | 1, end, count=500000)
    assert b'Prompt' in page
    tick(delay_ms=120000)
    tick(ESC, loss)
    tick(RIGHT, loss)
    tick()
    assert resets == 0 and b'Prompt' in page
    for _ in range(10):
        tick(loss=loss)
    assert resets == 1 and b'Prompt' in page
    tick(RIGHT)
    assert b'Keyboard input' in page
    tick(LEFT)
    assert b'Prompt' in page
    tick(ESC)
    assert not page
    print('PASS prompt help after 120 s idle, isolated and persistent', 'TX' if loss == 1 else 'RX', 'timeouts, arrows and Esc')
