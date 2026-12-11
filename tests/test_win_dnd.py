"""Unit tests for the Win32 tkinter file drag-and-drop bridge and portable launcher."""

from __future__ import annotations

import ctypes
from ctypes import wintypes
import importlib.util
import io
from pathlib import Path
import struct
import sys
import tarfile
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch
import zipfile

ROOT = Path(__file__).resolve().parents[1]
if str(ROOT / "loader") not in sys.path:
    sys.path.insert(0, str(ROOT / "loader"))

from verify import KNOWN_STOCK_BUILDS  # noqa: E402
import win_dnd  # noqa: E402


def _load_script(mod_name: str, rel_path: str):
    spec = importlib.util.spec_from_file_location(mod_name, ROOT / rel_path)
    assert spec and spec.loader
    mod = importlib.util.module_from_spec(spec)
    sys.modules[mod_name] = mod
    spec.loader.exec_module(mod)
    return mod


def _make_synthetic_win64_dll(tag: bytes = b"DT_WIN_DND_TEST") -> bytes:
    buf = bytearray(0x200)
    buf[0:2] = b"MZ"
    pe_off = 0x80
    struct.pack_into("<I", buf, 0x3C, pe_off)
    buf[pe_off:pe_off + 4] = b"PE\0\0"
    struct.pack_into("<HHIIIHH", buf, pe_off + 4, 0x8664, 0, 0, 0, 0, 0xF0, 0x2022)
    struct.pack_into("<H", buf, pe_off + 24, 0x20B)
    buf[0x1C0:0x1C0 + len(tag)] = tag
    return bytes(buf)


class _MockWinFunc:
    """Callable Win32 entry-point stub that records ctypes argtypes/restype and calls."""

    def __init__(self, handler):
        self._handler = handler
        self.argtypes = None
        self.restype = None
        self.calls: list[tuple] = []

    def __call__(self, *args):
        self.calls.append(args)
        return self._handler(*args)


class _MockShell32:
    """Simulates shell32.DragAcceptFiles, DragQueryFileW, and DragFinish."""

    def __init__(
        self,
        drops: dict[int, list[str]] | None = None,
        *,
        reported_count: int | None = None,
        reported_lengths: dict[int, int] | None = None,
        fail_on_index: int | None = None,
        fail_on_count: bool = False,
        zero_write_indices: set[int] | None = None,
    ) -> None:
        self.drops: dict[int, list[str]] = dict(drops or {})
        self.reported_count = reported_count
        self.reported_lengths = dict(reported_lengths or {})
        self.fail_on_index = fail_on_index
        self.fail_on_count = fail_on_count
        self.zero_write_indices = set(zero_write_indices or ())
        self.accepted: list[tuple[int, bool]] = []
        self.finished: list[int] = []
        self.buffer_sizes: list[tuple[int, int]] = []

        self.DragAcceptFiles = _MockWinFunc(self._drag_accept_files)
        self.DragQueryFileW = _MockWinFunc(self._drag_query_file_w)
        self.DragFinish = _MockWinFunc(self._drag_finish)

    def _drag_accept_files(self, hwnd: int, accept: bool) -> None:
        self.accepted.append((int(hwnd), bool(accept)))

    def _drag_query_file_w(self, hdrop: int, index: int, buf, cch: int) -> int:
        items = self.drops.get(int(hdrop), [])
        if index == 0xFFFFFFFF:
            if self.fail_on_count:
                raise RuntimeError("DragQueryFileW count failure")
            if self.reported_count is not None:
                return self.reported_count
            return len(items)
        if self.fail_on_index is not None and index == self.fail_on_index:
            raise RuntimeError(f"DragQueryFileW failed at index {index}")
        text = items[index] if index < len(items) else ""
        if buf is None:
            if index in self.reported_lengths:
                return self.reported_lengths[index]
            return len(text)
        self.buffer_sizes.append((index, int(cch)))
        if index in self.zero_write_indices:
            return 0
        max_chars = max(0, int(cch) - 1)
        clipped = text[:max_chars]
        buf.value = clipped
        return len(clipped)

    def _drag_finish(self, hdrop: int) -> None:
        self.finished.append(int(hdrop))


