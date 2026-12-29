# This file is part of the dosbox-automation Project.
# License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
#
"""No memory of the engine is writable and executable at once (ada-v82o): the
dynamic core gives a code cache page write access while it compiles into it
and execute access afterwards, never both."""

import ctypes
import secrets
import sys
import time
from dataclasses import dataclass
from pathlib import Path

import pytest
from conftest import WORKSPACE, start_dosbox_instance


@dataclass(frozen=True, slots=True)
class Region:
    start: int
    size: int
    writable: bool
    executable: bool
    private: bool

    def __str__(self) -> str:
        access = ("w" if self.writable else "-") + ("x" if self.executable else "-")
        return f"{self.start:#x} {self.size} bytes {access}"


def _linux_regions(pid: int) -> list[Region]:
    regions = []
    for line in Path(f"/proc/{pid}/maps").read_text(encoding="utf-8").splitlines():
        fields = line.split(maxsplit=5)
        start, end = (int(part, 16) for part in fields[0].split("-"))
        perms = fields[1]
        regions.append(Region(start, end - start, "w" in perms, "x" in perms,
                              private=len(fields) < 6))
    return regions


def _windows_regions(pid: int) -> list[Region]:
    from ctypes import wintypes  # exists on Windows only

    class MemoryBasicInformation(ctypes.Structure):
        _fields_ = [
            ("BaseAddress", ctypes.c_void_p),
            ("AllocationBase", ctypes.c_void_p),
            ("AllocationProtect", wintypes.DWORD),
            ("PartitionId", wintypes.WORD),
            ("RegionSize", ctypes.c_size_t),
            ("State", wintypes.DWORD),
            ("Protect", wintypes.DWORD),
            ("Type", wintypes.DWORD),
        ]

    process_query_information = 0x0400
    mem_commit = 0x1000
    mem_private = 0x20000
    # PAGE_EXECUTE, _READ, _READWRITE, _WRITECOPY and the two writable data forms
    executable = {0x10, 0x20, 0x40, 0x80}
    writable = {0x04, 0x08, 0x40, 0x80}

    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.OpenProcess.restype = wintypes.HANDLE
    kernel32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
    kernel32.VirtualQueryEx.restype = ctypes.c_size_t
    kernel32.VirtualQueryEx.argtypes = [
        wintypes.HANDLE, ctypes.c_void_p,
        ctypes.POINTER(MemoryBasicInformation), ctypes.c_size_t,
    ]
    kernel32.CloseHandle.argtypes = [wintypes.HANDLE]

    handle = kernel32.OpenProcess(process_query_information, False, pid)
    if not handle:
        raise OSError(ctypes.get_last_error(), f"OpenProcess({pid}) failed")
    regions = []
    try:
        info = MemoryBasicInformation()
        address = 0
        while kernel32.VirtualQueryEx(handle, address, ctypes.byref(info), ctypes.sizeof(info)):
            if info.State == mem_commit:
                access = info.Protect & 0xFF
                regions.append(Region(address, info.RegionSize, access in writable,
                                      access in executable, info.Type == mem_private))
            address += info.RegionSize
    finally:
        kernel32.CloseHandle(handle)
    if not regions:
        raise OSError(f"VirtualQueryEx listed nothing for process {pid}")
    return regions


def _regions(pid: int) -> list[Region]:
    if sys.platform.startswith("linux"):
        return _linux_regions(pid)
    if sys.platform == "win32":
        return _windows_regions(pid)
    pytest.skip(f"no memory map reader for {sys.platform}")


def _writable_and_executable(regions: list[Region]) -> list[str]:
    return [str(r) for r in regions if r.writable and r.executable]


def _compiled_code_bytes(regions: list[Region]) -> int:
    return sum(r.size for r in regions if r.private and r.executable and not r.writable)


@pytest.fixture(scope="module")
def memory_maps():
    """The engine's memory map at the prompt and while a DOS program runs."""
    work = WORKSPACE / f"wx-{secrets.token_hex(4)}"
    instance = start_dosbox_instance(work, settings={"core": "dynamic"})
    try:
        client = instance.client
        client.wait_autoexec_done()
        at_prompt = _regions(instance.proc.pid)

        # XCOPY without arguments prints its help and waits at the first page.
        client.type_string("xcopy\n")
        deadline = time.monotonic() + 20
        while "press enter for more" not in client.screen_text().json()["text"]:
            assert time.monotonic() < deadline, "XCOPY never printed its help"
            time.sleep(0.2)
        yield at_prompt, _regions(instance.proc.pid)
    finally:
        instance.shutdown()


def test_nothing_is_writable_and_executable_at_the_prompt(memory_maps):
    at_prompt, _ = memory_maps
    assert _writable_and_executable(at_prompt) == []


def test_nothing_is_writable_and_executable_under_a_program(memory_maps):
    _, under_program = memory_maps
    assert _writable_and_executable(under_program) == []


def test_a_program_leaves_compiled_code_behind(memory_maps):
    """A program at work leaves more compiled code than the prompt does."""
    at_prompt, under_program = memory_maps
    assert _compiled_code_bytes(under_program) > _compiled_code_bytes(at_prompt)
