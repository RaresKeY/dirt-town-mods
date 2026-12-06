#!/usr/bin/env python3
"""Reproducible builder for the standalone Dirt Town DLSS & DLAA patch (Steam build 27140130).

Compiles clean-room freestanding C++20/x86-64 hooks and embeds user-compiled DXIL 6.2
motion-vector shaders into a local copy of stock dirttown.exe, optionally emitting a
distributable binary .patch file (containing zero game bytes and zero vendor binaries).
"""

from __future__ import annotations

import argparse
import hashlib
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "loader"))
from patcher import DLSS_MAGIC, STOCK_EXE_SHA256, build_payload  # noqa: E402


BASE = 0x140000000
SITE = 0x140BE46F7
POST = 0x140BCBC90
SITE_OFFSET = SITE - BASE - 0x1000 + 0x400
JITTER_SITE = 0x140BE1B6E
JITTER_OFFSET = JITTER_SITE - BASE - 0x1000 + 0x400
RIGID_VIEW_SITE = 0x140BE3EA4
RIGID_VIEW_OFFSET = RIGID_VIEW_SITE - BASE - 0x1000 + 0x400
RIGID_VIEW_STOCK = bytes.fromhex("488d842400040000")
# Route main scene rigid/skinned pass to View in R15 so opaque meshes match terrain Halton jitter.
RIGID_VIEW_JITTERED = bytes.fromhex("4c89f80f1f440000")

PRESENT_HOOKS = {
    "dt_present_blit": (0x14135BE80, 0x141AE50E0),
    "dt_present_destroy_device": (0x14135C410, 0x141AE53A8),
    "dt_present_swapchain_params": (0x14135EEE0, 0x141AE68A8),
    "dt_present_submit": (0x14135F640, 0x141AE6C28),
    "dt_present_wait_acquire": (0x141360810, 0x141AE7500),
}
WAIT_SWAPCHAIN_CALLS = (
    (0x1408079B1, 0x1412E3490),
    (0x140797BF2, 0x1412E3490),
)
SDL_ALLOWED_FRAMES_SLOT = 0x141AE74E8

TEMPORAL_CONTROL_CALLS = (
    ("dt_temporal_settings_equal", 0x1409E8045, 0x1409E0290),
    ("dt_temporal_write_settings_hook", 0x1409E17F3, 0x141AA6E00),
    *(("dt_temporal_render_size", site, 0x140BA57E0)
      for site in (0x1407630CD, 0x14076599D, 0x140765A8D, 0x1407B9CED)),
)
TEMPORAL_CONTROL_JUMPS = (
    ("dt_temporal_graphics_hook", 0x1412673B0, bytes.fromhex("8b462483f84b")),
    ("dt_temporal_read_settings_hook", 0x1409E58D2, bytes.fromhex("e8d97fff00")),
)
UI_SYMBOLS = {
    "dt_translate": 0x1412DA670,
    "dt_ui_cursor": 0x14176EA90,
    "dt_ui_set_cursor": 0x14176EAB0,
    "dt_ui_available": 0x14176F5F0,
    "dt_ui_draw_label": 0x14126B6E0,
    "dt_ui_set_item_width": 0x14176ED30,
    "dt_ui_begin_combo": 0x141800620,
    "dt_ui_end_combo": 0x141800C80,
    "dt_ui_selectable": 0x14180FB10,
    "dt_ui_default_focus": 0x14176FF60,
}
TEMPORAL_CONTROL_SYMBOLS = {
    "dt_stock_toml_find": 0x1419DD8B0,
    "dt_stock_toml_bool": 0x141986FC0,
    "dt_stock_toml_integer": 0x141986A50,
    "dt_stock_settings_equal": 0x1409E0290,
    "dt_stock_stream_init": 0x141AA6E00,
    "dt_stock_fprintf": 0x1418508A0,
    "dt_stock_render_size": 0x140BA57E0,
    "dt_temporal_graphics_continue": 0x1412675AE,
    "dt_temporal_read_continue": 0x1409E5929,
    **UI_SYMBOLS,
}

