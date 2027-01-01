"""Contract tests for the dosbox-automation webserver API.

Every endpoint is exercised against a live headless DOSBox instance.
These tests define the API contract — any failure after a rebase
indicates cherry-pick damage.
"""

import base64
import json
import struct
import time
from io import BytesIO
from pathlib import Path

import pytest
from PIL import Image

# ---------------------------------------------------------------------------
# Status & info endpoints
# ---------------------------------------------------------------------------

def test_dosbox_is_running(dosbox):
    r = dosbox.status()
    assert r.status_code == 200
    data = r.json()
    assert data["running"] is True


def test_status_shape(dosbox):
    r = dosbox.status()
    assert r.status_code == 200
    data = r.json()
    assert "running" in data
    assert "shutdown_requested" in data
    assert "is_booted" in data
    assert "program" in data
    assert "canonical_name" in data
    assert "is_shell" in data
    assert data["shutdown_requested"] is False
    assert data["is_shell"] is True


def test_status_has_no_archive_activity_when_idle(dosbox):
    # The field appears only while the archive helper works for a mount.
    data = dosbox.status().json()
    assert "archive" not in data


def test_program_state_at_shell(dosbox):
    r = dosbox.program_state()
    assert r.status_code == 200
    data = r.json()
    assert "segment_name" in data
    assert "canonical_name" in data
    assert "is_shell" in data
    assert "is_booted" in data
    assert data["is_shell"] is True


def test_dosbox_info(dosbox):
    r = dosbox.dosbox_info()
    assert r.status_code == 200
    data = r.json()
    assert "version" in data
    assert len(data["version"]) > 0
    assert "configHome" not in data
    assert "configWebserver" not in data


def test_dosbox_info_reports_binary_path(dosbox):
    r = dosbox.dosbox_info()
    assert r.status_code == 200
    data = r.json()
    assert "binary" in data
    binary = Path(data["binary"])
    assert binary.is_absolute()
    assert "dosbox" in binary.name
    # Not an AppImage run in the test environment
    assert "appimage" in data
    assert data["appimage"] is None


def test_dosbox_info_reports_features(dosbox):
    r = dosbox.dosbox_info()
    assert r.status_code == 200
    data = r.json()
    assert "features" in data
    features = data["features"]
    for key in ("memory", "input", "cpu_registers", "port_io", "freeze"):
        assert features.get(key) is True, f"{key} should be true"
    assert features["cpu_control"] is True
    assert features["debugger"] is False


# ---------------------------------------------------------------------------
# CPU & DOS internals
# ---------------------------------------------------------------------------

def test_cpu_state(dosbox):
    r = dosbox.cpu_state()
    assert r.status_code == 200
    data = r.json()
    regs = data["registers"]
    for name in ("eax", "ebx", "ecx", "edx", "esi", "edi", "esp", "ebp",
                 "eip", "flags", "cs", "ds", "es", "ss", "fs", "gs"):
        assert name in regs, f"Missing register: {name}"
        assert isinstance(regs[name], int)


def test_cpu_cycles_get_shape(dosbox):
    r = dosbox.cpu_cycles()
    assert r.status_code == 200
    data = r.json()
    for name in ("mode", "real_mode", "protected_mode", "protected_mode_auto",
                 "throttle", "current_max", "auto_adjust", "pmode"):
        assert name in data, f"Missing field: {name}"
    assert data["mode"] == "modern"
    assert data["current_max"] > 0


def test_cpu_cycles_put_roundtrip(dosbox):
    before = dosbox.cpu_cycles().json()

    r = dosbox.set_cpu_cycles(12345)
    assert r.status_code == 200
    assert r.json() == {"status": "ok", "cycles": 12345}

    after = dosbox.cpu_cycles().json()
    assert after["real_mode"] == 12345
    assert after["protected_mode"] == 12345
    assert after["protected_mode_auto"] is False
    assert after["current_max"] == 12345

    # Restore so later tests keep the fixture's pinned rate
    if before["real_mode"] is not None:
        r = dosbox.set_cpu_cycles(before["real_mode"])
        assert r.status_code == 200


def test_cpu_cycles_put_rejects_bad_values(dosbox):
    for body in ('{"cycles": "fast"}', '{"cycles": 3.5}', '{}', '{"cycle": 1000}'):
        r = dosbox.set_cpu_cycles_raw(body)
        assert r.status_code == 400, body

    for out_of_range in (0, 49, 2_000_001, -3000):
        r = dosbox.set_cpu_cycles(out_of_range)
        assert r.status_code == 400, out_of_range

    r = dosbox.set_cpu_cycles_raw("not json at all")
    assert r.status_code == 400


def test_cpu_cycles_put_refused_while_recording(dosbox):
    before = dosbox.cpu_cycles().json()

    r = dosbox.recording_start()
    assert r.status_code == 200
    try:
        r = dosbox.set_cpu_cycles(20000)
        assert r.status_code == 409
        assert "recording" in r.json()["error"].lower()
    finally:
        dosbox.recording_stop()

    # Unchanged by the refused write, writable again after stop
    after = dosbox.cpu_cycles().json()
    assert after["real_mode"] == before["real_mode"]
    r = dosbox.set_cpu_cycles(before["real_mode"] or 3000)
    assert r.status_code == 200


