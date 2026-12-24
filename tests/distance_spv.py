"""Validate all generated DXVK SPIR-V, specialize the built DR module and run the FP32 oracle."""
from pathlib import Path
import os, re, struct, subprocess as sp, sys, tempfile

dx, dll, out = map(Path, sys.argv[1:])
out.mkdir(parents=True, exist_ok=True)
src = dx / 'src/dxvk/shaders/dxvk_resolve_frag_f.frag'
run = lambda *args: sp.run(args, check=True, stdout=sp.PIPE, text=True).stdout
validate = lambda path: run('spirv-val', '--target-env', 'vulkan1.3', '--scalar-block-layout', path)
count = 0
with tempfile.TemporaryDirectory() as work:
    tmp = Path(work)
    for path in sorted((dx/'build').rglob('*.h')):
        s = path.read_text()
        if '0x07230203' not in s:
            continue
        words = [int(x, 16) for x in re.findall(r'0x[0-9a-fA-F]{8}', s)]
        assert words[0] == 0x07230203
        code = struct.pack(f'<{len(words)}I', *words)
        binary = tmp / 'check.spv'
        binary.write_bytes(code)
        validate(binary)
        count += 1
        if path.name == 'dxvk_resolve_frag_f.h':
            original = out / 'resolve.spv'
            original.write_bytes(code)
            assert code in dll.read_bytes()
            run('glslang', '--quiet', '--target-env', 'vulkan1.3', src, '-o', tmp/'source.spv')
            assert code == (tmp/'source.spv').read_bytes()
    print('PASS spirv-val on', count, 'DXVK generated modules, resolve matches source and DLL')
    # Upstream DXVK targets SPIR-V 1.6. Compile the exact same source for
    # Vulkan 1.2 as well, including all three distance specializations.
    lower = out / 'resolve12.spv'
    run('glslang', '--quiet', '--target-env', 'vulkan1.2', src, '-o', lower)
    run('spirv-val', '--target-env', 'vulkan1.2', lower)
    validate(lower)
    for mode, encoder, n in [(0, 2, 8), (1, 4, 1), (2, 8, 2)]:
        path = out / f'dr{mode}.spv'
        run('spirv-opt', '--set-spec-const-default-value', f'0:8 1:2 2:{encoder}',
            '--freeze-spec-const', '--fold-spec-const-op-composite', '-O', original, '-o', path)
        validate(path)
        v12 = out / f'dr{mode}_12.spv'
        run('spirv-opt', '--set-spec-const-default-value', f'0:8 1:2 2:{encoder}',
            '--freeze-spec-const', '--fold-spec-const-op-composite', '-O', lower, '-o', v12)
        run('spirv-val', '--target-env', 'vulkan1.2', v12)
        validate(v12)
        asm = run('spirv-dis', path)
        (out / f'dr{mode}.asm').write_text(asm)
        assert asm.count('OpImageFetch') == asm.count('OpFDiv') == (n if mode else 1)
        if mode:
            assert 'OpLoopMerge' not in asm
            assert re.findall('OpImageFetch .* Sample %int_([0-9]+)', asm) == list(map(str, range(n)))
            assert asm.count('OpFAdd %float ') >= 7 and 'NoContraction' in asm
        else:
            assert 'OpLoopMerge' in asm and 'OpSLessThan' in asm and '%int_8' in asm
        print(f'PASS DR={mode} validated {n} fetches/divisions', 'in original loop' if not mode else 'straight-line')
    glsl = src.read_text()
    (tmp/'dr.inc').write_text(glsl[glsl.index('float distanceAt('):].replace('void main()', 'void shaderMain()'))
    run(os.getenv('CXX', 'g++'), '-std=c++20', '-O2', '-g', '-fsingle-precision-constant', '-ffp-contract=off',
        '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-fno-omit-frame-pointer',
        '-Wall', '-Wextra', '-Werror', '-I'+str(tmp), Path(__file__).with_name('distance.cpp'), '-o', tmp/'dr')
    print(run(tmp/'dr'), end='')
