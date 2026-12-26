"""Run extracted DXVK clear methods with mock devices and real v2.8 attachments.

Usage: graph_replay.py BUILD_DIR/nvr-dxvk /path/to/BP
No Vulkan library, device creation or command execution is involved.
"""
import csv
import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
dx, data = map(Path, sys.argv[1:])
source = (dx / "src/dxvk/dxvk_context.cpp").read_text()


def method(name):
    start = source.index("DxvkContext::" + name + "(")
    return source[source.rindex("\n", 0, start):source.index("\n  }", start)+4]


def rows(name):
    path = data / (name + ".csv")
    print(hashlib.sha256(path.read_bytes()).hexdigest(), name, flush=True)
    with path.open() as f:
        yield from csv.DictReader(f)


labels = {(r["command_buffer"], r["index"]): r for r in rows("gpu_events")
          if r["id"].startswith("R")}
events = []
previous = None
frames = set()
pending = set()
last = {}
pairs = {}
for r in rows("events"):
    key = r["cb"], r["index"]
    if r["op"] != "CmdBeginRendering":
        if r["images"] and r["op"] != "CmdPipelineBarrier2":
            for image in r["images"].split("|"):
                if image in pending:
                    events.append(f"touch {image}")
                last.pop(image, None)
        continue
    if key not in labels:
        continue
    label = labels[key]
    frame, role = int(label["frame"]), label["id"]
    assert label["image_ids"] == r["images"] and label["attachment_ops"] == r["load_store"]
    if frame not in frames:
        frames.add(frame)
        pending.clear()
        last.clear()
        previous = None
        events.append(f"frame {frame}")
    if previous and previous != r["cb"] and pending:
        events.append("split")
    previous = r["cb"]
    images = r["images"].split("|")
    formats = [v for v in (r["colors"]+"|"+r["depth"]).split("|") if v]
    if role in {"R01","R02","R03","R04","R05"}:
        assert len(images) == 1 and r["load_store"] == "1/0" and not int(r["indexed"]) and not int(r["draw"])
        pending.add(images[0])
        events.append(" ".join(("clear", role, images[0], formats[0], r["samples"], r["w"], r["h"])))
    else:
        attachments = []
        for image, fmt, op in zip(images, formats, r["load_store"].split("|"), strict=True):
            if image in pending:
                assert op == "0/0"
                pending.remove(image)
                attachments.extend((image, fmt))
            if r["resolve"]:
                if image in last:
                    prior, cb = last[image]
                    pair = prior.split(".")[0], role, cb == r["cb"]
                    pairs[pair] = pairs.get(pair, 0) + 1
                dst = r["resolve"].split("#")[-1]
                if dst in pending:
                    events.append(f"touch {dst}")
            else:
                last[image] = role, r["cb"]
        events.append(" ".join(("pass", role, r["w"], r["h"], str(len(attachments)//2), *attachments)))
assert len(frames) == 100
for pair, count in sorted(pairs.items()):
    print(*pair[:2], "same CB" if pair[2] else "split", count, flush=True)

with tempfile.TemporaryDirectory() as work:
    tmp = Path(work)
    code = "".join(method(m) for m in ("nvrTarget", "batchClear", "nvrReplaceClear", "nvrFinishClears", "nvrTouchClear",
                                      "nvrConsumeClears", "flushClears"))
    # Exercise the actual copy/readback entry guards before mocking the transfer.
    for name, signature in (("copyImage", "copyAccess(ImageRef srcImage,ImageRef dstImage)"),
                            ("copyImageToBuffer", "readAccess(ImageRef srcImage)")):
        body = method(name).split(") {", 1)[1].split("\n    }", 1)[0]
        code += "void DxvkContext::" + signature + " {" + body + "\n    }\n}\n"
    (tmp / "clear_methods.inc").write_text(code)
    subprocess.run([os.environ.get("CXX", "g++"), "-std=c++20", "-O1", "-g",
                    "-Wall", "-Wextra", "-Wpedantic", "-Werror", "-fno-omit-frame-pointer",
                    "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                    "-I"+str(tmp), "-I"+str(root/"bridge/src"), root/"tests/graph_replay.cpp",
                    "-o", tmp/"replay"], check=True)
    for method_name in ("copyImage", "copyImageToBuffer", "copyBufferToImage", "resolveImage",
                        "transformImage", "relocateResources", "invalidateImageWithUsage"):
        assert "nvrTouchClear(" in method(method_name), method_name
    assert "nvrTouchClear(view->image())" in (dx/"src/dxvk/dxvk_context.h").read_text()
    for mode in (None, "0", "1", "2"):
        env = os.environ.copy()
        env.pop("NIER_FOLD_CLEARS", None)
        if mode is not None:
            env["NIER_FOLD_CLEARS"] = mode
        print("NIER_FOLD_CLEARS", mode or "unset", flush=True)
        for samples in ("0", "4"):
            env["NIER_MSAA"] = samples
            print("NIER_MSAA", samples, flush=True)
            subprocess.run([tmp/"replay"], input="\n".join(events)+"\n", text=True, env=env, check=True)