DRAW_SITES = (0x140BE376A, 0x140BE3ED5)
MESH_DRAW = 0x140BBD230
RIGID_HISTORY_OFFSET = 2560
RIGID_HISTORY_SIZE = 2 * 1024 * 1024
RIGID_READBACK_SIZE = 128
TOW_RANGE_SIZE = 2048
SKIN_HISTORY_SIZE = 704 * 1024
SKIN_STATS_OFFSET = 2352
TOW_HOOKS = {
    "dt_begin_tow_range": (0x140D66F80, bytes.fromhex("4869842488000000a00300004801d0"), "dt_tow_begin_continue"),
    "dt_end_tow_range": (0x140D6775E, bytes.fromhex("49b835c2724f232cf734"), "dt_tow_end_continue"),
}
RIGID_UNIFORMS = (0x140BBEB97, 0x140BBFDD0, 0x140BBFFC3)
SKIN_UNIFORMS = (0x140BC208C, 0x140BC20A9)
RIGID_HOOKS = {
    "dt_track_render": (0x14135BD80, "begin_render", 0x141AE5060),
    "dt_track_pipeline": (0x14135BE20, "bind_graphics", 0x141AE50B0),
    "dt_track_indices": (0x14135BE30, "bind_index", 0x141AE50B8),
    "dt_track_vertices": (0x14135BE40, "bind_vertex", 0x141AE50C0),
    "dt_track_indexed": (0x14135C550, "draw_indexed", 0x141AE5448),
    "dt_track_primitives": (0x14135C570, "draw_primitives", 0x141AE5458),
}
VERTEX_UNIFORM = 0x14135E720
RIGID_REPLAY_SDL = {
    "dt_create_gpu_shader": 0x14135C1D0,
    "dt_create_graphics_pipeline": 0x14135C1B0,
    "dt_release_gpu_shader": 0x14135E930,
    "dt_end_render": 0x14135C620,
}
# Add sampler usage and preserve depth in the scene branch that would otherwise discard it.
DEPTH_EDITS = ((0x140BA5771, 4, 5), (0x140BC57C4, 1, 0))
SDL_COMPUTE = {
    "dt_create_compute_pipeline": 0x14135C180,
    "dt_create_texture": 0x14135C1E0,
    "dt_release_texture": 0x14135E940,
    "dt_begin_compute": 0x14135BD60,
    "dt_bind_compute": 0x14135BDB0,
    "dt_bind_compute_samplers": 0x14135BDC0,
    "dt_push_compute_constants": 0x14135E6F0,
    "dt_dispatch_compute": 0x14135C510,
    "dt_end_compute": 0x14135C600,
}
SDL_WAIT = {
    "dt_wait_gpu": 0x14135F9A0,
}
NGX_IMPORTS = {
    "dt_iat_load_library": BASE + 0x272CB78,
    "dt_iat_get_proc": BASE + 0x272CAA8,
    "dt_iat_free_library": BASE + 0x272C9A8,
    "dt_iat_module_filename": BASE + 0x272CA70,
    "dt_iat_debug_string": BASE + 0x272CBB0,
    "dt_iat_performance_counter": BASE + 0x272CBC0,
    "dt_iat_performance_frequency": BASE + 0x272CBC8,
    "dt_iat_get_env": BASE + 0x272CA00,
}
DLSS_PRESETS = {"default": 0, "j": 10, "k": 11, "l": 12, "m": 13}
TEMPORAL_LUMA_BYTES = 16 * 16 * 4
TEMPORAL_SESSION_BYTES = 72
TEMPORAL_RUNTIME_BYTES = 16

ASM_SOURCES = (
    "capture-view.S",
    "jitter-view.S",
    "temporal-controls-hooks.S",
    "ngx-imports.S",
    "rigid-hooks.S",
)
CPP_SOURCES = (
    "motion-pass.cpp",
    "ngx-probe.cpp",
    "ngx-present.cpp",
    "temporal-present.cpp",
    "temporal-controls.cpp",
    "rigid-draws.cpp",
    "rigid-replay.cpp",
    "skin-draws.cpp",
)


def align(value: int, alignment: int) -> int:
    return (value + alignment - 1) & -alignment


