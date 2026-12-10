"""Zero-dependency Win32 native file drag-and-drop bridge for tkinter windows.

Subclasses the top-level Tk HWND via SetWindowLongPtrW (32-bit fallback:
SetWindowLongW) to receive Explorer WM_DROPFILES drops without tkdnd or PySide6.
On non-Windows platforms, install_tk_file_drop() is a clean no-op returning None.
"""

from __future__ import annotations

from collections.abc import Callable
import ctypes
from ctypes import wintypes
from dataclasses import dataclass
from pathlib import Path
import sys
from typing import Any

WM_DROPFILES = 0x0233
GWLP_WNDPROC = -4
MAX_DROP_FILES = 256
MAX_DROP_PATH_CHARS = 4096

# Win32 LRESULT is signed pointer-width (LONG_PTR); ctypes.wintypes omits it.
# ctypes.wintypes.HDROP was added in Python 3.13+; fall back to HANDLE on 3.10-3.12
# (Win32 DECLARE_HANDLE(HDROP) is identical to HANDLE / c_void_p).
LRESULT = ctypes.c_ssize_t
HDROP = getattr(wintypes, "HDROP", wintypes.HANDLE)


@dataclass
class _HookState:
    hwnd: int
    callback: Any
    prev_wndproc: int
    active: bool = True
    uninstall: Callable[[], None] | None = None


# Module-level strong references keep WNDPROC thunks alive for the lifetime of
# each hooked HWND so Python GC can never collect a callback while Win32 holds it.
_ACTIVE_HOOKS: dict[int, _HookState] = {}


def is_supported() -> bool:
    """Return True when running on native Windows where Win32 WM_DROPFILES is available."""
    return sys.platform == "win32"


def _load_win32_apis() -> tuple[Any, Any]:
    """Load dedicated user32 and shell32 DLL handles so prototypes stay isolated."""
    win_dll = getattr(ctypes, "WinDLL", None)
    if win_dll is not None:
        return win_dll("user32", use_last_error=True), win_dll("shell32", use_last_error=True)
    windll = getattr(ctypes, "windll", None)
    if windll is not None:
        return windll.user32, windll.shell32
    raise RuntimeError("Win32 ctypes DLL loader is unavailable on this platform")


def _get_wndproc_factory() -> Any:
    """Return the stdcall WNDPROC ctypes callback factory."""
    winfunctype = getattr(ctypes, "WINFUNCTYPE", None)
    if winfunctype is None:
        raise RuntimeError("ctypes.WINFUNCTYPE is unavailable on this platform")
    return winfunctype(
        LRESULT,
        wintypes.HWND,
        wintypes.UINT,
        wintypes.WPARAM,
        wintypes.LPARAM,
    )


def _configure_shell32(shell32: Any) -> None:
    """Configure 64-bit-safe prototypes on shell32 drag-and-drop entry points."""
    shell32.DragAcceptFiles.argtypes = [wintypes.HWND, wintypes.BOOL]
    shell32.DragAcceptFiles.restype = None

    shell32.DragQueryFileW.argtypes = [HDROP, wintypes.UINT, wintypes.LPWSTR, wintypes.UINT]
    shell32.DragQueryFileW.restype = wintypes.UINT

    shell32.DragFinish.argtypes = [HDROP]
    shell32.DragFinish.restype = None


def _configure_user32(user32: Any) -> Any:
    """Configure 64-bit-safe prototypes on user32 window-subclassing entry points."""
    user32.GetParent.argtypes = [wintypes.HWND]
    user32.GetParent.restype = wintypes.HWND

    # On 64-bit Windows SetWindowLongPtrW preserves the full 64-bit WNDPROC pointer;
    # 32-bit user32.dll only exports SetWindowLongW. c_void_p is pointer-sized on
    # both architectures and accepts WINFUNCTYPE callbacks as well as integer handles.
    set_window_long = getattr(user32, "SetWindowLongPtrW", None)
    if set_window_long is None:
        set_window_long = user32.SetWindowLongW
    set_window_long.argtypes = [wintypes.HWND, wintypes.INT, ctypes.c_void_p]
    set_window_long.restype = ctypes.c_void_p

    user32.CallWindowProcW.argtypes = [
        ctypes.c_void_p,
        wintypes.HWND,
        wintypes.UINT,
        wintypes.WPARAM,
        wintypes.LPARAM,
    ]
    user32.CallWindowProcW.restype = LRESULT
    return set_window_long