class _MockUser32:
    """Simulates user32.GetParent, SetWindowLongPtrW/SetWindowLongW, and CallWindowProcW."""

    def __init__(
        self,
        *,
        parent_map: dict[int, int] | None = None,
        initial_wndproc: int = 0x7FF800123450,
        use_32bit_only: bool = False,
        fail_set_wndproc: bool = False,
        call_result: int = 42,
    ) -> None:
        self.parent_map = dict(parent_map or {})
        self.current_wndproc: dict[int, object] = {}
        self.initial_wndproc = initial_wndproc
        self.fail_set_wndproc = fail_set_wndproc
        self.call_result = call_result
        self.forwarded_calls: list[tuple[int, int, int, int, int]] = []

        self.GetParent = _MockWinFunc(self._get_parent)
        self.CallWindowProcW = _MockWinFunc(self._call_window_proc)
        set_fn = _MockWinFunc(self._set_window_long)
        if use_32bit_only:
            self.SetWindowLongW = set_fn
        else:
            self.SetWindowLongPtrW = set_fn

    def _get_parent(self, hwnd: int) -> int:
        return self.parent_map.get(int(hwnd), 0)

    def _set_window_long(self, hwnd: int, index: int, new_proc):
        assert index == win_dnd.GWLP_WNDPROC
        if self.fail_set_wndproc:
            return 0
        prev = self.current_wndproc.get(int(hwnd), self.initial_wndproc)
        self.current_wndproc[int(hwnd)] = new_proc
        return prev

    def _call_window_proc(self, prev_proc: int, hwnd: int, msg: int, wparam: int, lparam: int) -> int:
        self.forwarded_calls.append((int(prev_proc), int(hwnd), int(msg), int(wparam), int(lparam)))
        return self.call_result


class _FakeTkRoot:
    """Minimal tkinter root double tracking update_idletasks, after, and <Destroy> bindings."""

    def __init__(self, hwnd: int = 0x10010) -> None:
        self._hwnd = hwnd
        self.updated = 0
        self.after_calls: list[tuple[int, object]] = []
        self.bindings: list[tuple[str, object, str | None]] = []

    def update_idletasks(self) -> None:
        self.updated += 1

    def winfo_id(self) -> int:
        return self._hwnd

    def after(self, delay_ms: int, callback) -> None:
        self.after_calls.append((delay_ms, callback))

    def bind(self, sequence: str, callback, add: str | None = None) -> None:
        self.bindings.append((sequence, callback, add))


