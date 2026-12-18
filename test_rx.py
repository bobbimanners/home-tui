# Test the real MQTT parser and the terminal's single-cell update path.
import os, pty, socket, struct, subprocess, tempfile, time, threading, fcntl, termios, select


def packet(sock):
    def read(n):
        data = b''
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
        n += (b & 127) * m
        if not b & 128:
            return h, read(n)
        m *= 128


def capture(fd, duration):
    out = b''
    end = time.monotonic() + duration
    while time.monotonic() < end:
        if select.select([fd], [], [], .03)[0]:
            try:
                out += os.read(fd, 65536)
            except OSError:
                break
    return out


with socket.socket() as server, tempfile.TemporaryDirectory() as d:
    server.bind(('127.0.0.1', 0))
    server.listen()
    server.settimeout(3)
    conf = os.path.join(d, 'home.cfg')
    with open(conf, 'w') as f:
        f.write('127.0.0.1\n%d\n\n\n' % server.getsockname()[1])
    m, s = pty.openpty()
    fcntl.ioctl(s, termios.TIOCSWINSZ, struct.pack('HHHH', 27, 50, 0, 0))
    p = subprocess.Popen([os.path.abspath('./home'), '-c', conf, '--charset=ascii'],
                         stdin=s, stdout=s, stderr=s, cwd=d,
                         env=dict(os.environ, TERM='xterm'))
    os.close(s)
    try:
        conn, _ = server.accept()
        with conn:
            conn.settimeout(3)
            assert packet(conn)[0] == 0x10
            conn.sendall(b'\x20\x02\x00\x00')
            assert packet(conn)[0] == 0x82
            conn.sendall(b'\x90\x0e\x00\x01' + b'\x00' * 12)
            topic = b'house/light/a/state'
            body = struct.pack('!H', len(topic)) + topic + b'off'
            pub = bytes([0x31, len(body)]) + body
            conn.sendall(pub)
            out = capture(m, .35)
            assert b'RX ' in out and b'LIVE' in out
            # Let the spinner go idle; no further output once it has stopped.
            idle = capture(m, 2.2)
            cursor = b'\x1b[1;49H'
            assert cursor in idle and idle.endswith(b'.'), idle
            assert capture(m, .2) == b''
            # A partial packet must not move the spinner.
            conn.sendall(pub[:-1])
            assert capture(m, .25) == b''
            # Duplicate values must move it, using precisely one cell update.
            conn.sendall(pub[-1:])
            out = capture(m, .25)
            assert out.startswith(cursor) and out.endswith(b'/'), out
            assert out.count(b'H') == 1 and len(out) < 40, out
            # A PINGRESP is not application data and must not animate RX.
            conn.sendall(b'\xd0\x00')
            assert capture(m, .15) == b''
            # A full redraw should retain the spinner state.
            fcntl.ioctl(m, termios.TIOCSWINSZ, struct.pack('HHHH', 25, 80, 0, 0))
            out = capture(m, .25)
            assert b'RX ' in out and b'ALERTS' in out and b'/' in out
            os.write(m, b'q')
            assert packet(conn)[0] == 0xe0
            assert p.wait(timeout=3) == 0
    finally:
        if p.poll() is None:
            p.kill()
            p.wait()
        os.close(m)
print('MQTT RX indicator: fragmented and duplicate messages, single cell, idle, keepalive, resize: OK')
