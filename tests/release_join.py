"""Device-free replay of the actual patched DXVK functions.

Usage: python3 -B tests/release_join.py BUILD_DIR/nvr-dxvk [candidates.csv]
"""
import csv
import os
from pathlib import Path
import subprocess as sp
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
dx = Path(sys.argv[1])
src = dx / 'src/dxvk'


def method(name):
    text = (src/'dxvk_cmdlist.cpp').read_text()
    i = text.index('::' + name + '(')
    return text[text.rindex('\n', 0, i):text.index('\n  }', i)+4] + '\n'


def check(data):
    binary = tmp / 'join'
    sp.run([os.environ.get('CXX', 'g++'), '-std=c++20', '-O1', '-g', '-Wall', '-Wextra',
            '-Werror', '-Wno-missing-field-initializers', '-fno-omit-frame-pointer',
            '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-pthread',
            '-I'+str(tmp), '-I'+str(src), '-I'+str(root/'bridge/src'), '-I'+str(dx/'include/vulkan/include'),
            root/'tests/release_join.cpp', '-o', binary], check=True)
    sp.run([binary] + (["--bp"] if bp else []), check=True, input=data, text=True, timeout=60)


def releases():
    if len(sys.argv) > 2:
        with open(sys.argv[2]) as file:
            for r in csv.DictReader(file):
                masks = r['masks'].split('/') + r['I_masks'].split()[0].split('/')
                layouts = r['images'].split()[0].split('@')[1].split('>')
                yield ' '.join(masks + layouts + ['2' if layouts[0] == '3' else '1'])
    else:
        # Exact projection of the 2798 Track 3 release/first-transition pairs.
        for n, stages in [(2404, '484'), (300, '48c')]:
            for _ in range(n):
                yield stages + ' 1001ff8 100 19a0 1cf8 1cf8 19a0 19a0 2 5 1'
        for _ in range(94):
            yield '38c 1001ff8 400 1e20 1bf8 1bf8 1e20 1e20 3 4 2'


with tempfile.TemporaryDirectory() as work:
    tmp = Path(work)
    header = (src/'dxvk_cmdlist.h').read_text()
    start = header.index('    enum class NvrWindow')
    (tmp/'join_decl.inc').write_text(header[start:header.index('    force_inline VkCommandBuffer', start)])
    start = header.index('      if (unlikely(m_nvrExtend')
    (tmp/'join_try.inc').write_text(header[start:header.index('      m_statCounters', start)])
    (tmp/'join_methods.inc').write_text(method('nvrEmitMemory') + method('nvrTryBarrier'))
    source = (src/'dxvk_cmdlist.cpp').read_text()
    start = source.index('    m_nvrJoin = ')
    (tmp/'join_enable.inc').write_text(source[start:source.index('\n\n', start)])
    start = header.index('      if (cmdBuffer==DxvkCmdBuffer::ExecBuffer) m_nvrInside=false;')
    (tmp/'join_end.inc').write_text(header[start:header.index('    }',start)])
    bp = sys.argv[2:]==['--bp']
    check(sys.stdin.read() if bp else '\n'.join(releases()) + '\n')
