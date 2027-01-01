# Native engine optimizer host

The Win64 DLL checks the game build and instruction bytes once per process.
All optimizations default to off. `NVR_OPT_STATE_FLUSH` remains a request-only
probe. The independent experimental `NVR_OPT_DEPTH_COPY=1` can install the
ownership fix below. The host has no worker thread, input proxy or IPC client.

## Loading and diagnostics

The bridge launcher copies `nier_engine_opt.dll` alongside the DXVK pair
inside its private `.run.*` directory. It clears an inherited staging marker
and sets `NVR_ENGINE_OPT_STAGED=1` only after copying a regular host file.
Historical builds can omit the DLL. The launcher leaves Steam, the Proton
installation, saves and XInput overrides alone.

On the first non-D3D12 swap chain, DXGI checks the game name, Steam AppID
and bridge directory. It loads the sibling DLL by absolute path with system
dependency search, checks the module path and calls the sole C export
`const char* WINAPI NvrEngineOptInitializeV1()`. The DLL owns the returned
NUL-terminated JSON string. Initialization runs under `InitOnceExecuteOnce`
outside loader lock. DXGI retains the module and logs once. There is no
per-frame callback.

Look in `$DXVK_LOG_PATH/NieRAutomata_dxgi.log` at info level. A stock launch
with logging enabled should produce a line shaped like this example.

```text
info:  nier_engine_opt {"schema":1,"initialized":true,"pid":123,"status":"verified","sha256":"09854c2d45d9a72e66357e72f50cee379bb2eafe35b3d64e5e88f4eddc8613fa","active_patches":0,"options_valid":true,"features":{"NVR_OPT_STATE_FLUSH":{"requested":0,"enabled":0},"NVR_OPT_DEPTH_COPY":{"requested":0,"enabled":0}},"sites":{"state_flush":{"rva":"0x2554f0","status":"match"},"state_flush_call":{"rva":"0x255f4d","status":"match"},"depth_copy":{"rva":"0x256250","status":"unchecked"}}}
```

Only the DLL produces `initialized:true`. The PID is the Windows process ID.
A missing line gives no proof of initialization. A DXGI warning with
`initialized:false` indicates `not_staged`, `bridge_path_mismatch`,
`load_failed` or `initialization_failed`. Rendering continues independently.

The registry accepts exact uppercase `NVR_OPT_<NAME>` keys. Missing or `0` means off. A literal `1` records a
request. Duplicate, unknown, empty or malformed options fail validation.
An invalid registered value appears as `requested:null`. The host never
copies arbitrary environment strings into diagnostics.

## Verification boundaries

1. The launcher passes other Steam builds through without staging anything.
   The DLL independently uses Windows CNG SHA-256 on the file named by
   `GetModuleFileNameW(nullptr, ...)`. The only accepted digest is the one
   above for Steam build 26534214. A read or hash error, a different digest or
   a different mapped image size (expected `0x18be000`) skips all site reads.
2. The host checks both the state flusher prologue at RVA `0x2554f0` and its
   direct caller at `0x255f4d`. Each check requires a bounded, committed,
   execute/read image region owned by the main module and an exact read of
   the expected bytes. A changed or unreadable site yields `site_mismatch`.
   Nothing searches for a replacement address or attempts to restore bytes.
3. Use `NIER_FSR_MENU=0` for the stock identity check. The Screen menu produces
   a different temporary executable and therefore `hash_mismatch`. A profiler
   that already redirected this call produces `site_mismatch` even with the
   original on-disk hash. Results describe the instant of initialization.
   Keep the companion's CPU call redirects separate from activation tests.

## Experimental depth copy

The additional checks require the original, aligned pointer at RVA
`0xdb1830` in committed read-only image data and all 154 bytes of the method
at `0x256250` to match the verified file. The host checks both instructions,
the slot and method again at installation. The replacement is pinned for the
life of the process. A compare-exchange updates one pointer on a temporarily
writable data page. No executable page changes protection. A failed
protection restore triggers rollback. See the status and `depth_copy` site
in the initialization record. A request alone does not prove execution.

The method borrows the context and both views. It obtains the destination
resource before the source and passes the same subresources, offsets and
null box to `CopySubresourceRegion`. Each successful `GetResource` owns one
reference, even on aliasing. Both references are released after the call.
No resource pointer survives the call. The game retains ownership of its
persistent textures and views through teardown.

For a diagnostic run, DevBench provides a new private file ending in
`/nier_engine_opt.jsonl` via `NVR_ENGINE_OPT_LOG`. The process reports the
first copy and every 256th copy with the PID, monotonic milliseconds and
both post-release return values. Failures are counted separately. These
values are diagnostic only. They never influence ownership or rendering.
The optional handle is opened only after installation succeeds.

The dormant trampoline allocator accepts the address **after** a proposed
rel32 instruction and a completed byte sequence. It reserves a new aligned
page in the signed 32-bit displacement range, writes into read/write memory,
then changes it to execute/read and flushes the instruction cache. A failed
transition frees the page. A successful allocation belongs to its RAII owner.
The depth-copy fix needs no trampoline.

## DevBench contract

Set `SRC` to the absolute renderer root and choose a fresh `TAG`. Run these
commands only through DevBench. Use the ID printed after each command when
verifying it.

```sh
DB="$HOME/Projects/nier-devbench/bin/devbench"
SRC="$(pwd -P)"
"$DB" test-nvr --src "$SRC"
"$DB" verify "$ID" --command test-nvr --src "$SRC"
"$DB" test-nvr --src "$SRC" --dxvk
"$DB" verify "$ID" --command test-nvr --src "$SRC"
"$DB" build-nvr --src "$SRC" --name "$TAG" --dxvk
"$DB" verify "$ID" --command build-nvr --src "$SRC" --build "$TAG"
```

The CPU suite reads the reference PE supplied by DevBench via
`NVR_TEST_EXE`, checks its hash and file-backed signatures, simulates changed
instructions, exercises the allocator with a fake memory backend, and runs
launcher and package fixtures. The DXVK suite also inspects the Win64 DLL
imports, export and loader symbol. Only a live session can prove the DLL ran.

The DXVK rebuild emits `bridge/bin/nier_engine_opt.dll` beside `dxgi.dll`,
`d3d11.dll` and `screen.bin`. The runner must copy this optional file from
the selected bridge at **both** build staging and session preparation, and
include it in the runtime digest. The installed baseline may lack it.
Use explicit `--opt NVR_OPT_STATE_FLUSH=1` only on runners accepting this
key. DevBench clears inherited renderer options. The release packer includes
only the three product DLLs. The separate development XInput proxy belongs
exclusively to DevBench.
