"""Validate the built DXVK modules, specialized DR and the FP32 fetch oracle."""
from hashlib import sha256
from pathlib import Path
import os, re, shlex, struct, subprocess as sp, sys, tempfile

dx, dll, out = (Path(arg).resolve() for arg in sys.argv[1:])
out.mkdir(parents=True, exist_ok=True)
src = dx / 'src/dxvk/shaders/dxvk_resolve_frag_f.frag'
run = lambda *args: sp.run(args, check=True, stdout=sp.PIPE, text=True).stdout


def validate(path, version):
    run('spirv-val', '--target-env', 'vulkan' + version, '--scalar-block-layout', path)


def inspect(path, samples, mode, reads):
    asm = run('spirv-dis', path)
    assert asm.count('OpImageFetch') == asm.count('OpFDiv') == (reads if mode else 1)
    adds = re.findall(r'(%\d+) = OpFAdd %float ', asm)
    if mode:
        assert 'OpLoopMerge' not in asm
        assert re.findall('OpImageFetch .* Sample %int_([0-9]+)', asm) == list(map(str, range(reads)))
        assert len(adds) == samples - 1 + (mode == 2)
        assert sum(f'OpDecorate {a} NoContraction' in asm for a in adds) == samples - 1
        if mode == 2:
            assert 'OpFOrdEqual' in asm and '%float_0_5' in asm
    else:
        assert asm.count('OpLoopMerge') == 1
        index, = re.findall(r'OpImageFetch .* Sample (%\d+)', asm)
        assert f'OpSLessThan %bool {index} %int_{samples}' in asm
        assert f'{index} = OpPhi %int %int_0 ' in asm and f'OpIAdd %int {index} %int_1' in asm
        assert len(adds) == 1
        if samples == 4:
            assert f'OpDecorate {adds[0]} NoContraction' in asm
    assert ('%float_0_25' if samples == 4 else '%float_0_125') in asm
    path.with_suffix('.asm').write_text(asm)


with tempfile.TemporaryDirectory() as work:
    tmp = Path(work)
    build = dx / 'build'
    # DXVK targets SPIR-V 1.6. Vulkan 1.2 accepts at most SPIR-V 1.5.
    # Compile identical sources at both targets and compare all shipped words.
    commands = (build/'build.ninja').read_text().splitlines()
    shaders = {}
    for line in commands:
        if 'glslang ' in line and '--vn ' in line and line.lstrip().startswith('COMMAND = '):
            args = shlex.split(line.split('COMMAND = ', 1)[1])
            assert args[args.index('--target-env')+1] == 'vulkan1.3'
            shaders[(build / args[args.index('-o')+1]).resolve()] = (build / args[args.index('-o')-1]).resolve()
    assert len(shaders) == 58
    count = 0
    for path in sorted(build.rglob('*.h')):
        s = path.read_text()
        if '0x07230203' not in s:
            continue
        words = [int(x, 16) for x in re.findall(r'0x[0-9a-fA-F]{8}', s)]
        assert words[0] == 0x07230203
        code = struct.pack(f'<{len(words)}I', *words)
        binary = tmp / 'check.spv'
        binary.write_bytes(code)
        validate(binary, '1.3')
        shader = shaders.pop(path.resolve())
        for version in ('1.2', '1.3'):
            target = tmp / f'source{version}.spv'
            run('glslang', '--quiet', '--target-env', 'vulkan'+version, shader, '-o', target)
            if version == '1.3':
                assert code == target.read_bytes()
            else:
                validate(target, '1.2')
                validate(target, '1.3')
            if shader == src:
                (out / ('resolve.spv' if version == '1.3' else 'resolve12.spv')).write_bytes(target.read_bytes())
                if version == '1.3':
                    assert code in dll.read_bytes()
        count += 1
    assert not shaders and count == 58
    print('PASS', count, 'DXVK generated modules, 1.3 byte matches, 1.2 rebuilds validated on both, DR matches DLL')
    glsl = src.read_text()
    # Both hashes are over unmodified sections of the v3.2 fragment shader.
    helper = glsl[glsl.index('float uniformMean('):glsl.index('float uniformMean4(')]
    chain = glsl[glsl.index('  if (c_samples == 8'):]
    assert sha256(helper.encode()).hexdigest() == '6a570888fa856e3a11566cca6f576cd2191e61b298e5d5894a7a0d26fe7d073f'
    assert sha256(chain.encode()).hexdigest() == '22de9e4ecb330e774f1d44ca767837a9552dca4b9e4ffc6361d8be5e1050ab4e'
    base = glsl[:glsl.index('float uniformMean4(')] + 'void main() {\n' + glsl[glsl.rindex('  ivec3 coord ='):]
    assert sha256(base.encode()).hexdigest() == '2598eef8cf0f9a0d2a7192f6722b9c90282337437a7eda2a730f9768dd6c629a'
    (tmp/'base.frag').write_text(base)
    for version, suffix in (('1.3', ''), ('1.2', '12')):
        run('glslang', '--quiet', '--target-env', 'vulkan'+version, '-I'+str(src.parent),
            tmp/'base.frag', '-o', tmp/f'base{suffix}.spv')
    for samples in (4, 8):
        for mode, encoder, n in [(0, 2, samples), (1, 4, 1), (2, 8, 2)]:
            for suffix in ('', '12'):
                path = out / f'dr{samples}x_{mode}{"_12" if suffix else ""}.spv'
                run('spirv-opt', '--set-spec-const-default-value', f'0:{samples} 1:2 2:{encoder}',
                    '--freeze-spec-const', '--fold-spec-const-op-composite', '-O', out/f'resolve{suffix}.spv', '-o', path)
                validate(path, '1.3')
                if suffix:
                    validate(path, '1.2')
                inspect(path, samples, mode, n)
                if samples == 8:
                    # Binary compare after deterministic relabeling, including
                    # decorations and constants, not just arithmetic op counts.
                    run('spirv-opt', '--set-spec-const-default-value', f'0:8 1:2 2:{encoder}',
                        '--freeze-spec-const', '--fold-spec-const-op-composite', '-O', '--compact-ids',
                        tmp/f'base{suffix}.spv', '-o', tmp/'base8.spv')
                    run('spirv-opt', '--compact-ids', path, '-o', tmp/'new8.spv')
                    assert (tmp/'base8.spv').read_bytes() == (tmp/'new8.spv').read_bytes()
            print(f'PASS {samples}x DR={mode} validated {n} fetches/divisions on both targets')
    print('PASS 8x v3.2 specialized DR SPIR-V matches all three modes byte for byte after ID compaction')
    (tmp/'dr.inc').write_text(glsl[glsl.index('float distanceAt('):].replace('void main()', 'void shaderMain()'))
    run(os.getenv('CXX', 'g++'), '-std=c++20', '-O2', '-g', '-fsingle-precision-constant', '-ffp-contract=off',
        '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-fno-omit-frame-pointer',
        '-Wall', '-Wextra', '-Werror', '-I'+str(tmp), Path(__file__).with_name('distance.cpp'), '-o', tmp/'dr')
    print(run(tmp/'dr'), end='')
