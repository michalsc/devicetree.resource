#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Run the resource's actual Add_DT_Memory implementation against API spies."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix='emu68-dtree-ram-') as temporary:
    directory = Path(temporary)
    for header in ('proto/devicetree.h', 'proto/exec.h', 'proto/expansion.h',
                   'libraries/expansion.h', 'exec/memory.h', 'common/compiler.h'):
        path = directory / header
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text('/* API spies are declared by test_addram.c. */\n')
    binary = directory / 'test'
    subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Wno-unused-parameter',
                    '-Wno-unused-variable', '-Wno-sign-compare', '-Wno-pointer-to-int-cast', '-Wno-int-to-pointer-cast',
                    '-I' + str(directory), '-I' + str(root / 'src'),
                    str(root / 'tests/test_addram.c'), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
