# This file is part of the dosbox-automation Project.
# License: GPL-2.0-or-later. Contact: dosbox-automation-project@trinity2k.net
#

import contextlib
import re
import time
from collections.abc import Iterator
from pathlib import Path

import requests

# The shell's prompt with nothing typed behind it, as in 'Z:\>'.
BARE_PROMPT = re.compile(r"[A-Za-z]:\\[^>]*>")

# What a wait polls through: the engine not up yet, or slow to answer.
NOT_ANSWERING = (requests.ConnectionError, requests.Timeout)


class DosboxClient:
    """Thin wrapper for the dosbox-automation REST API."""

    def __init__(self, base_url: str, token: str = "", timeout: float = 10.0):
        self.base_url = base_url.rstrip("/")
        self.timeout = timeout
        self.busy_deadline_s = 30.0
        self._wait_deadline: float | None = None
        self.session = requests.Session()
        self.session.headers["Host"] = "127.0.0.1"
        if token:
            self.session.headers["Authorization"] = f"Bearer {token}"

    def _url(self, path: str) -> str:
        return f"{self.base_url}{path}"

    @contextlib.contextmanager
    def _until(self, deadline: float) -> Iterator[None]:
        """Requests inside a wait end with the wait: resending and reading
        stop at its deadline, not at the client's own."""
        outer = self._wait_deadline
        self._wait_deadline = deadline if outer is None else min(outer, deadline)
        try:
            yield
        finally:
            self._wait_deadline = outer

    def _request_timeout(self) -> float:
        if self._wait_deadline is None:
            return self.timeout
        return max(0.05, min(self.timeout, self._wait_deadline - time.monotonic()))

    def _send(self, method: str, path: str, **kwargs) -> requests.Response:
        """Busy is 503 with Retry-After: the emulation thread never ran the
        command, so it goes again (ada-n0vh)."""
        deadline = time.monotonic() + self.busy_deadline_s
        if self._wait_deadline is not None:
            deadline = min(deadline, self._wait_deadline)
        while True:
            r = self.session.request(method, self._url(path),
                                     timeout=self._request_timeout(), **kwargs)
            retry_after = r.headers.get("Retry-After")
            if r.status_code != 503 or retry_after is None or time.monotonic() >= deadline:
                return r
            try:
                pause_s = float(retry_after)
            except ValueError:
                pause_s = 1.0
            time.sleep(min(max(pause_s, 0.0), 1.0))

    def _get(self, path: str, **kwargs) -> requests.Response:
        return self._send("GET", path, **kwargs)

    def _post(self, path: str, **kwargs) -> requests.Response:
        return self._send("POST", path, **kwargs)

    def _put(self, path: str, **kwargs) -> requests.Response:
        return self._send("PUT", path, **kwargs)

    # --- Status & Info ---

    def status(self) -> requests.Response:
        return self._get("/api/v1/status")

    def program_state(self) -> requests.Response:
        return self._get("/api/v1/program/state")

    def dosbox_info(self) -> requests.Response:
        return self._get("/api/v1/dosbox/info")

    # --- CPU ---

    def cpu_state(self) -> requests.Response:
        return self._get("/api/v1/cpu/state")

    def cpu_cycles(self) -> requests.Response:
        return self._get("/api/v1/cpu/cycles")

    def set_cpu_cycles(self, cycles: int) -> requests.Response:
        return self._put("/api/v1/cpu/cycles", json={"cycles": cycles})

    def set_cpu_cycles_raw(self, body: str) -> requests.Response:
        return self._put(
            "/api/v1/cpu/cycles",
            data=body,
            headers={"Content-Type": "application/json"},
        )

    # --- DOS ---

    def dos_internals(self) -> requests.Response:
        return self._get("/api/v1/dos/internals")

    # --- Input ---

    def input_sequence(self, events: list[dict]) -> requests.Response:
        return self._post("/api/v1/input/sequence", json={"events": events})

    def input_sequence_raw(self, body: str) -> requests.Response:
        return self._post(
            "/api/v1/input/sequence",
            data=body,
            headers={"Content-Type": "application/json"},
        )

    def press_key(self, key: str, pressed: bool = True) -> requests.Response:
        return self.input_sequence(
            [{"type": "key", "key": key, "pressed": pressed}]
        )

    def type_string(self, text: str, delay_ms: float = 80,
                    strict: bool = False) -> requests.Response:
        key_map = {c: f"KBD_{c}" for c in "abcdefghijklmnopqrstuvwxyz0123456789"}
        key_map[" "] = "KBD_space"
        key_map["\n"] = "KBD_enter"
        key_map["\r"] = "KBD_enter"
        key_map["\\"] = "KBD_backslash"
        key_map["."] = "KBD_period"
        key_map[","] = "KBD_comma"
        key_map["-"] = "KBD_minus"
        key_map["="] = "KBD_equals"
        key_map["/"] = "KBD_slash"
        key_map["'"] = "KBD_quote"
        key_map[";"] = "KBD_semicolon"
        key_map["["] = "KBD_leftbracket"
        key_map["]"] = "KBD_rightbracket"
        key_map["`"] = "KBD_grave"

        shifted = {
            ":": "KBD_semicolon",
            "!": "KBD_1",
            "@": "KBD_2",
            "#": "KBD_3",
            "$": "KBD_4",
            "%": "KBD_5",
            "^": "KBD_6",
            "&": "KBD_7",
            "*": "KBD_8",
            "(": "KBD_9",
            ")": "KBD_0",
            "_": "KBD_minus",
            "+": "KBD_equals",
            "?": "KBD_slash",
            "<": "KBD_comma",
            ">": "KBD_period",
            '"': "KBD_quote",
            "~": "KBD_grave",
            "{": "KBD_leftbracket",
            "}": "KBD_rightbracket",
            "|": "KBD_backslash",
        }

        if strict:
            missing = sorted({ch for ch in text
                              if ch not in shifted and ch.lower() not in key_map})
            if missing:
                raise ValueError(f"no key for {''.join(missing)!r}")

        events = []
        t = 0.0
        for ch in text:
            lower = ch.lower()
            need_shift = ch in shifted or (ch.isalpha() and ch.isupper())
            k = shifted.get(ch) or key_map.get(lower)
            if k:
                if need_shift:
                    events.append({"t": t, "type": "key", "key": "KBD_leftshift", "pressed": True})
                events.append({"t": t, "type": "key", "key": k, "pressed": True})
                events.append(
                    {"t": t + delay_ms / 2, "type": "key", "key": k, "pressed": False}
                )
                if need_shift:
                    events.append({
                        "t": t + delay_ms / 2,
                        "type": "key",
                        "key": "KBD_leftshift",
                        "pressed": False,
                    })
                t += delay_ms
        return self.input_sequence(events)

    # --- Recording ---

    def recording_start(self) -> requests.Response:
        return self._post("/api/v1/input/record/start")

    def recording_pause(self) -> requests.Response:
        return self._post("/api/v1/input/record/pause")

    def recording_stop(self) -> requests.Response:
        return self._post("/api/v1/input/record/stop")

    def recording_status(self) -> requests.Response:
        return self._get("/api/v1/input/record/status")

    # --- Video capture ---

    def capture_video_start(self, mode: str = "raw") -> requests.Response:
        return self._post("/api/v1/capture/video/start", json={"mode": mode})

    def capture_video_stop(self) -> requests.Response:
        return self._post("/api/v1/capture/video/stop")

    def capture_compression(self) -> requests.Response:
        return self._get("/api/v1/capture/video/compression")

    def capture_compression_set(self, **levels) -> requests.Response:
        return self._put("/api/v1/capture/video/compression", json=levels)

    def capture_compression_set_raw(self, body: dict) -> requests.Response:
        return self._put("/api/v1/capture/video/compression", json=body)

    # --- Video ---

    def frame(self, fmt: str = "jpeg", quality: int = 98,
              mode: str = "raw") -> requests.Response:
        params = {"format": fmt, "quality": str(quality), "mode": mode}
        return self._get("/api/v1/video/frame", params=params)

    def frame_info(self) -> requests.Response:
        return self._get("/api/v1/video/frame/info")

    def screen_text(self) -> requests.Response:
        return self._get("/api/v1/video/text")

    def capture_frame(self, path: Path, fmt: str = "jpeg") -> Path:
        r = self.frame(fmt=fmt)
        r.raise_for_status()
        path.write_bytes(r.content)
        return path

    # --- Drive ---

    def drive_swap(self, drive: str, image: str) -> requests.Response:
        return self._post("/api/v1/drive/swap", json={"drive": drive, "image": image})

    def drive_swap_raw(self, body: str) -> requests.Response:
        return self._post(
            "/api/v1/drive/swap",
            data=body,
            headers={"Content-Type": "application/json"},
        )

    # --- Mount Policy ---

    def mount_lock(self) -> requests.Response:
        return self._post("/api/v1/mount/lock")

    def mount_lock_status(self) -> requests.Response:
        return self._get("/api/v1/mount/lock")

    # --- Memory ---

    def memory_read(self, offset: int, length: int) -> requests.Response:
        return self._get(f"/api/v1/memory/{offset}/{length}")

    def memory_read_json(self, offset: int, length: int) -> requests.Response:
        return self._get(
            f"/api/v1/memory/{offset}/{length}",
            headers={"Accept": "application/json"},
        )

    def port_read(self, port: int, width: int = 1) -> requests.Response:
        return self._get("/api/v1/io/port",
                         params={"port": str(port), "width": str(width)})

    def port_write(self, port: int, value: int,
                   width: int = 1) -> requests.Response:
        return self._put("/api/v1/io/port",
                         json={"port": port, "value": value, "width": width})

    def memory_write(self, offset: int, data: bytes) -> requests.Response:
        return self._put(
            f"/api/v1/memory/{offset}",
            data=data,
            headers={"Content-Type": "application/octet-stream"},
        )

    def memory_allocate(
        self, size: int, area: str = "CONV", strategy: str = "BEST_FIT"
    ) -> requests.Response:
        return self._post(
            "/api/v1/memory/allocate",
            json={"size": size, "area": area, "strategy": strategy},
        )

    def memory_free(self, addr: int) -> requests.Response:
        return self._post("/api/v1/memory/free", json={"addr": addr})

    def memory_search(self, start: int, end: int, value: int,
                      width: int = 1) -> requests.Response:
        return self._post(
            "/api/v1/memory/search",
            json={"start": start, "end": end, "value": value, "width": width},
        )

    def memory_freeze(self, address: int, value: int,
                      width: int = 1) -> requests.Response:
        return self._post(
            "/api/v1/memory/freeze",
            json={"address": address, "value": value, "width": width},
        )

    def memory_freeze_clear(self) -> requests.Response:
        return self._send("DELETE", "/api/v1/memory/freeze")

    def memory_freeze_delete(self, **kwargs) -> requests.Response:
        return self._send("DELETE", "/api/v1/memory/freeze", **kwargs)

    # --- Control ---

    def shutdown(self) -> requests.Response:
        return self._post("/api/v1/control/shutdown")

    # --- Helpers ---

    def wait_ready(self, timeout: float = 10.0):
        """Ready means the webserver answers and the emulation thread
        serves a command. Until it does, a screen read answers 503 busy,
        which _send resends, so this waits for a 200."""
        deadline = time.monotonic() + timeout
        with self._until(deadline):
            while time.monotonic() < deadline:
                try:
                    if (self.status().status_code == 200
                            and self.screen_text().status_code == 200):
                        return
                except NOT_ANSWERING:
                    pass
                time.sleep(0.2)
        raise TimeoutError(f"DOSBox not ready after {timeout}s")

    def wait_program(self, name: str, timeout: float = 15.0):
        deadline = time.monotonic() + timeout
        with self._until(deadline):
            while time.monotonic() < deadline:
                r = self.program_state()
                if r.status_code == 200:
                    state = r.json()
                    if name.lower() in state.get("segment_name", "").lower():
                        return state
                time.sleep(0.5)
        raise TimeoutError(f"Program '{name}' not detected after {timeout}s")

    def wait_shell(self, timeout: float = 15.0):
        deadline = time.monotonic() + timeout
        with self._until(deadline):
            while time.monotonic() < deadline:
                r = self.program_state()
                if r.status_code == 200:
                    state = r.json()
                    if state.get("is_shell"):
                        return state
                time.sleep(0.5)
        raise TimeoutError(f"Shell not detected after {timeout}s")

    def wait_autoexec_done(self, timeout: float = 120.0) -> str:
        """is_shell stays true all through the autoexec, so the screen decides."""
        deadline = time.monotonic() + timeout
        text = ""
        seen = None
        with self._until(deadline):
            while time.monotonic() < deadline:
                done = None
                try:
                    status = self.status()
                    if status.status_code == 200 and "archive" not in status.json():
                        r = self.screen_text()
                        if r.status_code == 200:
                            text = r.json()["text"]
                            lines = [ln.rstrip() for ln in text.split("\n") if ln.strip()]
                            if lines and BARE_PROMPT.fullmatch(lines[-1]):
                                done = text
                except NOT_ANSWERING:
                    pass
                if done is not None and done == seen:
                    return done
                seen = done
                time.sleep(0.2)
        raise TimeoutError(f"autoexec not done after {timeout}s:\n{text}")

    def get_with_host(self, path: str, host: str) -> requests.Response:
        headers = {"Host": host}
        if "Authorization" in self.session.headers:
            headers["Authorization"] = self.session.headers["Authorization"]
        return self.session.get(
            self._url(path),
            timeout=self.timeout,
            headers=headers,
        )

    def get_without_token(self, path: str) -> requests.Response:
        headers = {"Host": "127.0.0.1"}
        return requests.get(
            self._url(path), timeout=self.timeout, headers=headers
        )

    # --- Lua Scripting ---

    def script_load(self, source: str, name: str = "test",
                    seed: int | None = None,
                    debug: bool = False) -> requests.Response:
        params = {"name": name}
        if seed is not None:
            params["seed"] = str(seed)
        if debug:
            params["debug"] = "true"
        return self._post(
            "/api/v1/script/load",
            params=params,
            data=source,
            headers={"Content-Type": "text/plain"},
        )

    def script_start(self) -> requests.Response:
        return self._post("/api/v1/script/start")

    def script_stop(self) -> requests.Response:
        return self._post("/api/v1/script/stop")

    def script_status(self) -> requests.Response:
        return self._get("/api/v1/script/status")

    def wait_script_done(self, timeout: float = 30.0) -> dict:
        deadline = time.monotonic() + timeout
        with self._until(deadline):
            while time.monotonic() < deadline:
                r = self.script_status()
                if r.status_code == 200:
                    data = r.json()
                    if data["state"] in ("completed", "error"):
                        return data
                time.sleep(0.2)
        # Stop the still-running script before giving up. A module-scoped
        # fixture is shared across tests, so a script left running would make
        # every later script_load return 400 "a script is already running" and
        # cascade failures through the rest of the file.
        try:
            self.script_stop()
        except requests.RequestException:
            pass
        raise TimeoutError(f"Script did not finish within {timeout}s")

    # --- Video Capture ---

    def capture_start(self) -> requests.Response:
        return self._post("/api/v1/capture/video/start")

    def capture_stop(self) -> requests.Response:
        return self._post("/api/v1/capture/video/stop")

    def capture_status(self) -> requests.Response:
        return self._get("/api/v1/capture/video/status")

    # --- Audio Capture ---

    def audio_capture_start(self, path: str = "") -> requests.Response:
        body = {"path": path} if path else {}
        return self._post("/api/v1/capture/audio/start", json=body)

    def audio_capture_stop(self) -> requests.Response:
        return self._post("/api/v1/capture/audio/stop")

    def audio_capture_status(self) -> requests.Response:
        return self._get("/api/v1/capture/audio/status")

    # --- Mixer ---

    def mixer_info(self) -> requests.Response:
        return self._get("/api/v1/mixer")

    def mixer_volume(self, left: int, right: int) -> requests.Response:
        return self._put("/api/v1/mixer/volume",
                         json={"left": left, "right": right})

    def mixer_mute(self) -> requests.Response:
        return self._post("/api/v1/mixer/mute")

    def mixer_unmute(self) -> requests.Response:
        return self._post("/api/v1/mixer/unmute")

    def mixer_channel_volume(self, name: str, left: int,
                             right: int) -> requests.Response:
        return self._put(f"/api/v1/mixer/channel/{name}",
                         json={"left": left, "right": right})