def dxil_parts(shader: bytes) -> dict[bytes, bytes]:
    if len(shader) < 32 or shader[:4] != b"DXBC":
        raise ValueError("Expected a DXIL container")
    size, count = struct.unpack_from("<2I", shader, 24)
    if size != len(shader) or 32 + 4 * count > size:
        raise ValueError("Invalid DXIL directory")
    parts = {}
    for (offset,) in struct.iter_unpack("<I", shader[32:32 + 4 * count]):
        if not 32 + 4 * count <= offset <= size - 8:
            raise ValueError("Invalid DXIL part location")
        name, length = struct.unpack_from("<4sI", shader, offset)
        if name in parts or offset + 8 + length > size:
            raise ValueError("Invalid DXIL part bounds")
        parts[name] = shader[offset + 8:offset + 8 + length]
    return parts


def append_section(executable: bytearray, name: bytes, payload: bytes, flags: int) -> int:
    pe, = struct.unpack_from("<I", executable, 0x3C)
    count, = struct.unpack_from("<H", executable, pe + 6)
    optional_size, = struct.unpack_from("<H", executable, pe + 20)
    optional = pe + 24
    section = optional + optional_size + 40 * count
    magic, = struct.unpack_from("<H", executable, optional)
    memory_align, file_align = struct.unpack_from("<2I", executable, optional + 32)
    image_size, header_size = struct.unpack_from("<2I", executable, optional + 56)
    if (executable[pe:pe + 4] != b"PE\0\0" or magic != 0x20B
            or section + 40 > header_size or any(executable[section:section + 40])):
        raise ValueError("Unsupported PE header layout")
    if not payload or len(name) > 8:
        raise ValueError("Invalid PE section")
    raw = align(len(executable), file_align)
    size = align(len(payload), file_align)
    rva = align(image_size, memory_align)
    struct.pack_into("<8s6I2HI", executable, section, name, len(payload), rva, size, raw,
                     0, 0, 0, 0, flags)
    struct.pack_into("<H", executable, pe + 6, count + 1)
    struct.pack_into("<I", executable, optional + 56, align(rva + len(payload), memory_align))
    size_field = optional + (4 if flags & 0x20 else 8)
    previous_size, = struct.unpack_from("<I", executable, size_field)
    struct.pack_into("<I", executable, size_field, previous_size + size)
    executable.extend(bytes(raw - len(executable)))
    executable.extend(payload.ljust(size, b"\0"))
    return rva


def append_bss_section(executable: bytearray, name: bytes, virtual_size: int, flags: int = 0xC0000080) -> int:
    """Append a zero-initialized PE32+ BSS section (SizeOfRawData=0, PointerToRawData=0)."""
    pe, = struct.unpack_from("<I", executable, 0x3C)
    count, = struct.unpack_from("<H", executable, pe + 6)
    optional_size, = struct.unpack_from("<H", executable, pe + 20)
    optional = pe + 24
    section = optional + optional_size + 40 * count
    magic, = struct.unpack_from("<H", executable, optional)
    memory_align, file_align = struct.unpack_from("<2I", executable, optional + 32)
    image_size, header_size = struct.unpack_from("<2I", executable, optional + 56)
    if (executable[pe:pe + 4] != b"PE\0\0" or magic != 0x20B
            or section + 40 > header_size or any(executable[section:section + 40])):
        raise ValueError("Unsupported PE header layout")
    if virtual_size <= 0 or len(name) > 8:
        raise ValueError("Invalid PE BSS section")
    rva = align(image_size, memory_align)
    struct.pack_into("<8s6I2HI", executable, section, name, virtual_size, rva, 0, 0,
                     0, 0, 0, 0, flags)
    struct.pack_into("<H", executable, pe + 6, count + 1)
    struct.pack_into("<I", executable, optional + 56, align(rva + virtual_size, memory_align))
    # OptionalHeader.SizeOfUninitializedData sits at optional + 12 (aligned to file_align like stock .bss).
    previous_uninit, = struct.unpack_from("<I", executable, optional + 12)
    struct.pack_into("<I", executable, optional + 12, previous_uninit + align(virtual_size, file_align))
    return rva


