# Local fake broker + pseudo-terminal. No real devices are accessed.
import os, pty, socket, struct, subprocess, tempfile, time, threading, fcntl, termios, select

# Make ordinary PTY tests deterministic regardless of the host terminal.
os.environ["TERM"] = "xterm"

def packet(sock):
    def read(n):
        out=b''
        while len(out)<n:
            b=sock.recv(n-len(out))
            if not b: raise EOFError
            out+=b
        return out
    h=read(1)[0]; n=0; m=1
    while True:
        b=read(1)[0]; n+=(b&127)*m; m*=128
        if not b&128: break
    return h,read(n)

def pub(t,p):
    t=t.encode(); p=p.encode(); b=struct.pack('!H',len(t))+t+p
    assert len(b)<128
    return bytes([0x31,len(b)])+b

def spawn(args,cols,rows,env=None,cwd=None):
    m,s=pty.openpty(); fcntl.ioctl(s,termios.TIOCSWINSZ,struct.pack('HHHH',rows,cols,0,0))
    p=subprocess.Popen([os.path.abspath('./home')]+args,stdin=s,stdout=s,stderr=s,env=env,cwd=cwd); os.close(s); return m,p

def capture(m,seconds=.6):
    out=b''; until=time.monotonic()+seconds
    while time.monotonic()<until:
        if select.select([m],[],[],.05)[0]:
            try: out+=os.read(m,65536)
            except OSError: break
    return out

def done(m,p):
    os.write(m,b'q'); out=capture(m,.3); assert p.wait(timeout=3)==0; os.close(m)
    assert out.endswith(b'\x0f\x1b(B\x1b[0m\x1b[?7h\x1b[2J\x1b[H\x1b[?1049l\x1b[?25h'),out[-100:]

for c,r in [(80,24),(80,50),(132,43),(60,16)]:
    m,p=spawn(['--demo'],c,r); out=capture(m); assert b'DOMESTIC TELEMETRY' in out and b'Dishwasher delay' in out
    assert b'\x1b[%d;'%r in out
    fcntl.ioctl(m,termios.TIOCSWINSZ,struct.pack('HHHH',44,132,0,0)); out=capture(m); assert b'NOW / TARGET' in out
    done(m,p)
print('terminal sizes and live resize: OK')

# Compact screens, controls and resizing across the layout threshold.
for c,r in [(32,16),(40,25),(50,27),(59,24)]:
    m,p=spawn(['--demo','--charset=ascii'],c,r)
    out=capture(m,.25)
    assert b'ENTITIES' in out and b'DEVICE' in out and b'SCREENS' not in out
    assert b'32x16 minimum' not in out and b'ACTION' not in out
    os.write(m,b'\t'); out=capture(m,.25); assert b'SCREENS' in out
    os.write(m,b'k'); capture(m,.2)
    os.write(m,b'\r'); out=capture(m,.25); assert b'ALERT DETAIL' in out
    os.write(m,b'v'); capture(m,.25)
    os.write(m,b'/Kitchen\r'); capture(m,.25)
    os.write(m,b'\r'); out=capture(m,.25); assert b'LEVEL CONTROL' in out
    os.write(m,b'+'); capture(m,.2)
    os.write(m,b'\x1b'); capture(m,.2)
    fcntl.ioctl(m,termios.TIOCSWINSZ,struct.pack('HHHH',24,80,0,0))
    out=capture(m,.25); assert b'SCREENS' in out and b'ACTION' in out
    fcntl.ioctl(m,termios.TIOCSWINSZ,struct.pack('HHHH',r,c,0,0))
    out=capture(m,.25); assert b'ENTITIES' in out and b'SCREENS' not in out
    done(m,p)
print('compact navigation, alerts, level dialog and threshold resize: OK')