def extract_drop_paths(hdrop: int, *, shell32: Any = None) -> list[Path]:
    """Read dropped filesystem paths from a Win32 HDROP handle and always call DragFinish."""
    if not hdrop:
        return []
    if shell32 is None:
        _, shell32 = _load_win32_apis()
        _configure_shell32(shell32)

    paths: list[Path] = []
    try:
        raw_count = int(shell32.DragQueryFileW(hdrop, 0xFFFFFFFF, None, 0) or 0)
        count = max(0, min(raw_count, MAX_DROP_FILES))
        for index in range(count):
            raw_len = int(shell32.DragQueryFileW(hdrop, index, None, 0) or 0)
            if raw_len <= 0:
                continue
            length = min(raw_len, MAX_DROP_PATH_CHARS)
            buf = ctypes.create_unicode_buffer(length + 1)
            written = int(shell32.DragQueryFileW(hdrop, index, buf, length + 1) or 0)
            if written <= 0:
                continue
            text = buf.value
            if text:
                paths.append(Path(text))
    finally:
        shell32.DragFinish(hdrop)
    return paths


def install_tk_file_drop(
    root: Any,
    on_files: Callable[[list[Path]], None],
) -> Callable[[], None] | None:
    """Install a native Win32 WM_DROPFILES bridge on a tkinter root window.

    Returns an idempotent uninstall() callable on success, or None when unsupported
    or if Win32 setup fails (always fails closed without raising).
    """
    if not is_supported():
        return None

    try:
        update_idletasks = getattr(root, "update_idletasks", None)
        if callable(update_idletasks):
            update_idletasks()

        raw_hwnd = int(root.winfo_id())
        if not raw_hwnd:
            return None

        user32, shell32 = _load_win32_apis()
        set_window_long = _configure_user32(user32)
        _configure_shell32(shell32)
        wndproc_type = _get_wndproc_factory()

        parent_hwnd = user32.GetParent(raw_hwnd)
        hwnd = int(parent_hwnd) if parent_hwnd else raw_hwnd
        if not hwnd:
            return None

        existing = _ACTIVE_HOOKS.get(hwnd)
        if existing is not None and existing.uninstall is not None:
            existing.uninstall()

        state = _HookState(hwnd=hwnd, callback=None, prev_wndproc=0, active=True)

        def _wndproc(h: int, msg: int, wparam: int, lparam: int) -> int:
            if msg == WM_DROPFILES:
                try:
                    paths = extract_drop_paths(int(wparam or 0), shell32=shell32)
                except Exception:
                    paths = []
                if paths:
                    # Marshal onto Tk's main loop so modal dialogs never run inside WndProc.
                    try:
                        root.after(0, lambda dropped=paths: on_files(dropped))
                    except Exception:
                        pass
                # Never forward WM_DROPFILES after DragFinish has freed the HDROP handle.
                return 0
            prev = state.prev_wndproc
            if prev:
                return int(user32.CallWindowProcW(prev, h, msg, wparam, lparam) or 0)
            return 0

        callback = wndproc_type(_wndproc)
        state.callback = callback

        shell32.DragAcceptFiles(hwnd, True)
        try:
            prev_raw = set_window_long(hwnd, GWLP_WNDPROC, callback)
        except Exception:
            try:
                shell32.DragAcceptFiles(hwnd, False)
            except Exception:
                pass
            return None

        prev_wndproc = int(prev_raw or 0)
        if not prev_wndproc:
            try:
                shell32.DragAcceptFiles(hwnd, False)
            except Exception:
                pass
            return None

        state.prev_wndproc = prev_wndproc

        def uninstall() -> None:
            if not state.active:
                return
            state.active = False
            try:
                if state.prev_wndproc:
                    set_window_long(hwnd, GWLP_WNDPROC, state.prev_wndproc)
            except Exception:
                pass
            try:
                shell32.DragAcceptFiles(hwnd, False)
            except Exception:
                pass
            if _ACTIVE_HOOKS.get(hwnd) is state:
                _ACTIVE_HOOKS.pop(hwnd, None)
            try:
                if getattr(root, "_dt_win_dnd_state", None) is state:
                    delattr(root, "_dt_win_dnd_state")
            except Exception:
                pass

        state.uninstall = uninstall
        _ACTIVE_HOOKS[hwnd] = state
        try:
            setattr(root, "_dt_win_dnd_state", state)
        except Exception:
            pass

        bind_fn = getattr(root, "bind", None)
        if callable(bind_fn):
            def _on_destroy(event: Any = None) -> None:
                if event is None or getattr(event, "widget", None) is root:
                    uninstall()

            bind_fn("<Destroy>", _on_destroy, add="+")

        return uninstall
    except Exception:
        return None
