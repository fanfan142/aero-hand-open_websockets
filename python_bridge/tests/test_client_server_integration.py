"""Integration tests for aero_ws_python client/server in fake mode."""

import asyncio
import os
import socket
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

from aero_ws_python.client import AeroWebSocketClient  # noqa: E402
from aero_ws_python.server import AeroWebSocketServer  # noqa: E402


def _get_free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as sock:
        sock.bind(("127.0.0.1", 0))
        sock.listen(1)
        return sock.getsockname()[1]


def _start_server_in_thread(server: AeroWebSocketServer):
    ready = threading.Event()

    def runner():
        loop = asyncio.new_event_loop()
        asyncio.set_event_loop(loop)
        runner.loop = loop
        ready.set()
        loop.run_until_complete(server.start())
        loop.close()

    runner.loop = None
    thread = threading.Thread(target=runner, daemon=True)
    thread.start()
    ready.wait(timeout=2.0)
    return thread, lambda: runner.loop


def test_client_ignores_malformed_joint_state_items():
    client = AeroWebSocketClient("127.0.0.1", 1)
    client._handle_message('{"type":"states_response","data":{"joints":[{"joint_id":"index_proximal","angle":"bad"},{"joint_id":"index_middle","angle":30}]}}')

    assert client._latest_states is not None
    assert len(client._latest_states) == 1
    assert client._latest_states[0].joint_id == "index_middle"
    assert client._latest_states[0].angle == 30.0


def test_client_accepts_states_from_object_or_legacy_array():
    client = AeroWebSocketClient("127.0.0.1", 1)
    client._handle_message('{"type":"states_response","data":{"joints":[{"joint_id":"index_middle","angle":30}]}}')
    assert client._latest_states is not None
    assert client._latest_states[0].joint_id == "index_middle"

    client._latest_states = None
    client._handle_message('{"type":"states_response","data":[{"joint_id":"index_proximal","angle":45}]}')
    assert client._latest_states is not None
    assert client._latest_states[0].joint_id == "index_proximal"
    assert client._latest_states[0].angle == 45.0


def test_client_send_raw_rejects_invalid_json_without_raising():
    client = AeroWebSocketClient("127.0.0.1", 1)
    assert client.send_raw("not json") is False
    assert client.send_raw("[1, 2]") is False


def test_client_server_fake_mode_roundtrip():
    port = _get_free_port()
    server = AeroWebSocketServer(host="127.0.0.1", port=port, use_fake_servo=True)
    thread, get_loop = _start_server_in_thread(server)
    time.sleep(0.2)

    client = AeroWebSocketClient("127.0.0.1", port)
    assert client.connect(timeout=5.0) is True

    assert client.set_joint("index_proximal", 45.0, duration_ms=500) is True
    time.sleep(0.2)

    states = client.get_states(timeout=2.0)
    assert states is not None
    state_map = {state.joint_id: state.angle for state in states}
    assert state_map["index_proximal"] == 45.0

    assert client.homing() is True
    time.sleep(0.2)

    states_after_homing = client.get_states(timeout=2.0)
    assert states_after_homing is not None
    state_map_after_homing = {state.joint_id: state.angle for state in states_after_homing}
    assert state_map_after_homing["index_proximal"] == 0.0

    client.disconnect()

    loop = get_loop()
    if loop is not None:
        loop.call_soon_threadsafe(server.stop)
    thread.join(timeout=3.0)
    assert thread.is_alive() is False