# Force locale and explicit modes; check the actual terminal output bytes.
for args,locale,expected in [
    (['--charset=vt100'],'C.UTF-8','vt100'),
    (['--charset=utf8'],'C','utf8'),
    (['--charset=ascii'],'C.UTF-8','ascii'),
    ([], 'C','vt100'),
    ([], 'en_US.UTF-8','utf8'),
    ([], 'en_US.ISO-8859-1','vt100'),
]:
    env=dict(os.environ,LC_ALL=locale)
    m,p=spawn(['--demo']+args,80,24,env=env)
    out=capture(m,.35)
    assert b'DOMESTIC TELEMETRY' in out
    if expected=='vt100':
        assert b'\x1b(0l' in out and b'qqqq' in out
        assert max(out)<128
        assert out.rfind(b'\x1b(B')>out.rfind(b'\x1b(0')
        # A long border should not incur a charset switch per glyph.
        assert out.count(b'\x1b(0')<out.count(b'q')
    elif expected=='utf8':
        assert '┌'.encode() in out and '─'.encode()*4 in out
        assert b'\x1b(0' not in out
    else:
        assert b'+----' in out or b'-----+' in out
        assert b'\x1b(0' not in out and max(out)<128
    done(m,p)
print('charset overrides, locale detection and graphics restoration: OK')

server=socket.socket();server.bind(('127.0.0.1',0));server.listen();server.settimeout(5)
errors=[]; received=[]
def broker():
    try:
        s,_=server.accept();s.settimeout(5)
        with s:
            h,b=packet(s);assert h==0x10 and b[:7]==b'\x00\x04MQTT\x04';s.sendall(b'\x20\x02\x00\x00')
            h,b=packet(s);assert h==0x82 and b'house/+/+/state' in b
            s.sendall(b'\x90\x0e\x00\x01'+b'\x00'*12)
            data=pub('house/light/kitchen/friendly_name','"Kitchen DA WM TP1 21 Common light"')+pub('house/light/kitchen/state','off')+pub('house/light/kitchen/supported_color_modes','["brightness"]')
            for byte in data: s.sendall(bytes([byte]))
            h,b=packet(s);assert h==0x30; n=int.from_bytes(b[:2],'big');received.append((b[2:2+n],b[2+n:]));s.sendall(pub('house/light/kitchen/state','on')+pub('house/light/kitchen/brightness','128'))
            h,b=packet(s);assert h==0x30; n=int.from_bytes(b[:2],'big');received.append((b[2:2+n],b[2+n:]))
            h,b=packet(s);assert h==0xe0
    except Exception as e:errors.append(e)
th=threading.Thread(target=broker,daemon=True);th.start()
with tempfile.TemporaryDirectory() as d:
    conf=os.path.join(d,'.home.cfg');open(conf,'w').write('127.0.0.1\n%d\n\n\nstrip DA_WM_TP1_21_COMMON\n'%server.getsockname()[1]);m,p=spawn([],80,24,cwd=d,env=dict(os.environ,HOME=d))
    capture(m,1)
    fcntl.ioctl(m,termios.TIOCSWINSZ,struct.pack('HHHH',24,81,0,0))
    out=capture(m,.3);assert b'Kitchen light' in out and b'LIVE' in out and b'DA WM TP1' not in out
    os.write(m,b' ');capture(m,1)
    os.write(m,b'\x1b[18~');out=capture(m,.3);assert b'LEVEL CONTROL' in out
    os.write(m,b'\x1b[F');capture(m,.2)
    os.write(m,b'\x1b');capture(m,.2) # cancel maximum, no publish
    os.write(m,b'\r');out=capture(m,.3);assert b'LEVEL CONTROL' in out
    os.write(m,b'\x1b[C');capture(m,.2)
    os.write(m,b'\r');capture(m,.3);done(m,p)
th.join(timeout=5);server.close();assert not errors,errors;assert received==[(b'control/light/kitchen/set',b'on'),(b'control/light/kitchen/brightness',b'129')],received
print('MQTT handshake, fragmented discovery, control and disconnect: OK')

# Regression: silent device and Linux console function keys.
def snapshot(m,cols=132,rows=43):
    fcntl.ioctl(m,termios.TIOCSWINSZ,struct.pack('HHHH',rows,cols,0,0))
    return capture(m,.3)
def press(m,keys):
    os.write(m,keys)
    return capture(m,.25)