def test_dos_internals(dosbox):
    r = dosbox.dos_internals()
    assert r.status_code == 200
    data = r.json()
    assert "listOfLists" in data
    assert "dosSwappableArea" in data
    assert "firstShell" in data
    assert data["listOfLists"] > 0
    assert data["dosSwappableArea"] > 0
    assert data["firstShell"] > 0


# ---------------------------------------------------------------------------
# Input injection — valid inputs
# ---------------------------------------------------------------------------

def test_input_keypress(dosbox):
    r = dosbox.press_key("KBD_a")
    assert r.status_code == 200
    data = r.json()
    assert data["status"] == "ok"
    assert data["events_scheduled"] == 1


def test_input_empty_events(dosbox):
    r = dosbox.input_sequence([])
    assert r.status_code == 200
    assert r.json()["events_scheduled"] == 0


def test_input_mouse_move(dosbox):
    r = dosbox.input_sequence([{
        "type": "mouse_move", "x_rel": 5.0, "y_rel": -3.0,
    }])
    assert r.status_code == 200
    assert r.json()["status"] == "ok"


def test_input_mouse_button(dosbox):
    r = dosbox.input_sequence([{
        "type": "mouse_button", "button": "left", "pressed": True,
    }])
    assert r.status_code == 200


def test_input_mouse_wheel(dosbox):
    r = dosbox.input_sequence([{
        "type": "mouse_wheel", "delta": 1.0,
    }])
    assert r.status_code == 200


def test_input_timed_events(dosbox):
    r = dosbox.input_sequence([
        {"t": 0, "type": "key", "key": "KBD_h", "pressed": True},
        {"t": 50, "type": "key", "key": "KBD_h", "pressed": False},
        {"t": 100, "type": "key", "key": "KBD_i", "pressed": True},
        {"t": 150, "type": "key", "key": "KBD_i", "pressed": False},
    ])
    assert r.status_code == 200
    assert r.json()["events_scheduled"] == 4


def test_input_delay_ms_relative_timing(dosbox):
    # delay_ms is the hand-written form: wait relative to the previous
    # event instead of an absolute timeline position. A 409 means an
    # earlier test's timed chain is still draining; that is the
    # documented busy contract, so retry briefly.
    events = [
        {"type": "mouse_move", "x_rel": -4000, "y_rel": -4000},
        {"type": "mouse_move", "x_rel": 160, "y_rel": 105, "delay_ms": 100},
        {"type": "mouse_button", "button": "left", "pressed": True,
         "delay_ms": 100},
        {"type": "mouse_button", "button": "left", "pressed": False,
         "delay_ms": 50},
    ]
    deadline = time.monotonic() + 5.0
    while True:
        r = dosbox.input_sequence(events)
        if r.status_code != 409 or time.monotonic() > deadline:
            break
        time.sleep(0.1)
    assert r.status_code == 200
    assert r.json()["events_scheduled"] == 4


def _send_when_idle(dosbox, events, timeout_s=5.0):
    deadline = time.monotonic() + timeout_s
    while True:
        r = dosbox.input_sequence(events)
        if r.status_code != 409 or time.monotonic() > deadline:
            return r
        time.sleep(0.05)


@pytest.mark.parametrize("pause", [
    {"delay_ms": 600},
    {"type": "delay", "delay_ms": 600},
    {"t": 600},
])
def test_input_bare_delay_is_a_pause(dosbox, pause):
    r = _send_when_idle(dosbox, [pause])
    assert r.status_code == 200
    assert r.json()["events_scheduled"] == 1
    # The pause holds the sequence open, also as its last event
    assert dosbox.input_sequence([]).status_code == 409
    assert _send_when_idle(dosbox, []).status_code == 200
    assert dosbox.status().status_code == 200


def test_input_recording_fields_still_accepted(dosbox):
    # Recorded replays carry x_abs/y_abs metadata alongside the deltas;
    # they must keep replaying
    r = dosbox.input_sequence([{
        "type": "mouse_move",
        "t": 0, "frame": 1,
        "x_rel": 2.0, "y_rel": 3.0, "x_abs": 100.0, "y_abs": 50.0,
    }])
    assert r.status_code == 200


# ---------------------------------------------------------------------------
# Input injection — validation errors
# ---------------------------------------------------------------------------

def test_input_missing_events_key(dosbox):
    r = dosbox.input_sequence_raw(json.dumps({"wrong": []}))
    assert r.status_code == 400
    assert "events" in r.json()["error"].lower()


def test_input_events_not_array(dosbox):
    r = dosbox.input_sequence_raw(json.dumps({"events": "not-array"}))
    assert r.status_code == 400


def test_input_unknown_key(dosbox):
    r = dosbox.input_sequence([{"type": "key", "key": "KBD_NONEXISTENT"}])
    assert r.status_code == 400
    assert "KBD_NONEXISTENT" in r.json()["error"]


