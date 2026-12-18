"""Real xterm input through a PTY, against a local fake MQTT broker only."""
import fcntl
import os
import pty
import select
import socket
import struct
import subprocess
import tempfile
import termios
import time


def spawn(args, cols=80, rows=24, term="xterm"):
    master, slave = pty.openpty()
    fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", rows, cols, 0, 0))
    proc = subprocess.Popen(["./home", "--charset=ascii"] + args,
                            stdin=slave, stdout=slave, stderr=slave,
                            env=dict(os.environ, TERM=term))
    os.close(slave)
    return master, proc


def capture(fd, seconds=.25):
    data = b""
    until = time.monotonic() + seconds
    while time.monotonic() < until:
        if select.select([fd], [], [], .025)[0]:
            try:
                data += os.read(fd, 65536)
            except OSError:
                break
    return data


def sgr(x, y, b=0, release=False):
    return ("\033[<%d;%d;%d%s" % (b, x+1, y+1, "m" if release else "M")).encode()


def legacy(x, y, b=0):
    return b"\033[M" + bytes([b+32, x+33, y+33])


def click(fd, x, y):
    os.write(fd, sgr(x, y) + sgr(x, y, release=True))
    return capture(fd)


def packet(sock):
    def read(n):
        data = b""
        while len(data) < n:
            part = sock.recv(n-len(data))
            if not part:
                raise EOFError
            data += part
        return data
    h = read(1)[0]
    n, m = 0, 1
    while True:
        b = read(1)[0]
        n += (b & 127)*m
        if not b & 128:
            return h, read(n)
        m *= 128


def pub(topic, payload):
    topic, payload = topic.encode(), payload.encode()
    body = struct.pack("!H", len(topic)) + topic + payload
    return bytes([0x31, len(body)]) + body


def command(conn, topic, payload):
    h, data = packet(conn)
    assert h == 0x30
    n = int.from_bytes(data[:2], "big")
    assert (data[2:2+n], data[2+n:]) == (topic.encode(), payload.encode())


def silent(conn):
    assert not select.select([conn], [], [], .08)[0], "Unexpected MQTT command"


with socket.socket() as server, tempfile.TemporaryDirectory() as tmp:
    server.bind(("127.0.0.1", 0))
    server.listen()
    server.settimeout(3)
    conf = os.path.join(tmp, "home.cfg")
    with open(conf, "w") as f:
        f.write("127.0.0.1\n%d\n\n\n" % server.getsockname()[1])
    fd, proc = spawn(["--mouse", "-c", conf])
    try:
        conn, _ = server.accept()
        with conn:
            conn.settimeout(3)
            assert packet(conn)[0] == 0x10
            conn.sendall(b"\x20\x02\x00\x00")
            assert packet(conn)[0] == 0x82
            conn.sendall(b"\x90\x0e\x00\x01" + b"\x00"*12)
            conn.sendall(
                pub("house/light/alpha/state", "on") +
                pub("house/light/alpha/brightness", "128") +
                pub("house/light/alpha/supported_color_modes", '["brightness"]') +
                pub("house/switch/beta/state", "off") +
                pub("house/lock/gamma/state", "locked"))
            out = capture(fd, .5)
            assert b"\x1b[?1000h" in out and b"\x1b[?1006h" in out
            assert b"LIVE" in out and b"DIM" in out
            # Sidebar light screen; a fragmented SGR report crosses polling calls.
            report = sgr(3, 5)
            os.write(fd, report[:5])
            capture(fd, .16)
            os.write(fd, report[5:])
            assert b"light" in capture(fd)
            click(fd, 3, 4)  # All entities
            # Row selection does not operate devices; wheel moves focus.
            click(fd, 24, 5)
            silent(conn)
            os.write(fd, sgr(25, 5, 65))
            capture(fd)
            silent(conn)
            # Classic report opens slider, including a byte that looks like ASCII.
            os.write(fd, legacy(69, 4))
            assert b"LEVEL CONTROL" in capture(fd)
            os.write(fd, sgr(9, 10) + sgr(70, 10, 32) + sgr(70, 10, release=True))
            assert b"100%" in capture(fd)
            silent(conn)
            click(fd, 10, 13)  # Apply
            command(conn, "control/light/alpha/brightness", "255")
            # Cancel must not publish.
            click(fd, 69, 4)
            click(fd, 9, 10)
            click(fd, 24, 13)
            silent(conn)
            # Clicking the dimmer percentage opens the slider, not a toggle.
            assert b"LEVEL CONTROL" in click(fd, 56, 4)
            click(fd, 24, 13)
            silent(conn)
            # Click on/off text, using the exact same MQTT command as Space.
            click(fd, 53, 4)
            command(conn, "control/light/alpha/set", "off")
            silent(conn)
            conn.sendall(pub("house/light/alpha/state", "off"))
            capture(fd)
            click(fd, 53, 4)
            command(conn, "control/light/alpha/set", "on")
            silent(conn)
            conn.sendall(pub("house/light/alpha/state", "on"))
            capture(fd)
            # Malformed/modified reports and right-button events do not act.
            os.write(fd, b"\033[<0;0;6M" + b"\033[<99999;70;6M" +
                     sgr(69, 5, 4) + sgr(69, 5, 2) + legacy(69, 5, 3))
            capture(fd)
            silent(conn)
            # Switch action: exactly one command, not a second on release.
            click(fd, 69, 5)
            command(conn, "control/switch/beta/set", "on")
            silent(conn)
            conn.sendall(pub("house/switch/beta/state", "on"))
            capture(fd)
            click(fd, 53, 5)
            command(conn, "control/switch/beta/set", "off")
            silent(conn)
            # Locks retain explicit keyboard confirmation.
            assert b"UNLOCK?" in click(fd, 69, 6)
            silent(conn)
            click(fd, 24, 6)
            silent(conn)
            click(fd, 69, 6)
            os.write(fd, b"y")
            capture(fd)
            command(conn, "control/lock/gamma/set", "unlock")
            # Function bar still works, and ordinary keyboard quit restores modes.
            assert b"ALERT DETAIL" in click(fd, 63, 23)
            os.write(fd, b"q")
            assert packet(conn)[0] == 0xe0
            end = capture(fd)
            assert proc.wait(timeout=3) == 0
            assert b"\x1b[?1006l\x1b[?1002l\x1b[?1000l" in end
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()
        os.close(fd)

for args, term in [(["--demo"], "xterm"), (["--demo", "--mouse", "--no-mouse"], "xterm"),
                   (["--demo", "--mouse"], "linux")]:
    fd, proc = spawn(args, term=term)
    try:
        assert b"\x1b[?1000h" not in capture(fd)
        os.write(fd, b"q")
        assert proc.wait(timeout=3) == 0
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()
        os.close(fd)

# Compact screen: click Views then a screen row to open it.
fd, proc = spawn(["--demo", "--mouse"], 50, 27)
try:
    capture(fd)
    assert b"SCREENS" in click(fd, 2, 26)
    out = click(fd, 2, 5)
    assert b"DEVICE" in out and b"Level 50%" in out, out
    assert b"DEMO" in click(fd, 32, 4)
    assert b"LEVEL CONTROL" in click(fd, 35, 4)
    click(fd, 19, 15)  # Cancel in the compact 50x27 slider.
    os.write(fd, b"q")
    assert proc.wait(timeout=3) == 0
finally:
    if proc.poll() is None:
        proc.kill()
        proc.wait()
    os.close(fd)

print("Mouse: SGR and classic, fragmented reports, wheel, slider drag/apply/cancel, light and switch state toggles, lock confirmation, footer, compact and opt-out: OK")