class TestWinDnd(unittest.TestCase):
    def tearDown(self) -> None:
        win_dnd._ACTIVE_HOOKS.clear()

    def test_is_supported_matches_platform(self) -> None:
        with patch.object(win_dnd.sys, "platform", "win32"):
            self.assertTrue(win_dnd.is_supported())
        with patch.object(win_dnd.sys, "platform", "linux"):
            self.assertFalse(win_dnd.is_supported())
        with patch.object(win_dnd.sys, "platform", "darwin"):
            self.assertFalse(win_dnd.is_supported())

    def test_extract_drop_paths_multi_file_and_unicode_spaces(self) -> None:
        dropped = [
            r"C:\Games\Player One\Downloads\My Mod (v2).zip",
            r"C:\Tools\Jöhn Doe\Co-op Packs\weekend_pack.dtpreset.json",
            r"D:\Mods\日本語フォルダ\heavy shaders.ZIP",
        ]
        shell32 = _MockShell32({0xCAFE: dropped})

        paths = win_dnd.extract_drop_paths(0xCAFE, shell32=shell32)

        self.assertEqual(paths, [Path(p) for p in dropped])
        self.assertEqual(shell32.finished, [0xCAFE])

    def test_extract_drop_paths_empty_and_null_handle(self) -> None:
        shell32 = _MockShell32({0x1111: []})
        self.assertEqual(win_dnd.extract_drop_paths(0x1111, shell32=shell32), [])
        self.assertEqual(shell32.finished, [0x1111])

        self.assertEqual(win_dnd.extract_drop_paths(0, shell32=shell32), [])
        self.assertEqual(shell32.finished, [0x1111])

    def test_extract_drop_paths_clamps_file_count_and_path_length(self) -> None:
        oversized_total = win_dnd.MAX_DROP_FILES + 40
        items = [f"C:\\Mods\\mod_{i}.zip" for i in range(oversized_total)]
        shell32 = _MockShell32({0x2222: items}, reported_count=oversized_total)

        paths = win_dnd.extract_drop_paths(0x2222, shell32=shell32)
        self.assertEqual(len(paths), win_dnd.MAX_DROP_FILES)
        self.assertEqual(paths[0], Path(items[0]))
        self.assertEqual(paths[-1], Path(items[win_dnd.MAX_DROP_FILES - 1]))
        self.assertEqual(shell32.finished, [0x2222])

        huge_path = "C:\\" + ("a" * (win_dnd.MAX_DROP_PATH_CHARS + 500))
        shell32_long = _MockShell32(
            {0x3333: [huge_path]},
            reported_lengths={0: len(huge_path)},
        )
        long_paths = win_dnd.extract_drop_paths(0x3333, shell32=shell32_long)
        self.assertEqual(len(long_paths), 1)
        self.assertEqual(len(str(long_paths[0])), win_dnd.MAX_DROP_PATH_CHARS)
        self.assertEqual(shell32_long.buffer_sizes, [(0, win_dnd.MAX_DROP_PATH_CHARS + 1)])
        self.assertEqual(shell32_long.finished, [0x3333])

    def test_extract_drop_paths_skips_empty_or_failed_entries_and_always_finishes(self) -> None:
        shell32_skip = _MockShell32(
            {0x4444: ["", "C:\\Mods\\good.zip", "C:\\Mods\\zero_write.zip"]},
            zero_write_indices={2},
        )
        self.assertEqual(
            win_dnd.extract_drop_paths(0x4444, shell32=shell32_skip),
            [Path("C:\\Mods\\good.zip")],
        )
        self.assertEqual(shell32_skip.finished, [0x4444])

        shell32_err_count = _MockShell32({0x5555: ["C:\\a.zip"]}, fail_on_count=True)
        with self.assertRaises(RuntimeError):
            win_dnd.extract_drop_paths(0x5555, shell32=shell32_err_count)
        self.assertEqual(shell32_err_count.finished, [0x5555])

        shell32_err_item = _MockShell32({0x6666: ["C:\\a.zip", "C:\\b.zip"]}, fail_on_index=1)
        with self.assertRaises(RuntimeError):
            win_dnd.extract_drop_paths(0x6666, shell32=shell32_err_item)
        self.assertEqual(shell32_err_item.finished, [0x6666])

    def test_install_tk_file_drop_noop_on_non_windows(self) -> None:
        root = _FakeTkRoot()
        with patch.object(win_dnd.sys, "platform", "linux"):
            result = win_dnd.install_tk_file_drop(root, lambda _paths: None)
        self.assertIsNone(result)
        self.assertEqual(root.updated, 0)
        self.assertEqual(root.bindings, [])
        self.assertEqual(win_dnd._ACTIVE_HOOKS, {})

    def test_install_tk_file_drop_full_win32_lifecycle_and_idempotent_uninstall(self) -> None:
        child_hwnd = 0x10010
        top_hwnd = 0x20020
        prev_proc = 0x7FF800AA5500
        root = _FakeTkRoot(hwnd=child_hwnd)
        user32 = _MockUser32(parent_map={child_hwnd: top_hwnd}, initial_wndproc=prev_proc, call_result=99)
        shell32 = _MockShell32({
            0xD001: [r"C:\Downloads\pack.zip", r"C:\Downloads\coop.dtpreset.json"],
            0xD002: [],
        })
        received: list[list[Path]] = []

        # Identity factory lets us invoke the installed WNDPROC thunk directly on Linux and Windows.
        with (
            patch.object(win_dnd.sys, "platform", "win32"),
            patch.object(win_dnd, "_load_win32_apis", return_value=(user32, shell32)),
            patch.object(win_dnd, "_get_wndproc_factory", return_value=lambda fn: fn),
        ):
            uninstall = win_dnd.install_tk_file_drop(root, received.append)

        self.assertIsNotNone(uninstall)
        assert uninstall is not None
        self.assertEqual(root.updated, 1)

        # Verify 64-bit-safe ctypes prototypes were configured.
        self.assertEqual(user32.GetParent.argtypes, [wintypes.HWND])
        self.assertEqual(user32.GetParent.restype, wintypes.HWND)
        self.assertEqual(user32.SetWindowLongPtrW.argtypes, [wintypes.HWND, wintypes.INT, ctypes.c_void_p])
        self.assertEqual(user32.SetWindowLongPtrW.restype, ctypes.c_void_p)
        self.assertEqual(
            user32.CallWindowProcW.argtypes,
            [ctypes.c_void_p, wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM],
        )
        self.assertEqual(user32.CallWindowProcW.restype, win_dnd.LRESULT)
        self.assertEqual(shell32.DragAcceptFiles.argtypes, [wintypes.HWND, wintypes.BOOL])
        self.assertIsNone(shell32.DragAcceptFiles.restype)
        self.assertEqual(
            shell32.DragQueryFileW.argtypes,
            [win_dnd.HDROP, wintypes.UINT, wintypes.LPWSTR, wintypes.UINT],
        )
        self.assertEqual(shell32.DragQueryFileW.restype, wintypes.UINT)
        self.assertEqual(shell32.DragFinish.argtypes, [win_dnd.HDROP])
        self.assertIsNone(shell32.DragFinish.restype)

        # Verify DragAcceptFiles(top_hwnd, True) and strong references held.
        self.assertEqual(shell32.accepted, [(top_hwnd, True)])
        self.assertIn(top_hwnd, win_dnd._ACTIVE_HOOKS)
        self.assertIs(getattr(root, "_dt_win_dnd_state"), win_dnd._ACTIVE_HOOKS[top_hwnd])

        # Dispatch WM_DROPFILES -> returns 0, schedules root.after(0, ...), finishes HDROP.
        wndproc = user32.current_wndproc[top_hwnd]
        self.assertEqual(wndproc(top_hwnd, win_dnd.WM_DROPFILES, 0xD001, 0), 0)
        self.assertEqual(shell32.finished, [0xD001])
        self.assertEqual(received, [])
        self.assertEqual(len(root.after_calls), 1)
        delay, scheduled = root.after_calls[0]
        self.assertEqual(delay, 0)
        scheduled()
        self.assertEqual(
            received,
            [[Path(r"C:\Downloads\pack.zip"), Path(r"C:\Downloads\coop.dtpreset.json")]],
        )

        # Empty WM_DROPFILES still finishes HDROP and returns 0 without scheduling after().
        self.assertEqual(wndproc(top_hwnd, win_dnd.WM_DROPFILES, 0xD002, 0), 0)
        self.assertEqual(shell32.finished, [0xD001, 0xD002])
        self.assertEqual(len(root.after_calls), 1)

        # Non-drop messages forward cleanly to CallWindowProcW with prev_wndproc,
        # preserving negative LRESULT values (e.g. HTTRANSPARENT = -1).
        self.assertEqual(wndproc(top_hwnd, 0x000F, 11, 22), 99)
        user32.call_result = -1
        self.assertEqual(wndproc(top_hwnd, 0x0084, 0, -5), -1)
        self.assertEqual(
            user32.forwarded_calls,
            [
                (prev_proc, top_hwnd, 0x000F, 11, 22),
                (prev_proc, top_hwnd, 0x0084, 0, -5),
            ],
        )

        # <Destroy> binding ignores child widgets and cleans up when event.widget is root.
        self.assertEqual(len(root.bindings), 1)
        seq, on_destroy, add_flag = root.bindings[0]
        self.assertEqual(seq, "<Destroy>")
        self.assertEqual(add_flag, "+")
        on_destroy(SimpleNamespace(widget=object()))
        self.assertIn(top_hwnd, win_dnd._ACTIVE_HOOKS)

        # First uninstall restores prev_wndproc, disables DragAcceptFiles, and clears refs.
        uninstall()
        self.assertEqual(user32.current_wndproc[top_hwnd], prev_proc)
        self.assertEqual(shell32.accepted, [(top_hwnd, True), (top_hwnd, False)])
        self.assertNotIn(top_hwnd, win_dnd._ACTIVE_HOOKS)
        self.assertFalse(hasattr(root, "_dt_win_dnd_state"))

        # Subsequent uninstall and <Destroy> callbacks are strict no-ops.
        set_call_count = len(user32.SetWindowLongPtrW.calls)
        uninstall()
        on_destroy(SimpleNamespace(widget=root))
        self.assertEqual(len(user32.SetWindowLongPtrW.calls), set_call_count)
        self.assertEqual(shell32.accepted, [(top_hwnd, True), (top_hwnd, False)])

    def test_install_tk_file_drop_destroy_event_and_32bit_fallback(self) -> None:
        hwnd = 0x30030
        prev_proc = 0x01020304
        root = _FakeTkRoot(hwnd=hwnd)
        # GetParent returns 0 -> falls back to root.winfo_id(); SetWindowLongW used when SetWindowLongPtrW absent.
        user32 = _MockUser32(parent_map={}, initial_wndproc=prev_proc, use_32bit_only=True)
        shell32 = _MockShell32()

        with (
            patch.object(win_dnd.sys, "platform", "win32"),
            patch.object(win_dnd, "_load_win32_apis", return_value=(user32, shell32)),
            patch.object(win_dnd, "_get_wndproc_factory", return_value=lambda fn: fn),
        ):
            uninstall = win_dnd.install_tk_file_drop(root, lambda _p: None)

        self.assertIsNotNone(uninstall)
        self.assertIn(hwnd, win_dnd._ACTIVE_HOOKS)
        self.assertEqual(shell32.accepted, [(hwnd, True)])

        _, on_destroy, _ = root.bindings[0]
        on_destroy(SimpleNamespace(widget=root))
        self.assertNotIn(hwnd, win_dnd._ACTIVE_HOOKS)
        self.assertEqual(user32.current_wndproc[hwnd], prev_proc)
        self.assertEqual(shell32.accepted, [(hwnd, True), (hwnd, False)])

    def test_install_tk_file_drop_fails_closed_on_win32_errors(self) -> None:
        root = _FakeTkRoot(hwnd=0x40040)
        user32 = _MockUser32(fail_set_wndproc=True)
        shell32 = _MockShell32()

        with (
            patch.object(win_dnd.sys, "platform", "win32"),
            patch.object(win_dnd, "_load_win32_apis", return_value=(user32, shell32)),
            patch.object(win_dnd, "_get_wndproc_factory", return_value=lambda fn: fn),
        ):
            self.assertIsNone(win_dnd.install_tk_file_drop(root, lambda _p: None))

        # DragAcceptFiles was rolled back cleanly and nothing leaked.
        self.assertEqual(shell32.accepted, [(0x40040, True), (0x40040, False)])
        self.assertEqual(win_dnd._ACTIVE_HOOKS, {})

        with (
            patch.object(win_dnd.sys, "platform", "win32"),
            patch.object(win_dnd, "_load_win32_apis", side_effect=OSError("no user32")),
        ):
            self.assertIsNone(win_dnd.install_tk_file_drop(root, lambda _p: None))

    def test_install_tk_file_drop_reinstall_and_wndproc_drop_error_resilience(self) -> None:
        hwnd = 0x50050
        prev_proc = 0x7FF800BB0000
        root = _FakeTkRoot(hwnd=hwnd)
        user32 = _MockUser32(initial_wndproc=prev_proc)
        shell32 = _MockShell32({0xE001: [r"C:\bad.zip"]}, fail_on_count=True)
        received: list[list[Path]] = []

        with (
            patch.object(win_dnd.sys, "platform", "win32"),
            patch.object(win_dnd, "_load_win32_apis", return_value=(user32, shell32)),
            patch.object(win_dnd, "_get_wndproc_factory", return_value=lambda fn: fn),
        ):
            u1 = win_dnd.install_tk_file_drop(root, received.append)
            u2 = win_dnd.install_tk_file_drop(root, received.append)

        self.assertIsNotNone(u1)
        self.assertIsNotNone(u2)
        assert u2 is not None
        # Re-installing cleanly uninstalled the first hook before installing the second.
        self.assertEqual(shell32.accepted, [(hwnd, True), (hwnd, False), (hwnd, True)])
        self.assertEqual(win_dnd._ACTIVE_HOOKS[hwnd].prev_wndproc, prev_proc)

        # Even if DragQueryFileW raises during WM_DROPFILES, WndProc finishes HDROP and returns 0.
        wndproc = user32.current_wndproc[hwnd]
        self.assertEqual(wndproc(hwnd, win_dnd.WM_DROPFILES, 0xE001, 0), 0)
        self.assertEqual(shell32.finished, [0xE001])
        self.assertEqual(root.after_calls, [])

        u2()
        self.assertEqual(user32.current_wndproc[hwnd], prev_proc)
        self.assertEqual(win_dnd._ACTIVE_HOOKS, {})