@pytest.mark.parametrize("event", [
    {"type": "key"},
    {"type": "key", "delay_ms": 5},
    {"pressed": True, "delay_ms": 5},
    {"type": "key", "key": "KBD_NONE"},
    {},
])
def test_input_key_event_without_a_key(dosbox, event):
    # These were accepted and then ended the engine (ada-qpgf)
    r = dosbox.input_sequence([event])
    assert r.status_code == 400
    assert "key" in r.json()["error"].lower()
    time.sleep(0.2)
    assert dosbox.status().status_code == 200


def test_input_delay_event_needs_a_time(dosbox):
    r = dosbox.input_sequence([{"type": "delay"}])
    assert r.status_code == 400
    assert "delay_ms" in r.json()["error"]


def test_input_delay_event_takes_no_key(dosbox):
    r = dosbox.input_sequence([
        {"type": "delay", "delay_ms": 5, "key": "KBD_a"},
    ])
    assert r.status_code == 400
    assert "'key'" in r.json()["error"]


def test_input_misspelled_field_is_not_a_delay(dosbox):
    r = dosbox.input_sequence([{"kye": "KBD_a", "delay_ms": 5}])
    assert r.status_code == 400
    assert "'kye'" in r.json()["error"]
    assert "pressed" in r.json()["error"]


def test_input_unknown_event_type(dosbox):
    r = dosbox.input_sequence([{"type": "teleport"}])
    assert r.status_code == 400
    assert "teleport" in r.json()["error"]


def test_input_unknown_button(dosbox):
    r = dosbox.input_sequence([{"type": "mouse_button", "button": "extra"}])
    assert r.status_code == 400
    assert "extra" in r.json()["error"]


def test_input_unknown_field_rejected(dosbox):
    # 'x'/'y' instead of 'x_rel'/'y_rel' must fail loudly, not inject
    # silent zero-motion events (found on the first MCP field test)
    r = dosbox.input_sequence([{"type": "mouse_move", "x": 160, "y": 105}])
    assert r.status_code == 400
    error = r.json()["error"]
    assert "'x'" in error
    assert "x_rel" in error  # the error must name the correct field


def test_input_unknown_field_rejected_for_key_event(dosbox):
    r = dosbox.input_sequence([
        {"type": "key", "key": "KBD_a", "presed": True},  # typo
    ])
    assert r.status_code == 400
    assert "'presed'" in r.json()["error"]


def test_input_t_and_delay_ms_conflict(dosbox):
    r = dosbox.input_sequence([
        {"type": "key", "key": "KBD_a", "t": 100, "delay_ms": 100},
    ])
    assert r.status_code == 400
    assert "not both" in r.json()["error"]


def test_input_negative_delay_rejected(dosbox):
    r = dosbox.input_sequence([
        {"type": "key", "key": "KBD_a", "delay_ms": -5},
    ])
    assert r.status_code == 400
    r = dosbox.input_sequence([
        {"type": "key", "key": "KBD_a", "t": -5},
    ])
    assert r.status_code == 400


# ---------------------------------------------------------------------------
# Memory freezes: removing one
# ---------------------------------------------------------------------------

@pytest.fixture
def two_freezes(dosbox):
    dosbox.memory_freeze_clear()
    for address in (0x9F000, 0x9F010):
        assert dosbox.memory_freeze(address, 1, 1).status_code == 200
    yield dosbox
    dosbox.memory_freeze_clear()


def _frozen(dosbox):
    r = dosbox._get("/api/v1/memory/freeze")
    assert r.status_code == 200
    return sorted(f["address"] for f in r.json()["freezes"])


@pytest.mark.parametrize("how", [
    {"json": {"address": 0x9F000}},
    {"params": {"address": str(0x9F000)}},
    {"params": {"address": "0x9F000"}},
])
def test_freeze_delete_removes_only_the_named_one(two_freezes, how):
    r = two_freezes.memory_freeze_delete(**how)
    assert r.status_code == 200
    assert r.json() == {"status": "removed", "address": 0x9F000}
    assert _frozen(two_freezes) == [0x9F010]


@pytest.mark.parametrize("params,status", [
    ({"address": ""}, 400),
    ({"address": "0x"}, 400),
    ({"address": "-1"}, 400),
    ({"address": "651264x"}, 400),
    ({"address": "0x100000000"}, 400),
    ({"addr": "651264"}, 400),
    ({"address": "16"}, 404),
])
def test_freeze_delete_with_a_bad_query_keeps_all(two_freezes, params, status):
    # A query parameter was ignored, and everything was cleared
    r = two_freezes.memory_freeze_delete(params=params)
    assert r.status_code == status
    assert _frozen(two_freezes) == [0x9F000, 0x9F010]


def test_freeze_delete_with_query_and_body_is_refused(two_freezes):
    r = two_freezes.memory_freeze_delete(params={"address": "0x9F000"},
                                         json={"address": 0x9F010})
    assert r.status_code == 400
    assert _frozen(two_freezes) == [0x9F000, 0x9F010]