# Entity selection uses the inverse bar only while the right pane is focused.
m,p=spawn(['--demo','--charset=vt100'],80,24)
out=capture(m,.4)
assert b'\x1b[0;1;37;46m\x1b(B Back door battery' in out
assert b'\x1b[0;1;31;46m\x1b(0~\x1b(B 14%' in out
press(m,b'\t')
out=snapshot(m,81,24)
assert b'\x1b[0;22;37;44m\x1b(B Back door battery' in out
assert b'\x1b[0;1;31;44m\x1b(0~\x1b(B 14%' in out
press(m,b'\t')
out=snapshot(m,82,24)
assert b'\x1b[0;1;37;46m\x1b(B Back door battery' in out
done(m,p)
print('right-pane focus-only entity selection and battery colours: OK')

server=socket.socket();server.bind(('127.0.0.1',0));server.listen();server.settimeout(5)
errors=[]; received=[]
def silent_broker():
    try:
        s,_=server.accept();s.settimeout(20)
        with s:
            assert packet(s)[0]==0x10;s.sendall(b'\x20\x02\x00\x00')
            assert packet(s)[0]==0x82;s.sendall(b'\x90\x0e\x00\x01'+b'\x00'*12)
            s.sendall(pub('house/light/a/state','off')+pub('house/light/b/state','off'))
            while True:
                h,b=packet(s)
                if h==0xe0: break
                if h==0xc0: s.sendall(b'\xd0\x00');continue
                assert h==0x30
                n=int.from_bytes(b[:2],'big');received.append((b[2:2+n],b[2+n:]))
                # Never send state updates in response to commands.
    except Exception as e: errors.append(e)
th=threading.Thread(target=silent_broker,daemon=True);th.start()
with tempfile.TemporaryDirectory() as d:
    open(os.path.join(d,'home.cfg'),'w').write('127.0.0.1\n%d\n\n\n'%server.getsockname()[1])
    m,p=spawn(['--charset=vt100','-c',os.path.join(d,'home.cfg')],80,24,cwd=d)
    assert b'LIVE' in capture(m,.6)
    press(m,b' ')
    assert b'Sent (unconfirmed): a = on' in snapshot(m)
    press(m,b'\x1b[B')
    assert b'Sent (unconfirmed)' not in snapshot(m,131)
    press(m,b' ')
    assert b'Sent (unconfirmed): b = on' in snapshot(m)
    press(m,b'\x1b[[A')
    assert b'Tab panels;' in snapshot(m,131)
    press(m,b'\x1b[[B');press(m,b'light/a\r')
    assert b'1/2 entities' in snapshot(m)
    press(m,b'\x1b');press(m,b'\x1b[[C')
    assert b'CTL ' in snapshot(m,131)
    press(m,b'\x1b[[D')
    out=snapshot(m);assert b'1/2 entities' in out and b'Entity hidden' in out
    press(m,b'\x1b[[E')
    out=snapshot(m,131);assert b'2/2 entities' in out and b'Showing hidden entities' in out
    press(m,b'\x1b[H');press(m,b'\x1b[[D')
    assert b'Entity unhidden' in snapshot(m)
    press(m,b'\x1b[[D');press(m,b'\x1b[17~')
    assert open(os.path.join(d,'HOME.HID')).read()=='light/a\n'
    press(m,b'\x1b[[D');press(m,b'\x1b[17~')
    assert open(os.path.join(d,'HOME.HID')).read()==''
    press(m,b'\x1bOP');assert b'Tab panels;' in snapshot(m,131)
    press(m,b'\x1bOQ');press(m,b'\r');press(m,b' ')
    assert b'Sent (unconfirmed)' in snapshot(m)
    capture(m,5.2)
    assert b'Sent (unconfirmed)' not in snapshot(m,131)
    done(m,p)
th.join(timeout=5);server.close();assert not errors,errors
assert received==[(b'control/light/a/set',b'on'),(b'control/light/b/set',b'on'),(b'control/light/a/set',b'on')],received
print('silent command, transient status, console/xterm keys and hidden list: OK')


