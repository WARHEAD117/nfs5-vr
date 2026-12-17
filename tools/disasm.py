"""Disassemble nfs5.exe (pinned SHA) from an address until N rets or a byte budget.

Usage: disasm.py <hex address> [max bytes=0x600] [stop after rets=1]
"""
from pathlib import Path
import hashlib, sys

from paths import GAME, WORK
sys.path.insert(0, str(WORK / 'toolchain/pylib'))
import capstone, pefile

EXE = GAME / 'nfs5.exe'
SHA = 'c318af393d4c2b7071a820ca3d69e956bbd94769b6e5c2e3e49f498ecbc94906'


def main():
    data = EXE.read_bytes()
    assert hashlib.sha256(data).hexdigest() == SHA
    pe = pefile.PE(data=data, fast_load=True)
    start = int(sys.argv[1], 16)
    budget = int(sys.argv[2], 16) if len(sys.argv) > 2 else 0x600
    rets = int(sys.argv[3]) if len(sys.argv) > 3 else 1
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
    code = pe.get_data(start - pe.OPTIONAL_HEADER.ImageBase, budget)
    seen = 0
    for i in md.disasm(code, start):
        print(f'{i.address:08X}  {i.mnemonic:8} {i.op_str}')
        if i.mnemonic in ('ret', 'retn'):
            seen += 1
            if seen >= rets:
                break


if __name__ == '__main__':
    main()