def compile_motion_shaders(dxc: Path, out_dir: Path, src_dir: Path) -> dict[str, Path]:
    """Compile the four clean-room HLSL motion-vector shaders to DXIL 6.2 using DXC."""
    jobs = (
        ("camera", "cs_6_2", "main", "camera-motion.hlsl", "camera-motion.dxil"),
        ("rigid_vs", "vs_6_2", "vertex_main", "rigid-motion.hlsl", "rigid-vs.dxil"),
        ("rigid_ps", "ps_6_2", "pixel_main", "rigid-motion.hlsl", "rigid-ps.dxil"),
        ("skin_vs", "vs_6_2", "skin_vertex_main", "skin-motion.hlsl", "skin-motion.dxil"),
    )
    outputs: dict[str, Path] = {}
    for key, target, entry, source, dest_name in jobs:
        dest = out_dir / dest_name
        subprocess.run(
            [str(dxc), "-T", target, "-E", entry, "-Fo", str(dest), str(src_dir / source)],
            check=True,
        )
        outputs[key] = dest
    return outputs


def build_dlss_exe(
    stock_exe: Path,
    output_exe: Path,
    camera_dxil: Path,
    rigid_vs_dxil: Path,
    rigid_ps_dxil: Path,
    skin_vs_dxil: Path,
    dlss_preset: str = "m",
    virtual_bss: bool = True,
) -> tuple[bytes, bytes]:
    """Build a standalone DLSS & DLAA dirttown.exe from the matching stock Steam build."""
    if dlss_preset not in DLSS_PRESETS:
        raise ValueError(f"Unsupported DLSS preset: {dlss_preset}")
    stock_bytes = stock_exe.read_bytes()
    if hashlib.sha256(stock_bytes).hexdigest() != STOCK_EXE_SHA256:
        raise ValueError("Expected stock Dirt Town Steam build 27140130")

    exe = bytearray(stock_bytes)
    if exe[SITE_OFFSET:SITE_OFFSET + 5] != b"\xe8" + struct.pack("<i", POST - SITE - 5):
        raise ValueError("Expected the main scene call to post-processing")
    if exe[JITTER_OFFSET:JITTER_OFFSET + 7] != bytes.fromhex("4c8ba3208f0000"):
        raise ValueError("Expected the instruction after the main camera builder")
    if exe[RIGID_VIEW_OFFSET:RIGID_VIEW_OFFSET + len(RIGID_VIEW_STOCK)] != RIGID_VIEW_STOCK:
        raise ValueError("Expected unjittered ViewProjection load before main mesh pass")

    for address, original, replacement in DEPTH_EDITS:
        offset = address - BASE - 0x1000 + 0x400
        if exe[offset] != original:
            raise ValueError(f"Unexpected depth attachment instruction at {address:#x}")
        exe[offset] = replacement

    temporal_private = 1152
    history_size = RIGID_HISTORY_OFFSET + RIGID_HISTORY_SIZE + RIGID_READBACK_SIZE + TOW_RANGE_SIZE
    skin_history = history_size
    history_size += SKIN_HISTORY_SIZE

    if virtual_bss:
        history = append_bss_section(exe, b".dtview", history_size, 0xC0000080)
    else:
        history = append_section(exe, b".dtview", bytes(history_size), 0xC0000040)

    pe, = struct.unpack_from("<I", exe, 0x3C)
    code, = struct.unpack_from("<I", exe, pe + 24 + 56)
    src_dir = Path(__file__).resolve().parent / "src"

    with tempfile.TemporaryDirectory(prefix="dt-dlss-") as directory:
        work = Path(directory)
        objects: list[Path] = []
        asm_defs = [
            "--defsym", "DT_JITTER=1",
            "--defsym", "DT_COMPUTE=1",
            "--defsym", "DT_PRESENT_TEMPORAL=1",
            "--defsym", "DT_TRACK_RIGID=1",
            "--defsym", "DT_REPLAY_RIGID=1",
            "--defsym", "DT_REPLAY_SKIN=1",
        ]
        for asm_name in ASM_SOURCES:
            obj = work / f"{asm_name}.o"
            subprocess.run(["as", "--64", *asm_defs, "-o", str(obj), str(src_dir / asm_name)], check=True)
            objects.append(obj)

        cxx_flags = [
            "clang++", "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror",
            "-ffreestanding", "-fno-exceptions", "-fno-unwind-tables",
            "-fno-asynchronous-unwind-tables", "-fno-stack-protector",
            "-DDT_PROBE_NGX", "-DDT_PRESENT_NGX", "-DDT_PRESENT_TEMPORAL",
            f"-DDT_DLSS_PRESET={DLSS_PRESETS[dlss_preset]}u",
            "-DDT_TRACK_RIGID", "-DDT_REPLAY_RIGID", "-DDT_REPLAY_SKIN",
        ]
        for cpp_name in CPP_SOURCES:
            obj = work / f"{cpp_name}.o"
            subprocess.run([*cxx_flags, "-c", str(src_dir / cpp_name), "-o", str(obj)], check=True)
            objects.append(obj)

        shader_inputs = (
            (camera_dxil, "dt_motion_dxil", 5),
            (rigid_vs_dxil, "dt_rigid_vertex", 1),
            (rigid_ps_dxil, "dt_rigid_pixel", 0),
            (skin_vs_dxil, "dt_skin_vertex", 1),
        )
        assembly = [".section .rodata"]
        for path, name, stage in shader_inputs:
            shader = path.read_bytes()
            if dxil_parts(shader).get(b"DXIL", b"")[:4] != bytes((0x62, 0, stage, 0)):
                raise ValueError(f"Unexpected DXIL 6.2 shader stage in {path}")
            (work / f"{name}.dxil").write_bytes(shader)
            assembly += [
                f".globl {name}_length, {name}",
                f"{name}_length: .long {len(shader)}",
                f'{name}: .incbin "{name}.dxil"',
            ]
        assembly.append('.section .note.GNU-stack,"",@progbits\n')
        (work / "shader.S").write_text("\n".join(assembly), encoding="utf-8")
        shader_obj = work / "shader.o"
        subprocess.run(["as", "--64", "-o", str(shader_obj), "shader.S"], cwd=work, check=True)
        objects.append(shader_obj)

        symbols = {
            "dt_view_history": BASE + history,
            "dt_motion_state": BASE + history + 384,
            "dt_ngx_status": BASE + history + 544,
            "dt_temporal_present": BASE + history + 768,
            "dt_temporal_meta": BASE + history + 984,
            "dt_ngx_session": BASE + history + temporal_private + TEMPORAL_LUMA_BYTES,
            "dt_temporal_runtime": BASE + history + temporal_private + TEMPORAL_LUMA_BYTES + 2 * TEMPORAL_SESSION_BYTES,
            "dt_temporal_controls": (
                BASE + history + temporal_private + TEMPORAL_LUMA_BYTES
                + 2 * TEMPORAL_SESSION_BYTES + TEMPORAL_RUNTIME_BYTES
            ),
            "dt_rigid_history": BASE + history + RIGID_HISTORY_OFFSET,
            "dt_tow_ranges": BASE + history + skin_history - TOW_RANGE_SIZE,
            "dt_skin_history": BASE + history + skin_history,
            "dt_skin_stats": BASE + history + SKIN_STATS_OFFSET,
            "dt_stock_mesh_draw": MESH_DRAW,
            "dt_stock_vertex_uniform": VERTEX_UNIFORM,
            "dt_sdl_blit": PRESENT_HOOKS["dt_present_blit"][1],
            "dt_sdl_destroy_device": PRESENT_HOOKS["dt_present_destroy_device"][1],
            "dt_sdl_swapchain_params": PRESENT_HOOKS["dt_present_swapchain_params"][1],
            "dt_sdl_submit": PRESENT_HOOKS["dt_present_submit"][1],
            "dt_sdl_wait_acquire": PRESENT_HOOKS["dt_present_wait_acquire"][1],
            "dt_sdl_allowed_frames": SDL_ALLOWED_FRAMES_SLOT,
            "dt_stock_wait_swapchain": WAIT_SWAPCHAIN_CALLS[0][1],
            "dt_stock_post": POST,
            "dt_jitter_continue": JITTER_SITE + 7,
            **{f"dt_slot_{name}": slot for _, name, slot in RIGID_HOOKS.values()},
            **{name: site + len(sig) for site, sig, name in TOW_HOOKS.values()},
            **SDL_COMPUTE,
            **SDL_WAIT,
            **RIGID_REPLAY_SDL,
            **NGX_IMPORTS,
            **TEMPORAL_CONTROL_SYMBOLS,
        }

        layout = work / "dlss.ld"
        layout.write_text(
            f"SECTIONS {{ . = {BASE + code:#x}; "
            ".text : { *(.text .text.* .rodata .rodata.*) } "
            ".unexpected : { *(.data .data.* .bss .bss.* .got .got.*) } "
            "ASSERT(SIZEOF(.unexpected) == 0, \"Hook image contains unrelocated data\") "
            "/DISCARD/ : { *(.comment .note.GNU-stack) } }\n",
            encoding="utf-8",
        )
        linked = work / "dlss.elf"
        image = work / "dlss.bin"
        subprocess.run(
            ["ld", "-e", "dt_capture_view", "-T", str(layout),
             *(f"--defsym={name}={value:#x}" for name, value in symbols.items()),
             "-o", str(linked), *map(str, objects)],
            check=True,
        )
        nm_out = subprocess.run(["nm", "--defined-only", str(linked)], check=True, text=True, capture_output=True)
        resolved = {name: int(addr, 16) for addr, _, name in map(str.split, nm_out.stdout.splitlines())}

        # Patch jitter entry and rigid mesh view jitter fix.
        exe[JITTER_OFFSET:JITTER_OFFSET + 7] = (
            b"\xe9" + struct.pack("<i", resolved["dt_jitter_view"] - JITTER_SITE - 5) + b"\x90\x90"
        )
        exe[RIGID_VIEW_OFFSET:RIGID_VIEW_OFFSET + len(RIGID_VIEW_JITTERED)] = RIGID_VIEW_JITTERED

        # Patch SDL present / swapchain thunks.
        for name, (site, slot) in PRESENT_HOOKS.items():
            offset = site - BASE - 0x1000 + 0x400
            expected = b"\x48\xff\x25" + struct.pack("<i", slot - site - 7)
            if exe[offset:offset + 7] != expected:
                raise ValueError(f"Unexpected SDL thunk at {site:#x}")
            exe[offset:offset + 7] = b"\xe9" + struct.pack("<i", resolved[name] - site - 5) + b"\x90\x90"

        # Patch Graphics UI and TOML settings hooks.
        for name, site, expected in TEMPORAL_CONTROL_JUMPS:
            offset = site - BASE - 0x1000 + 0x400
            if exe[offset:offset + len(expected)] != expected:
                raise ValueError(f"Unexpected stock upscaler site at {site:#x}")
            branch = b"\xe9" + struct.pack("<i", resolved[name] - site - 5)
            exe[offset:offset + len(expected)] = branch.ljust(len(expected), b"\x90")
        for name, site, stock in TEMPORAL_CONTROL_CALLS:
            offset = site - BASE - 0x1000 + 0x400
            expected = b"\xe8" + struct.pack("<i", stock - site - 5)
            if exe[offset:offset + 5] != expected:
                raise ValueError(f"Unexpected stock settings call at {site:#x}")
            struct.pack_into("<i", exe, offset + 1, resolved[name] - site - 5)
        for ws_site, ws_stock in WAIT_SWAPCHAIN_CALLS:
            ws_off = ws_site - BASE - 0x1000 + 0x400
            if exe[ws_off:ws_off + 5] != b"\xe8" + struct.pack("<i", ws_stock - ws_site - 5):
                raise ValueError(f"Unexpected wait-swapchain call at {ws_site:#x}")
            struct.pack_into("<i", exe, ws_off + 1, resolved["dt_present_wait_swapchain"] - ws_site - 5)

        # Patch rigid & skinned draw tracking hooks for motion replay.
        for site in DRAW_SITES:
            offset = site - BASE - 0x1000 + 0x400
            if exe[offset:offset + 5] != b"\xe8" + struct.pack("<i", MESH_DRAW - site - 5):
                raise ValueError(f"Unexpected main scene mesh draw at {site:#x}")
            struct.pack_into("<i", exe, offset + 1, resolved["dt_track_mesh"] - site - 5)
        for name, (site, _, slot) in RIGID_HOOKS.items():
            offset = site - BASE - 0x1000 + 0x400
            expected = b"\x48\xff\x25" + struct.pack("<i", slot - site - 7)
            if exe[offset:offset + 7] != expected:
                raise ValueError(f"Unexpected SDL draw thunk at {site:#x}")
            exe[offset:offset + 7] = b"\xe9" + struct.pack("<i", resolved[name] - site - 5) + b"\x90\x90"
        for sites, hook in ((RIGID_UNIFORMS, "dt_upload_rigid"), (SKIN_UNIFORMS, "dt_upload_skin")):
            for site in sites:
                offset = site - BASE - 0x1000 + 0x400
                if exe[offset:offset + 5] != b"\xe8" + struct.pack("<i", VERTEX_UNIFORM - site - 5):
                    raise ValueError(f"Unexpected mesh uniform upload at {site:#x}")
                struct.pack_into("<i", exe, offset + 1, resolved[hook] - site - 5)
        for name, (site, signature, _) in TOW_HOOKS.items():
            offset = site - BASE - 0x1000 + 0x400
            if exe[offset:offset + len(signature)] != signature:
                raise ValueError(f"Unexpected tow draw loop at {site:#x}")
            branch = b"\xe9" + struct.pack("<i", resolved[name] - site - 5)
            exe[offset:offset + len(signature)] = branch.ljust(len(signature), b"\x90")

        subprocess.run(["objcopy", "-O", "binary", "-j", ".text", str(linked), str(image)], check=True)
        if append_section(exe, b".dtprobe", image.read_bytes(), 0x60000020) != code:
            raise ValueError("Unexpected hook section placement")

    struct.pack_into("<i", exe, SITE_OFFSET + 1, BASE + code - SITE - 5)
    patched_bytes = bytes(exe)
    output_exe.parent.mkdir(parents=True, exist_ok=True)
    output_exe.write_bytes(patched_bytes)
    return stock_bytes, patched_bytes


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("stock_exe", type=Path, help="Path to stock Dirt Town build 27140130 dirttown.exe")
    parser.add_argument("--out-exe", type=Path, help="Write the patched executable here")
    parser.add_argument("--out-patch", type=Path, help="Write the distributable dlss.patch here")
    parser.add_argument("--dxc", type=Path, help="Path to DXC compiler binary (compiles motion HLSL shaders)")
    parser.add_argument("--shader-dir", type=Path, help="Directory with precompiled camera/rigid/skin DXIL shaders")
    parser.add_argument("--preset", choices=sorted(DLSS_PRESETS), default="m", help="Default DLSS preset hint")
    parser.add_argument("--raw-bss", action="store_true", help="Store zeroed .dtview bytes on disk instead of virtual BSS")
    args = parser.parse_args()

    if not args.out_exe and not args.out_patch:
        parser.error("Specify --out-exe and/or --out-patch")
    if not args.dxc and not args.shader_dir:
        parser.error("Specify --dxc /path/to/dxc or --shader-dir /path/to/dxil")

    with tempfile.TemporaryDirectory(prefix="dt-dlss-build-") as td:
        work = Path(td)
        if args.dxc:
            shaders = compile_motion_shaders(args.dxc.expanduser().resolve(), work, Path(__file__).resolve().parent / "src")
        else:
            sd = args.shader_dir.expanduser().resolve()
            shaders = {
                "camera": sd / "camera-motion.dxil",
                "rigid_vs": sd / "rigid-vs.dxil",
                "rigid_ps": sd / "rigid-ps.dxil",
                "skin_vs": sd / "skin-motion.dxil",
            }
        exe_out = args.out_exe.expanduser().resolve() if args.out_exe else work / "dirttown-dlss.exe"
        stock_bytes, patched_bytes = build_dlss_exe(
            args.stock_exe.expanduser().resolve(),
            exe_out,
            shaders["camera"],
            shaders["rigid_vs"],
            shaders["rigid_ps"],
            shaders["skin_vs"],
            dlss_preset=args.preset,
            virtual_bss=not args.raw_bss,
        )
        if args.out_patch:
            payload = build_payload(stock_bytes, patched_bytes, DLSS_MAGIC)
            patch_out = args.out_patch.expanduser().resolve()
            patch_out.parent.mkdir(parents=True, exist_ok=True)
            patch_out.write_bytes(payload)
            print(f"Wrote {patch_out} ({len(payload)} bytes)")
        if args.out_exe:
            print(f"Wrote {exe_out} ({len(patched_bytes)} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