class TestPortableLauncherAndPackaging(unittest.TestCase):
    def test_portable_cmd_launcher_supports_gui_file_drop_and_cli_fallback(self) -> None:
        bwp = _load_script("dt_bwp_win_dnd_test", "scripts/build_windows_portable.py")
        raw = bwp.portable_cmd_launcher()
        self.assertIn(b"\r\n", raw)
        text = raw.decode("utf-8")

        self.assertIn("python\\pythonw.exe", text)
        self.assertIn("python\\python.exe", text)
        self.assertIn("--open %*", text)
        self.assertIn('"%~x1"==".zip"', text)
        self.assertIn('"%~x1"==".7z" goto open_gui', text)
        self.assertIn('"%~x1"==".rar" goto open_gui', text)
        self.assertIn('"%~x1"==".json"', text)
        self.assertIn('start "" "%~dp0python\\pythonw.exe" -I "%~dp0loader\\main.py"', text)
        self.assertIn('start "" "%~dp0python\\pythonw.exe" -I "%~dp0loader\\main.py" --open %*', text)
        self.assertIn('"%~dp0python\\python.exe" -I "%~dp0loader\\main.py" %*', text)
        self.assertIn("exit /b %errorlevel%", text)

        # Ensure dropped file paths containing unquoted ')' never hit a cmd.exe if (...) block bug.
        for line in text.splitlines():
            if "--open %*" in line:
                self.assertNotIn("(", line)
                self.assertNotIn(")", line)

    def test_win_dnd_is_packaged_in_portable_and_release_zips(self) -> None:
        bwp = _load_script("dt_bwp_win_dnd_pkg", "scripts/build_windows_portable.py")
        br = _load_script("dt_br_win_dnd_pkg", "scripts/build_release.py")

        bwp_src = (ROOT / "scripts/build_windows_portable.py").read_text(encoding="utf-8")
        br_src = (ROOT / "scripts/build_release.py").read_text(encoding="utf-8")
        self.assertIn('"win_dnd.py"', bwp_src)
        self.assertGreaterEqual(br_src.count('"win_dnd.py"'), 2)

        required_loader_files = {
            "loader/deployment_journal.py",
            "loader/install_inventory.py", "loader/library.py", "loader/package_check.py",
            "loader/archive_reader.py", "loader/native-hook-catalog.json", "loader/native_hooks.py",
            "loader/provider_paths.py",
            "loader/revisions.py", "loader/save_sets.py", "loader/updates.py", "loader/win_dnd.py",
            *(f"loader/{manifest}" for _, manifest in KNOWN_STOCK_BUILDS.values()),
        }

        with tempfile.TemporaryDirectory() as td:
            tmp = Path(td)
            host_dll = tmp / "version.dll"
            host_dll.write_bytes(_make_synthetic_win64_dll())

            # 1) Standard cross-platform loader ZIP includes loader/win_dnd.py.
            loader_zip = br.build_loader_zip(tmp / "out-loader", host_dll)
            with zipfile.ZipFile(loader_zip, "r") as zf:
                names = set(zf.namelist())
                self.assertLessEqual(required_loader_files, names)
                self.assertIn("loader/library.py", zf.read("SHA256SUMS").decode("utf-8"))
                self.assertIn("loader/native-hook-catalog.json", zf.read("SHA256SUMS").decode("utf-8"))
                self.assertIn("loader/provider_paths.py", zf.read("SHA256SUMS").decode("utf-8"))
                self.assertIn("loader/win_dnd.py", zf.read("SHA256SUMS").decode("utf-8"))

            # 2) All-in-one bundle ZIP includes loader/win_dnd.py.
            bundle_zip, _, _, _ = br.build_all_mods_bundle_zip(
                tmp / "out-bundle", host_dll, [], tmp / "work"
            )
            with zipfile.ZipFile(bundle_zip, "r") as zf:
                names = set(zf.namelist())
                self.assertLessEqual(required_loader_files, names)
                self.assertIn("loader/library.py", zf.read("SHA256SUMS").decode("utf-8"))
                self.assertIn("loader/native-hook-catalog.json", zf.read("SHA256SUMS").decode("utf-8"))
                self.assertIn("loader/provider_paths.py", zf.read("SHA256SUMS").decode("utf-8"))
                self.assertIn("loader/win_dnd.py", zf.read("SHA256SUMS").decode("utf-8"))

            # 3) Windows portable ZIP includes loader/win_dnd.py and updated Start Loader.cmd.
            tarball = tmp / "fake-python.tar.gz"
            with tarfile.open(tarball, "w:gz") as tf:
                for rel, payload in (
                    ("python/python.exe", b"FAKE_PY"),
                    ("python/pythonw.exe", b"FAKE_PYW"),
                    ("python/LICENSE.txt", b"PSF LICENSE\n"),
                    ("python/Lib/tkinter/__init__.py", b"# fake tk\n"),
                ):
                    info = tarfile.TarInfo(rel)
                    info.size = len(payload)
                    tf.addfile(info, io.BytesIO(payload))
            fake_lock = {
                "schema": 1,
                "native_members": ["python/python.exe", "python/pythonw.exe"],
                "exclude_prefixes": [],
                "exclude_extensions": [],
            }
            portable_zip = bwp.build_portable_zip(tarball, host_dll, fake_lock, tmp / "out-portable")
            with zipfile.ZipFile(portable_zip, "r") as zf:
                names = set(zf.namelist())
                self.assertLessEqual(required_loader_files, names)
                self.assertIn("loader/library.py", zf.read("SHA256SUMS").decode("utf-8"))
                self.assertIn("loader/native-hook-catalog.json", zf.read("SHA256SUMS").decode("utf-8"))
                self.assertIn("loader/provider_paths.py", zf.read("SHA256SUMS").decode("utf-8"))
                self.assertIn("loader/win_dnd.py", zf.read("SHA256SUMS").decode("utf-8"))
                cmd_text = zf.read("Start Loader.cmd").decode("utf-8")
                self.assertIn("--open %*", cmd_text)
                self.assertIn('"%~x1"==".zip"', cmd_text)
                self.assertIn('"%~x1"==".json"', cmd_text)


if __name__ == "__main__":
    unittest.main(verbosity=2)