def test_freeze_delete_without_an_address_clears_all(two_freezes):
    r = two_freezes.memory_freeze_delete()
    assert r.status_code == 200
    assert r.json()["status"] == "cleared"
    assert _frozen(two_freezes) == []


# Only a request without a body clears all; 0x9F000 is what the overflowing,
# fractional and negative addresses below would land on if converted.
@pytest.mark.parametrize("body", [
    '{}',
    '{"addr": 651264}',
    '[651264]',
    '651264',
    'null',
    'not json',
    '{"address": 651264, "x": 1}',
    '{"address": 4295618560}',
    '{"address": 651264.9}',
    '{"address": -4294316032}',
    '{"address": true}',
    '{"address": "651264"}',
])
def test_freeze_delete_with_a_bad_body_keeps_all(two_freezes, body):
    r = two_freezes.memory_freeze_delete(
        data=body, headers={"Content-Type": "application/json"})
    assert r.status_code == 400, r.text
    assert _frozen(two_freezes) == [0x9F000, 0x9F010]


# requests drops a bare "?", so these go out as typed.
@pytest.mark.parametrize("target", ["?", "?&", "?=5", "?address"])
def test_freeze_delete_with_any_query_keeps_all(two_freezes, target):
    import http.client
    from urllib.parse import urlsplit

    url = urlsplit(two_freezes.base_url)
    conn = http.client.HTTPConnection(url.hostname, url.port, timeout=10)
    try:
        conn.request("DELETE", "/api/v1/memory/freeze" + target,
                     headers={"Authorization": two_freezes.session.headers["Authorization"]})
        status = conn.getresponse().status
    finally:
        conn.close()
    assert status == 400
    assert _frozen(two_freezes) == [0x9F000, 0x9F010]


def test_freeze_delete_with_a_form_keeps_all(two_freezes):
    r = two_freezes.memory_freeze_delete(files={"address": (None, "651264")})
    assert r.status_code == 400, r.text
    assert _frozen(two_freezes) == [0x9F000, 0x9F010]


@pytest.mark.parametrize("body", [
    '{"address": 4295618560, "value": 1}',
    '{"address": 651264.7, "value": 1}',
    '{"address": -4294316032, "value": 1}',
    '{"address": 651264, "value": 1.9}',
    '{"address": 651264, "value": -1}',
    '{"address": 651264, "value": 4294967296}',
    '{"address": 651264, "value": 1, "width": 2.9}',
    '{"address": 651264, "value": 1, "width": true}',
    '[651264, 1]',
])
def test_freeze_post_with_a_bad_number_freezes_nothing(dosbox, body):
    dosbox.memory_freeze_clear()
    try:
        r = dosbox._send("POST", "/api/v1/memory/freeze", data=body,
                         headers={"Content-Type": "application/json"})
        assert r.status_code == 400, r.text
        assert _frozen(dosbox) == []
    finally:
        dosbox.memory_freeze_clear()


# A number the route cannot take is a 400, never a truncated or wrapped one
# (ada-nezj); 651264 is the fixture's address 9F000h.
@pytest.mark.parametrize("method,path,body", [
    ("PUT", "/api/v1/cpu/register", '{"register": "eax", "value": 16.9}'),
    ("PUT", "/api/v1/cpu/register", '{"register": "eax", "value": -1}'),
    ("PUT", "/api/v1/cpu/register", '{"register": "eax", "value": 4294967312}'),
    ("PUT", "/api/v1/cpu/register",
     '{"register": "eax", "value": 1, "value": 2}'),
    ("PUT", "/api/v1/cpu/cycles", '{"cycles": 4294968296}'),
    ("PUT", "/api/v1/io/port", '{"port": 128.7, "value": 0}'),
    ("PUT", "/api/v1/io/port", '{"port": -4294967168, "value": 0}'),
    ("PUT", "/api/v1/io/port", '{"port": 4294967424, "value": 0}'),
    ("PUT", "/api/v1/io/port", '{"port": 128, "value": 1.5}'),
    ("PUT", "/api/v1/io/port", '{"port": 128, "value": 511}'),
    ("PUT", "/api/v1/io/port", '{"port": 128, "value": 0, "width": 1.9}'),
    ("POST", "/api/v1/memory/search",
     '{"value": 1.5, "start": 651264, "end": 651280}'),
    ("POST", "/api/v1/memory/search",
     '{"value": 1, "start": -4294316032, "end": 651280}'),
    ("POST", "/api/v1/memory/search",
     '{"value": 1, "start": 651264, "end": 4295618576}'),
    ("POST", "/api/v1/memory/search",
     '{"value": 256, "width": 1, "start": 651264, "end": 651280}'),
    ("POST", "/api/v1/memory/search",
     '{"value": 1, "width": 2.9, "start": 651264, "end": 651280}'),
    ("POST", "/api/v1/memory/freeze",
     '{"address": 651264, "value": 300, "width": 1}'),
    ("POST", "/api/v1/memory/freeze",
     '{"address": 651264, "address": 651280, "value": 1}'),
    ("POST", "/api/v1/input/sequence",
     '{"events": [{"type": "key", "key": "KBD_a", "frame": 1.5}]}'),
    ("POST", "/api/v1/input/sequence",
     '{"events": [{"type": "mouse_move", "x_rel": 1e300}]}'),
    ("POST", "/api/v1/input/sequence",
     '{"events": [{"type": "mouse_wheel", "delta": 1e40}]}'),
    ("POST", "/api/v1/input/type", '{"text": "a", "cps": 0}'),
    ("POST", "/api/v1/input/type", '{"text": "a", "cps": 1e300}'),
    ("PUT", "/api/v1/mixer/volume", '{"left": 1e300, "right": 1}'),
    ("PUT", "/api/v1/mixer/volume", '{"left": 100, "right": 1}'),
    ("PUT", "/api/v1/mixer/channel/SPKR", '{"left": 1, "right": 1e300}'),
])
def test_a_number_the_route_cannot_take_is_refused(dosbox, method, path, body):
    dosbox.memory_freeze_clear()
    try:
        r = dosbox._send(method, path, data=body,
                         headers={"Content-Type": "application/json"})
        assert r.status_code == 400, r.text
        assert _frozen(dosbox) == []
    finally:
        dosbox.memory_freeze_clear()