# Custom views remain independent of discovery; exercise left pane on narrow screens.
with tempfile.TemporaryDirectory() as d:
    conf = os.path.join(d, "screens.cfg")
    with open(conf, "w") as f:
        f.write("localhost\n1883\n\n\n"
                "exclude freezer\nstrip (Diagnostic)\nstrip (*)\nstrip lights\n"
                "[Security]\ninclude lock/\n"
                "[Lighting]\ninclude KITCHEN LIGHTS\n"
                "[Laundry]\ninclude washer_cycle\ninclude laundry\nexclude cycle\n"
                "[Everything else]\nexclude light/\n")
    m, p = spawn(['--demo', '-c', conf, '--charset=vt100'], 80, 24)
    out = capture(m)
    assert b'12/12 entities' in out and b'Security' in out and b'Lighting' in out
    assert b'\x1b[0;1;33;44m' in out and b'>Security' in out
    assert b'\x1b[0;22;30;46m\x1b(B ENTITIES ' in out, out[:1000]
    press(m, b'\t')
    out = snapshot(m, 60, 16)
    assert b'\x1b[0;22;30;46m\x1b(B SCREENS ' in out
    press(m, b'\x1b[B')  # Security
    out = snapshot(m, 80, 24)
    assert b'1/12 entities' in out and b'Front door' in out and b'Kitchen lights' not in out
    press(m, b'\x1b[B')
    out = snapshot(m, 60, 16)
    assert b'1/12 entities' in out and b'Kitchen' in out and b'Kitchen lights' not in out and b'Front door' not in out
    press(m, b'\x1b[B')
    out = snapshot(m, 80, 24)
    assert b'1/12 entities' in out and b'Laundry switch' in out and b'Washer cycle' not in out
    press(m, b'\x1b[B')
    out = snapshot(m, 60, 16)
    assert b'11/12 entities' in out
    press(m, b'\x1b[H')
    press(m, b'\x1b[B')  # All Entities, immediately below Alerts
    out = snapshot(m, 80, 24)
    assert b'12/12 entities' in out
    press(m, b'\x1b[F')
    out = snapshot(m, 60, 16)
    assert b'Other' in out and b'0/12 entities' in out
    done(m,p)
print('custom screens, global exclusions, focus and narrow-screen scrolling: OK')

with tempfile.TemporaryDirectory() as d:
    result = subprocess.run([os.path.abspath('./home')], cwd=d,
                            env=dict(os.environ, HOME=d), capture_output=True)
    assert result.returncode == 1 and b'.home.cfg' in result.stderr
    conf = os.path.join(d, 'bad.cfg')
    with open(conf, 'w') as f:
        f.write('localhost\n1883\n\n\n[Lighting]\ninclude \n')
    result = subprocess.run([os.path.abspath('./home'), '-c', conf], capture_output=True)
    assert result.returncode == 1 and b'line 6' in result.stderr
print('default home path and malformed config diagnostics: OK')

# Nest: verify quick keys and slider preserve half-degree MQTT payloads.
server = socket.socket()
server.bind(('127.0.0.1', 0))
server.listen()
server.settimeout(5)
errors, received = [], []

def nest_broker():
    try:
        s, _ = server.accept()
        s.settimeout(10)
        with s:
            assert packet(s)[0] == 0x10
            s.sendall(b'\x20\x02\x00\x00')
            assert packet(s)[0] == 0x82
            s.sendall(b'\x90\x0e\x00\x01' + b'\x00' * 12)
            base = 'house/climate/nest_thermostat/'
            s.sendall(pub(base+'state', 'heat') + pub(base+'temperature', '22'))
            while True:
                h, b = packet(s)
                if h == 0xe0: break
                if h == 0xc0:
                    s.sendall(b'\xd0\x00')
                    continue
                assert h == 0x30
                n = int.from_bytes(b[:2], 'big')
                received.append((b[2:2+n], b[2+n:]))
                s.sendall(pub(base+'temperature', b[2+n:].decode()))
    except Exception as e:
        errors.append(e)

