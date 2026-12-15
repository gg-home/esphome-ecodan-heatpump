"""Build the ESPHome component and play the FTC side of a Linux pseudo-terminal."""

import os
from pathlib import Path
import pty
import select
import subprocess
import tempfile
import time
import uuid


HERE = Path(__file__).resolve().parent
PROGRAM = HERE / ".esphome/build/ecodan-test/.pioenvs/ecodan-test/program"


def frame(kind, payload):
    packet = bytes([0xFC, kind, 2, 0x7A, len(payload)]) + bytes(payload)
    return packet + bytes([(0xFC - sum(packet)) & 255])


def exercise(master, device):
    states = {address: bytearray([address] + [0] * 15) for address in (1, 2, 3, 4, 7, 9, 11, 0x0F, 0x15, 0x26, 0x28)}
    states[9][1:3] = (2000).to_bytes(2, "big")
    states[0x0F][1:4] = (3150).to_bytes(2, "big") + bytes([130])
    states[0x15][1:3] = bytes([1, 31])
    states[0x15][6] = 1
    clock_requests = 0
    fan_requests = 0
    writes = []
    waiting_for = None
    data = bytearray()
    deadline = time.monotonic() + 20
    while device.poll() is None:
        assert time.monotonic() < deadline, "Device failed to complete all readbacks"
        if not select.select([master], [], [], 0.1)[0]:
            continue
        data.extend(os.read(master, 128))
        if len(data) < 5 or len(data) < data[4] + 6:
            continue
        packet, data = data, bytearray()
        kind, payload = packet[1], packet[5:-1]
        assert packet == frame(kind, payload), packet.hex()
        if kind == 0x5A:
            assert payload == bytes([0xCA, 1])
            response = frame(0x7A, [0])
        elif kind == 0x42:
            if payload[0] == waiting_for:
                waiting_for = None
            if payload[0] == 1:
                clock_requests += 1
                states[1][1:7] = bytes([26, 12, 15, 11, 12, clock_requests])
            if payload[0] == 0xA3:
                assert payload == bytes([0xA3, 0, 19]) + bytes(13)
                fan_requests += 1
                # First request starts the outdoor fetch. Only the next one has data.
                status = 0 if fan_requests == 1 else 2
                result = bytes([0xA3, 0, 19, status]) + (850).to_bytes(2, "little")
                response = frame(0x62, result + bytes(10))
                if status:
                    # Next scan has an open THW10 probe, pump level 1 and valve OFF.
                    states[0x0F][3] = 0
                    states[0x15][2] = 52
                    states[0x15][6] = 0
            else:
                response = frame(0x62, states[payload[0]])
        else:
            assert kind == 0x41 and waiting_for is None
            key = tuple(payload[:2])
            writes.append(key)
            if key == (0x32, 0x08):
                assert payload[6] == (4 if len(writes) == 1 else 0)
                states[0x26][6] = payload[6]
                waiting_for = 0x26
            elif key == (0x32, 0x80):
                assert payload[10:12] == (2350).to_bytes(2, "big")
                if payload[2] == 2:
                    assert payload[6] == 0 and payload[12:14] == (2150).to_bytes(2, "big")
                    states[9][3:5] = payload[12:14]
                else:
                    assert payload[6] == 3
                    states[9][1:3] = payload[10:12]
                waiting_for = 9
            else:
                index = {0x88: 6, 0xA0: 8}[payload[1]]
                assert payload[index] == payload[10] == 1
                states[0x28][index] = states[0x28][10] = 1
                waiting_for = 0x28
            response = frame(0x61, bytes(16))

        # Wait for the simulated transmission and fragment each reply.
        time.sleep(0.11)
        os.write(master, response[:4])
        time.sleep(0.06)
        os.write(master, response[4:])

    assert device.returncode == 0, device.returncode
    assert clock_requests == 1
    assert fan_requests == 2
    assert writes == [
        (0x32, 8), (0x32, 0x80), (0x34, 0x88), (0x34, 0xA0),
        (0x32, 8), (0x32, 0x80),
    ]
    assert waiting_for is None


def test_host():
    # ESPHome validates port names as /directory/device.
    port = Path("/tmp") / f"ecodan-{uuid.uuid4().hex}"
    master, slave = pty.openpty()
    port.symlink_to(os.ttyname(slave))
    try:
        subprocess.run(
            ["esphome", "-s", "test_port", str(port), "compile", "host.yaml"],
            cwd=HERE, check=True,
        )
        with tempfile.TemporaryFile() as logs, subprocess.Popen(
            [PROGRAM], cwd=HERE, stdout=logs, stderr=subprocess.STDOUT
        ) as device:
            try:
                exercise(master, device)
            except BaseException:
                device.kill()
                logs.seek(0)
                print(logs.read().decode(errors="replace")[-3500:])
                raise
    finally:
        port.unlink()
        os.close(master)
        os.close(slave)


if __name__ == "__main__":
    test_host()
    print("ESPHome UART integration passed")