def test_a_refused_number_names_its_field(dosbox):
    r = dosbox._send("PUT", "/api/v1/io/port", data='{"port": 128.7, "value": 0}',
                     headers={"Content-Type": "application/json"})
    assert r.status_code == 400, r.text
    assert "'port'" in r.json()["error"], r.text


# ---------------------------------------------------------------------------
# Recording lifecycle
# ---------------------------------------------------------------------------

def test_recording_lifecycle(dosbox):
    # Start
    r = dosbox.recording_start()
    assert r.status_code == 200
    assert r.json()["status"] == "recording"

    # Status while recording
    r = dosbox.recording_status()
    assert r.status_code == 200
    assert r.json()["recording"] is True
    assert r.json()["paused"] is False

    # Pause
    r = dosbox.recording_pause()
    assert r.status_code == 200
    assert r.json()["status"] == "paused"

    # Status while paused
    r = dosbox.recording_status()
    assert r.json()["paused"] is True
    assert r.json()["recording"] is True

    # Resume
    r = dosbox.recording_pause()
    assert r.status_code == 200
    assert r.json()["status"] == "recording"

    # Stop (empty)
    r = dosbox.recording_stop()
    assert r.status_code == 200
    data = r.json()
    assert "event_count" in data
    assert "duration_ms" in data
    assert "events" in data
    assert isinstance(data["events"], list)


def test_recording_error_stop_when_not_recording(dosbox):
    r = dosbox.recording_stop()
    assert r.status_code == 409
    assert "not recording" in r.json()["error"].lower()


def test_recording_error_pause_when_not_recording(dosbox):
    r = dosbox.recording_pause()
    assert r.status_code == 409
    assert "not recording" in r.json()["error"].lower()


def test_recording_error_start_when_already_recording(dosbox):
    dosbox.recording_start()
    try:
        r = dosbox.recording_start()
        assert r.status_code == 409
        assert "already" in r.json()["error"].lower()
    finally:
        dosbox.recording_stop()


def test_recording_round_trip(dosbox):
    """Start recording, inject keys, stop, verify the lifecycle works.

    API-injected keys are excluded from recording by design (the
    in_replay_dispatch flag prevents a replay from re-recording
    itself). So this test verifies the recording lifecycle and
    data shape, not that injected keys appear in the capture.
    """
    dosbox.recording_start()
    time.sleep(0.3)

    dosbox.press_key("KBD_a", pressed=True)
    time.sleep(0.1)
    dosbox.press_key("KBD_a", pressed=False)
    time.sleep(0.3)

    r = dosbox.recording_stop()
    assert r.status_code == 200
    data = r.json()
    assert "event_count" in data
    assert "duration_ms" in data
    assert "events" in data
    assert isinstance(data["events"], list)
    assert data["duration_ms"] >= 0


# ---------------------------------------------------------------------------
# Video frame capture
# ---------------------------------------------------------------------------

def test_frame_jpeg(dosbox):
    r = dosbox.frame(fmt="jpeg")
    assert r.status_code == 200
    assert "image/jpeg" in r.headers.get("Content-Type", "")
    img = Image.open(BytesIO(r.content))
    assert img.width > 0
    assert img.height > 0
    assert img.mode == "RGB"


def test_frame_png(dosbox):
    r = dosbox.frame(fmt="png")
    assert r.status_code == 200
    assert "image/png" in r.headers.get("Content-Type", "")
    assert r.content[:4] == b"\x89PNG"
    img = Image.open(BytesIO(r.content))
    assert img.width > 0
    assert img.height > 0


def test_frame_raw(dosbox):
    r = dosbox.frame(fmt="raw")
    assert r.status_code == 200
    assert "application/octet-stream" in r.headers.get("Content-Type", "")
    header = struct.unpack_from("<IIiB H", r.content)
    width, height, pitch, pf, pal_count = header
    assert width > 0
    assert height > 0
    assert abs(pitch) >= width