th = threading.Thread(target=nest_broker, daemon=True)
th.start()
with tempfile.TemporaryDirectory() as d:
    conf = os.path.join(d, '.home.cfg')
    with open(conf, 'w') as f:
        f.write('127.0.0.1\n%d\n\n\n' % server.getsockname()[1])
    m, p = spawn([], 80, 24, cwd=d, env=dict(os.environ, HOME=d))
    assert b'LIVE' in capture(m, .6)
    press(m, b'+') # 22.5
    press(m, b'-') # 22
    assert b'STEP 0.5' in press(m, b'\r')
    press(m, b'\x1b[C') # 22.5
    press(m, b'\x1b[C') # 23
    press(m, b'\x1b[D') # 22.5
    press(m, b'\r')
    press(m, b'\r')
    press(m, b'-') # 22
    press(m, b'-') # 21.5
    press(m, b'\r')
    done(m, p)
th.join(timeout=5)
server.close()
assert not errors, errors
assert received == [(b'control/climate/nest_thermostat/temperature', v)
                    for v in (b'22.5', b'22', b'22.5', b'21.5')], received
print('Nest half-degree shortcuts and slider MQTT payloads: OK')

# Actual MQTT RETAIN bit, live transitions and reconnect. Drive the broker
# directly from the test thread so updates have deterministic ordering.
server = socket.socket()
server.bind(('127.0.0.1', 0)); server.listen(); server.settimeout(5)
with tempfile.TemporaryDirectory() as d:
    conf = os.path.join(d, 'home.cfg')
    with open(conf, 'w') as f:
        f.write('127.0.0.1\n%d\n\n\n' % server.getsockname()[1])
        f.write('alert_transition washer*running on off "Washer finished"\n')
        f.write('alert_state garage_door = open "Garage door open"\n')
    m,p = spawn(['-c',conf,'--charset=vt100'],132,43,cwd=d)
    def accept_alert_broker():
        s,_ = server.accept(); s.settimeout(5)
        assert packet(s)[0] == 0x10
        s.sendall(b'\x20\x02\x00\x00')
        assert packet(s)[0] == 0x82
        s.sendall(b'\x90\x0e\x00\x01'+b'\x00'*12)
        return s
    def send_state(s, key, value, retain=True):
        data = pub('house/'+key+'/state',value)
        s.sendall(data if retain else b'\x30'+data[1:])
    s = accept_alert_broker()
    washer = 'binary_sensor/washer_running'
    battery = 'sensor/door_battery'
    garage = 'binary_sensor/garage_door'
    send_state(s,washer,'on'); send_state(s,washer,'off')
    send_state(s,battery,'14'); send_state(s,garage,'open')
    s.sendall(pub('house/light/kitchen/state','on')+
              pub('house/light/kitchen/supported_color_modes','["brightness"]')+
              pub('house/light/kitchen/brightness','128'))
    capture(m,.4)
    out = snapshot(m,131,43)
    assert b'50%' in out and b'14%' in out and b'====' not in out, out[-2000:]
    assert b'\x1b[0;1;31;44m\x1b(B Alerts (2)' in out and out.index(b'Alerts (2)') < out.index(b'All entities')
    # Bright foregrounds must stay bright when converted to gauge fills.
    assert b'\x1b(0~\x1b(B 14%' in out
    assert b'\x1b[0;30;101m  ' in out
    assert b'\x1b[0;30;103m        ' in out
    assert b'\x1b[0;1;33;44m' in out
    for raw, pct, bg, fg, length in [('64', b'25%', 101, 31, 4),
                                      ('255', b'100%', 107, 37, 15),
                                      ('128', b'50%', 103, 33, 8)]:
        s.sendall(pub('house/light/kitchen/brightness',raw))
        capture(m,.2)
        snapshot(m,131,43)
        out = snapshot(m,132,43)
        assert b'on '+pct in out
        assert ('\x1b[0;30;%dm' % bg).encode()+b' '*length in out
        assert ('\x1b[0;1;%d;44m' % fg).encode() in out
    # Medium battery alone must render yellow text, dot and solid fill.
    s.sendall(pub('house/light/kitchen/state','off'))
    send_state(s,battery,'40',False)
    capture(m,.2)
    snapshot(m,131,43)
    out = snapshot(m,132,43)
    assert b'\x1b[0;1;33;44m\x1b(0~\x1b(B Battery: 40%' in out
    assert any((b'\x1b[0;1;33;%dm\x1b(0~\x1b(B 40%%' % bg) in out
               for bg in (44, 46, 47)), out[:3000:]
    assert b'\x1b[0;30;103m      ' in out
    assert b'\x1b[0;30;43m' not in out
    send_state(s,battery,'14',False)
    capture(m,.2)
    snapshot(m,131,43)
    press(m,b'\x1b[19~')
    out = snapshot(m,132,43)
    assert b'2 active / 0 events' in out and b'Low battery' in out
    assert b'Garage door open' in out and b'Washer finished' not in out
    assert b'Use arrow keys in Alerts to select an entry.' in out
    assert b'\x1b[0;1;37;46m\x1b(B WARN' not in out
    assert b'\x1b[0;1;37;44m' in out
    press(m,b'\x1b[B')
    out = snapshot(m,131,43)
    assert b'\x1b[0;1;37;46m\x1b(B WARN' in out and b'Use arrow keys in Alerts' not in out
    press(m,b'\t')
    out = snapshot(m,132,43)
    assert b'\x1b[0;1;37;46m\x1b(B WARN' not in out and b'Use arrow keys in Alerts' in out
    press(m,b'\t')
    press(m,b'\x1b[19~')  # leave Alerts; active conditions remain, now white
    out = snapshot(m,131,43)
    assert b'\x1b[0;1;37;44m\x1b(B Alerts (2)' in out
    send_state(s,garage,'open',False)  # duplicate condition is not new
    capture(m,.2)
    send_state(s,washer,'on',False); send_state(s,washer,'off',False)
    send_state(s,washer,'off',False)
    capture(m,.3)
    out = snapshot(m,132,43)
    assert b'\x1b[0;1;31;44m\x1b(B Alerts (3)' in out
    press(m,b'\x1b[19~')
    out = snapshot(m,131,43)
    assert b'2 active / 1 events' in out and b'Washer finished' in out
    press(m,b'\r') # no selection: do not acknowledge anything
    out = snapshot(m,132,43); assert b'2 active / 1 events' in out
    press(m,b'\x1b[F'); press(m,b'\r') # acknowledge event only
    out = snapshot(m,130,43); assert b'2 active / 0 events' in out
    send_state(s,battery,'80',False); send_state(s,garage,'closed',False)
    send_state(s,washer,'on',False); send_state(s,washer,'off',False)
    capture(m,.3)
    out = snapshot(m,131,43); assert b'0 active / 1 events' in out
    press(m,b'r'); assert packet(s)[0] == 0xe0; s.close()
    s = accept_alert_broker()
    send_state(s,washer,'on'); send_state(s,washer,'off')
    capture(m,.3)
    out = snapshot(m,132,43); assert b'0 active / 1 events' in out
    press(m,b'\x1b[20~'); out = snapshot(m,131,43)
    assert b'0 active / 0 events' in out
    done(m,p); assert packet(s)[0] == 0xe0; s.close()
server.close()
print('alerts UI, battery colours, inline dimmer gauge, RETAIN bit, reconnect and acknowledgement: OK')

# Linux console cannot display bright backgrounds; use full bright glyphs.
for mode, block in [('vt100', b'\x1b(U'+b'\xdb'*8),
                    ('utf8', '█'.encode()*8), ('ascii', b'#'*8)]:
    m,p=spawn(['--demo','--charset='+mode],132,43,
              env=dict(os.environ,TERM='linux',LC_ALL='C'))
    out=capture(m,.4)
    assert b'\x1b[0;1;33;40m' in out and block in out
    assert b'\x1b[0;30;103m' not in out
    done(m,p)
print('Linux console bright gauge fallbacks: OK')