def test_frame_info_shape(dosbox):
    r = dosbox.frame_info()
    assert r.status_code == 200
    data = r.json()
    assert "width" in data
    assert "height" in data
    assert "pixel_format" in data
    assert "pitch" in data
    assert "is_paletted" in data
    assert data["width"] > 0
    assert data["height"] > 0


def test_frame_quality_parameter(dosbox):
    r_low = dosbox.frame(fmt="jpeg", quality=10)
    r_high = dosbox.frame(fmt="jpeg", quality=98)
    assert r_low.status_code == 200
    assert r_high.status_code == 200
    assert len(r_low.content) < len(r_high.content)


def test_frame_accept_header_png(dosbox):
    r = dosbox.session.get(
        dosbox._url("/api/v1/video/frame"),
        headers={"Accept": "image/png", "Host": "127.0.0.1"},
        timeout=dosbox.timeout,
    )
    assert r.status_code == 200
    assert "image/png" in r.headers.get("Content-Type", "")


def test_frame_capture_to_file(dosbox, tmp_path):
    path = dosbox.capture_frame(tmp_path / "shot.jpg")
    assert path.exists()
    assert path.stat().st_size > 1000
    img = Image.open(path)
    assert img.width == 720
    assert img.height == 400


# ---------------------------------------------------------------------------
# Video capture compression levels
# ---------------------------------------------------------------------------

def test_capture_compression_get_shape(dosbox):
    r = dosbox.capture_compression()
    assert r.status_code == 200
    data = r.json()
    assert isinstance(data["raw"], int)
    assert isinstance(data["rendered"], int)
    assert 0 <= data["raw"] <= 9
    assert 0 <= data["rendered"] <= 9


def test_capture_compression_set_and_restore(dosbox):
    before = dosbox.capture_compression().json()

    r = dosbox.capture_compression_set(raw=3, rendered=1)
    assert r.status_code == 200
    data = r.json()
    assert data["raw"] == 3
    assert data["rendered"] == 1

    # Partial update touches only the named mode
    r = dosbox.capture_compression_set(rendered=5)
    assert r.status_code == 200
    data = r.json()
    assert data["raw"] == 3
    assert data["rendered"] == 5

    r = dosbox.capture_compression_set_raw(before)
    assert r.status_code == 200
    assert r.json() == before


def test_capture_compression_set_validation(dosbox):
    r = dosbox.capture_compression_set_raw({})
    assert r.status_code == 400

    r = dosbox.capture_compression_set(raw=10)
    assert r.status_code == 400

    r = dosbox.capture_compression_set(raw=-1)
    assert r.status_code == 400

    r = dosbox.capture_compression_set(rendered="fast")
    assert r.status_code == 400


def test_capture_compression_set_rejected_while_recording(dosbox):
    r = dosbox.capture_video_start(mode="raw")
    assert r.status_code == 200
    try:
        r = dosbox.capture_compression_set(raw=1)
        assert r.status_code == 409
    finally:
        r = dosbox.capture_video_stop()
        assert r.status_code == 200

    # After stopping, setting works again
    before = dosbox.capture_compression().json()
    r = dosbox.capture_compression_set_raw(before)
    assert r.status_code == 200


# ---------------------------------------------------------------------------
# Drive swap validation
# ---------------------------------------------------------------------------

def test_drive_swap_missing_drive(dosbox):
    r = dosbox.drive_swap_raw(json.dumps({"image": "/tmp/fake.img"}))  # nosec B108 - fixture path, rejected by the API
    assert r.status_code == 400


def test_drive_swap_missing_image(dosbox):
    r = dosbox.drive_swap_raw(json.dumps({"drive": "A"}))
    assert r.status_code == 400


def test_drive_swap_invalid_drive_letter(dosbox):
    r = dosbox.drive_swap("1", "/tmp/fake.img")  # nosec B108 - fixture path, rejected by the API
    assert r.status_code == 400


def test_drive_swap_nonexistent_file(dosbox):
    r = dosbox.drive_swap("A", "/tmp/does-not-exist-ever.img")  # nosec B108 - fixture path, rejected by the API
    assert r.status_code == 400


# ---------------------------------------------------------------------------
# Memory operations
# ---------------------------------------------------------------------------

def test_memory_read_binary(dosbox):
    r = dosbox.memory_read(0, 16)
    assert r.status_code == 200
    assert len(r.content) == 16


def test_memory_read_json(dosbox):
    r = dosbox.memory_read_json(0, 16)
    assert r.status_code == 200
    data = r.json()
    assert "registers" in data
    assert "memory" in data
    assert "addr" in data["memory"]
    assert "data" in data["memory"]
    decoded = base64.b64decode(data["memory"]["data"])
    assert len(decoded) == 16


def test_memory_allocate_and_free(dosbox):
    r = dosbox.memory_allocate(256, area="CONV")
    assert r.status_code == 200
    data = r.json()
    assert "addr" in data
    assert data["addr"] > 0

    r = dosbox.memory_free(data["addr"])
    assert r.status_code == 200


# ada-nezj: a fraction, a negative or an overflow used to free the block at
# the truncated or wrapped address.
@pytest.mark.parametrize("offset", ["0.9", "-4294967296", "+4294967296",
                                    "=4294963200"])
def test_memory_free_with_a_bad_number_frees_nothing(dosbox, offset):
    addr = dosbox.memory_allocate(256, area="CONV").json()["addr"]
    if offset.startswith("0."):
        body = '{"addr": %d%s}' % (addr, offset[1:])
    elif offset.startswith("="):
        body = '{"addr": %s}' % offset[1:]
    else:
        body = '{"addr": %d}' % (addr + int(offset))
    r = dosbox._send("POST", "/api/v1/memory/free", data=body,
                     headers={"Content-Type": "application/json"})
    assert r.status_code == 400, r.text
    assert dosbox.memory_free(addr).status_code == 200


# Auto cycles can make a recorded 't' step back by under a microsecond; the
# player waits 0 for it, so the sequence plays.
def test_a_t_a_little_below_the_previous_one_is_played(dosbox):
    r = dosbox._send("POST", "/api/v1/input/sequence",
                     data='{"events": [{"t": 0.0007}, {"t": 0.00035}]}',
                     headers={"Content-Type": "application/json"})
    assert r.status_code == 200, r.text


def test_memory_allocate_invalid_area(dosbox):
    r = dosbox.session.post(
        dosbox._url("/api/v1/memory/allocate"),
        json={"size": 256, "area": "FAKE"},
        timeout=dosbox.timeout,
    )
    assert r.status_code == 400


def test_memory_allocate_xms_non_bestfit(dosbox):
    r = dosbox.session.post(
        dosbox._url("/api/v1/memory/allocate"),
        json={"size": 256, "area": "XMS", "strategy": "FIRST_FIT"},
        timeout=dosbox.timeout,
    )
    assert r.status_code == 400


def test_memory_allocate_keeps_a_size_above_64_kib(dosbox):
    """ada-npdp: 70000 bytes used to arrive as 4464."""
    r = dosbox.memory_allocate(70000, area="CONV")
    assert r.status_code == 200, r.text
    addr = r.json()["addr"]
    mcb = dosbox.memory_read(addr - 16, 16)
    assert mcb.status_code == 200
    size_paragraphs = struct.unpack_from("<H", mcb.content, 3)[0]
    assert size_paragraphs == (70000 + 15) // 16
    assert dosbox.memory_free(addr).status_code == 200

    r = dosbox.memory_allocate(70000, area="XMS")
    assert r.status_code == 200, r.text
    assert dosbox.memory_free(r.json()["addr"]).status_code == 200


def test_memory_allocate_refuses_a_size_the_area_cannot_serve(dosbox):
    for size, area in ((0, "CONV"), (-1, "CONV"), (1.5, "CONV"), ("64", "CONV"),
                       (1048561, "CONV"), (1048561, "UMA"), (2**32, "XMS")):
        r = dosbox.memory_allocate(size, area=area)
        assert r.status_code == 400, (size, area, r.text)


# ---------------------------------------------------------------------------
# Host validation
# ---------------------------------------------------------------------------

def test_host_validation_rejects_bad_host(dosbox):
    r = dosbox.get_with_host("/api/v1/status", "evil.example.com")
    assert r.status_code == 403


def test_host_validation_accepts_localhost(dosbox):
    r = dosbox.get_with_host("/api/v1/status", "localhost")
    assert r.status_code == 200


# ---------------------------------------------------------------------------
# Token authentication
# ---------------------------------------------------------------------------

def test_token_auth_rejects_no_token(dosbox):
    r = dosbox.get_without_token("/api/v1/status")
    assert r.status_code == 401


def test_token_auth_rejects_wrong_token(dosbox):
    import requests as req
    r = req.get(
        dosbox._url("/api/v1/status"),
        headers={
            "Host": "127.0.0.1",
            "Authorization": "Bearer " + "0" * 64,
        },
        timeout=dosbox.timeout,
    )
    assert r.status_code == 401


def test_security_headers_present(dosbox):
    r = dosbox.status()
    assert r.status_code == 200
    assert r.headers.get("X-Content-Type-Options") == "nosniff"


def test_options_preflight_rejected(dosbox):
    import requests as req
    token = dosbox.session.headers.get("Authorization", "").replace("Bearer ", "")
    r = req.options(
        dosbox._url("/api/v1/status"),
        headers={
            "Host": "127.0.0.1",
            "Authorization": f"Bearer {token}",
        },
        timeout=dosbox.timeout,
    )
    assert r.status_code == 403


def test_tool_page_embeds_token_for_loopback(dosbox):
    import requests as req
    token = dosbox.session.headers.get("Authorization", "").replace("Bearer ", "")
    r = req.get(dosbox._url("/tools/cheat-workbench.html"),
                headers={"Host": "127.0.0.1"}, timeout=dosbox.timeout)
    assert r.status_code == 200
    assert r.headers.get("Cache-Control") == "no-store"
    assert r.headers.get("X-Content-Type-Options") == "nosniff"
    assert "Access-Control-Allow-Origin" not in r.headers
    assert r.text.count(token) == 1
    injected = '<script>window.DOSBOX_API_TOKEN="' + token + '";</script>'
    assert r.text.index(injected) < r.text.index("<title>")


def test_old_workbench_path_redirects(dosbox):
    import requests as req
    r = req.get(dosbox._url("/cheat-workbench.html"),
                headers={"Host": "127.0.0.1"}, timeout=dosbox.timeout,
                allow_redirects=False)
    assert r.status_code == 301
    assert r.headers["Location"] == "/tools/cheat-workbench.html"


def test_token_never_in_executable_static_files(dosbox):
    import requests as req
    token = dosbox.session.headers.get("Authorization", "").replace("Bearer ", "")
    for path in ("/swagger-ui-bundle.js", "/openapi.json", "/index.html",
                 "/api.html", "/style-index.css"):
        r = req.get(dosbox._url(path), headers={"Host": "127.0.0.1"},
                    timeout=dosbox.timeout)
        assert r.status_code == 200, path
        assert token not in r.text, path
        assert token[:16] not in r.text, path


def test_tool_page_prompt_mode_has_no_token(dosbox_e2e):
    import requests as req
    d = dosbox_e2e(extra_sets=["webserver_tool_token=prompt"]).client
    token = d.session.headers.get("Authorization", "").replace("Bearer ", "")
    r = req.get(d._url("/tools/cheat-workbench.html"),
                headers={"Host": "127.0.0.1"}, timeout=d.timeout)
    assert r.status_code == 200
    assert token not in r.text
    # the page's own reader mentions the global; the injected script line
    # is what must be absent
    assert '<script>window.DOSBOX_API_TOKEN=' not in r.text


def test_second_engine_on_the_same_port_refuses_to_bind(dosbox, tmp_path):
    # Two engines sharing one port split the requests between two tokens
    # (SO_REUSEPORT); the second must fail to bind and say so.
    import os
    import subprocess
    import time
    from urllib.parse import urlparse

    from conftest import DOSBOX_BIN

    port = urlparse(dosbox._url("/")).port
    env = {
        **os.environ,
        "SDL_VIDEODRIVER": "offscreen",
        "SDL_AUDIODRIVER": "dummy",
        "HOME": str(tmp_path),
        "XDG_CONFIG_HOME": str(tmp_path / ".config"),
        "DOSBOX_API_TOKEN": "f" * 64,
    }
    second = subprocess.Popen(
        [DOSBOX_BIN, "--noprimaryconf", "--nolocalconf",
         "--set", "webserver_enabled=true", "--set", f"webserver_port={port}"],
        env=env, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,
        cwd=str(tmp_path), text=True,
    )
    try:
        seen = ""
        deadline = time.time() + 15
        while time.time() < deadline and "failed to bind" not in seen:
            line = second.stderr.readline()
            if not line:
                break
            seen += line
        assert "failed to bind" in seen, seen[-2000:]
        for _ in range(12):
            assert dosbox.status().status_code == 200
    finally:
        second.kill()
        second.wait(timeout=10)


def test_event_array_size_cap(dosbox):
    giant = [{"type": "key", "key": "KBD_a", "pressed": True}] * 32001
    r = dosbox.input_sequence(giant)
    assert r.status_code == 400
    assert "max" in r.json()["error"].lower()


def test_event_array_at_limit(dosbox):
    events = [{"type": "key", "key": "KBD_a", "pressed": True}] * 32000
    r = dosbox.input_sequence(events)
    assert r.status_code == 200


def test_drive_swap_no_path_leak(dosbox):
    r = dosbox.drive_swap("A", "/tmp/does-not-exist-ever.img")  # nosec B108 - fixture path, rejected by the API
    assert r.status_code == 400
    assert "/tmp" not in r.json().get("image", "")  # nosec B108 - fixture path, rejected by the API


# Last in the file: on a build without the check such a timeline keeps the
# replay running for ever, and every later sequence answers 409.
@pytest.mark.parametrize("event", [
    '{"delay_ms": 1e300}', '{"t": 1e300}', '{"delay_ms": 86400001}',
    '{"delay_ms": 50000000}, {"delay_ms": 50000000}',
    '{"t": 86400000}, {"t": 0}, {"delay_ms": 1}',
    '{"t": 50000000}, {"t": 0}, {"t": 50000000}',
    '{"type": "key", "key": "KBD_a", "frame": 1},'
    ' {"type": "key", "key": "KBD_a", "pressed": false,'
    ' "frame": 1000000000000000000}',
    '{"type": "key", "key": "KBD_a", "delay_ms": 1},'
    ' {"type": "key", "key": "KBD_a", "pressed": false,'
    ' "frame": 1000000000000000000}',
])
def test_a_timeline_beyond_a_day_is_refused(dosbox, event):
    r = dosbox._send("POST", "/api/v1/input/sequence",
                     data='{"events": [' + event + ']}',
                     headers={"Content-Type": "application/json"})
    assert r.status_code == 400, r.text
