# HOME 0.8.4 — Domestic Telemetry System

A cassette-futurist MQTT home automation console for Linux, designed for a
future MS-DOS port. Inspired by Zapple-II HOME.COM 0.5. No Home Assistant API,
GUI toolkit, ncurses, MQTT library, Python runtime, or background process is
required. The executable uses a small MQTT 3.1.1 client and POSIX TCP/terminal
backends. Python 3 is used only for the integration test.

## Build and run

    make
    ./home --demo
    cp home.cfg.example ~/.home.cfg
    chmod 600 ~/.home.cfg
    # Edit ~/.home.cfg for your broker.
    ./home

A C compiler and make are sufficient on Linux. `make test` additionally needs
Python 3. Use an ANSI-compatible terminal (Linux console, xterm or SSH).

### Mouse (0.8.3–0.8.4)

    ./home --mouse
    ./home --demo --mouse

Opt in to xterm-style mouse reporting when running in a compatible terminal
emulator, locally or over SSH. Both SGR decimal-coordinate reports and the
original X11 byte-coordinate reports are decoded, including wheel and
button-motion events. Old terminals may omit dragging or wheel reporting;
the classic encoding cannot address cells beyond 223. No extra libraries
are needed. Mouse reporting is off by default; use `--no-mouse` to override
`--mouse`. Native Linux consoles and DOS retain keyboard-only operation.

- Click a screen name to open it, or an entity or alert row to select it.
- Scroll the wheel over a pane to move its selection three rows at a time.
- Click the actual `on` or `off` state of a light or switch to toggle it
  (same as Space), including dimmable lights. Clicking a dimmer's percentage
  or DIM action opens its level dialog instead. This works in compact mode too.
- Click the ACTION label to toggle or open available device controls.
  Lock/unlock uses the ordinary keys internally; unlocking still requires Y.
  SELECT entities retain keyboard +/- for stepping options.
- Click a brightness/detail gauge to open the level dialog. For absolute
  dimmer and thermostat levels, click or drag the slider to preview a value;
  click Enter Apply or Esc Cancel. Relative-only number levels have
  clickable [-], [+] and [Close] controls and never publish on a drag.
- Click the function-key bar or the ALERTS counter. In compact mode the
  mouse footer includes Views, Find, Toggle, Level and Quit.
- Keyboard shortcuts remain available. With mouse reporting enabled, most
  terminal emulators use Shift+drag for ordinary text selection.

Mouse reports are disabled on ordinary exit and handled termination signals.
The terminal's own mouse support is required; HOME does not read a mouse
device or require X11, GPM or curses.

### MQTT activity (0.8.2)

The top-right `RX` spinner advances once per poll containing valid incoming
MQTT PUBLISH messages, even when their values are unchanged. It returns to
a dim dot after approximately one to two seconds without traffic. It is
not a keepalive or connection indicator (see LIVE/OFFLINE for that), and
is omitted in demo mode. Activity-only updates write a single character
cell without sorting, composing or comparing the rest of the display.

### CPU use on slower machines (0.8.1)

The 80 ms input/MQTT polling interval is unchanged. Idle polling no longer
rebuilds the entity list or composes/diffs the framebuffer. Discovery, changes
in entity names or visibility, and filter changes invalidate the sorted list;
ordinary state and attribute changes only invalidate the display. Unchanged
MQTT values do neither. Keyboard input, terminal resizing, connection status
and status-message expiration independently invalidate the display. Alert
conditions retain their existing dirty flag and are refreshed on state or name
changes. MQTT keepalives and timeout processing continue on every poll.

`make test` includes a deterministic invalidation test that counts redraws
and sorts across idle polling, duplicate telemetry and UI changes.

### Terminal character sets

    ./home --charset=auto    # default: inspect LC_ALL, LC_CTYPE, LANG
    ./home --charset=vt100   # DEC Special Graphics; old xterm/Linux console
    ./home --charset=utf8    # Unicode box drawing (utf-8 also accepted)
    ./home --charset=ascii   # +, - and | box drawing

Auto chooses UTF-8 when the effective locale environment names UTF-8/UTF8,
otherwise VT100. A terminal's actual encoding can differ from its locale;
use an explicit override in that case. ASCII changes the border glyphs, not
other ANSI terminal controls. VT100 groups graphics runs, restores ASCII at
frame boundaries and uses traditional bold SGR text colours. Output is 7-bit
except for direct PC full-block glyphs on the non-UTF-8 Linux console.
No additional libraries are required. On Slackware 8.1, try `./home --charset=vt100`.

The clock falls back to ANSI C `time()` when `CLOCK_MONOTONIC` is missing
or the monotonic clock call fails. Changing the system clock can affect
MQTT timeouts in this fallback mode. If an older libc provides the clock
but requires librt, build with `make LDLIBS=-lrt`, or use
`make CPPFLAGS=-DHOME_NO_MONOTONIC` to force the fallback (clean first).

### Configuration

Linux now defaults to `$HOME/.home.cfg`, irrespective of the current working
directory. To migrate an existing configuration (if the destination does not
already exist): `cp home.cfg ~/.home.cfg && chmod 600 ~/.home.cfg`.
`./home -c /path/to/home.cfg` overrides the default. If HOME is unset, use `-c`.
The hidden-list filename remains `HOME.HID` in the working directory, preserving
v0.3.1 behavior; use `-H /path/to/HOME.HID` for a shared preference file.
Demo mode is offline, never publishes commands or writes the hidden list;
`./home --demo -c home.cfg.example` previews custom screens using sample entities.

The first four lines retain the Zapple-II configuration format: broker hostname
or IP, decimal port, username, password. Leave the last two lines blank for
anonymous access. Optional global `include substring` and `exclude substring`
lines follow. Global includes OR-match the domain/entity key; exclusions override
includes and also match friendly names. Global rules apply to every view.
Lines beginning with # after the credentials are comments.

### Alerts and percentage levels (v0.7)

Battery percentages are detected automatically for numeric `sensor/` entities
whose original key or friendly name contains the word `battery`. Obvious
voltage, temperature, charging, capacity and other non-level metrics are
excluded; this is a heuristic, not Home Assistant device-class metadata.
Low battery (0–20%, inclusive) is bright red and creates an active alert;
above 20 through 60% is bright yellow; above 60% is bright green. Override the
thresholds using `battery_low 20` and `battery_medium 60` before any named screen.
Dimmable lights display the reported brightness as a rounded percentage,
not a target. The raw MQTT command range remains 0–255. Wide screens have
inline gauges for both brightness and batteries; narrow screens retain the
percentage and the detail gauge. Battery percentages have a coloured bullet
(CP437 / Unicode / DEC graphics, or `*` in ASCII mode). All gauges use solid
inverse-video spaces on a black track on terminals with bright backgrounds.
Dimmer text and gauges share one palette: 0% grey, 1–33% bright red,
34–66% bright yellow, 67–100% bright white. No brown for dimmers.
On the Linux console (`TERM=linux`) and DOS, bright fills use solid
foreground blocks instead of dim or blinking backgrounds; ASCII mode on
these backends uses `#` for bright fills. Battery dots, percentages and gauges
share the same bright red/yellow/green palette.

Alerts is the first built-in view, above All Entities (the startup view).
F8 opens it (F8 again returns to All Entities). Its sidebar entry is bright
red when a new condition or transition has occurred since the last visit;
otherwise it is white. Viewing Alerts clears the new-alert indicator, not
active conditions or event history. A condition that resolves and recurs is
new again; repeat telemetry is not. The indicator is session-local. After a
manual reconnect clears the entity database, rediscovered active conditions
are considered new. The header displays active/event counts.
Active conditions are recalculated from known states and vanish when resolved;
Alert rows are white and initially unselected; arrow keys select a row with
an inverse-video highlight only while the right pane is focused. Enter acknowledges
the selected event and F9 clears the event history only. Entity rows use the
same focus-only highlight, preserving battery and dimmer gauge colours. Esc clears the
alert selection. Use the usual navigation keys. Events are session-local, newest first, with
128 retained entries; the oldest is evicted if full. Active count includes all
matching conditions, but only the first 128 are listed. Offline conditions
are last-known states, not proof of current safety. No alerts are persisted.
The global discovery filters still apply; Hide and per-screen filters do not
silence alerts. Rules are optional; automatic low-battery detection works
with existing configs. Put rules before any `[screen]`:

```text
alert_state garage_door = open "Garage door open"
alert_state water_leak = on "Water leak detected"
alert_state freezer_temperature > -12 "Freezer too warm"
alert_transition samsung_washer*running on off "Washing machine finished"
alert_transition samsung_dryer*running on off "Dryer finished"
alert_transition dishwasher*running on off "Dishwasher finished"
```

Patterns are case-insensitive substrings of original entity keys or friendly
names; `*` matches any sequence. Use quotes for tokens containing spaces.
State operators: `=`, `==`, `!=`, `<`, `<=`, `>`, `>=` (ordering is numeric;
equality is case-insensitive text). The `=` may be omitted for equality.
Transition rules require exact previous
and new state tokens (case-insensitive). Labels with spaces must be quoted.
Rules are limited to 64; multiple matching rules can create multiple alerts.
First observations and retained MQTT PUBLISH packets establish a baseline,
never a completion event. A reconnect resets baselines but retains event
history. Transitions while disconnected cannot be reconstructed. Use exact
running-state topics and verify their real state values before relying on
completion alerts. HOME is not a safety-critical alarm system.

### Display-name cleanup

Add one `strip` line per unwanted word or phrase after the four broker lines
and before the first named screen, for example:

```text
strip DA_WM_TP1_21_COMMON
strip common
```

Matching is case-insensitive and uses whole words or phrases, treating spaces,
underscores and hyphens as equivalent separators. Repeated occurrences are
removed, with redundant adjacent separators removed too. Rules are applied in
configuration order. Up to 64 strip rules are supported by default. For example,
`Laundry Room Samsung Washer DA WM TP1 21 Common Power` displays as
`Laundry Room Samsung Washer Power`. The same rules apply to fallback labels
when a friendly name is missing. Empty results retain the original label.

To remove a complete parenthesized phrase (including its brackets), use
`strip (Diagnostic)` or `strip (DA_WM_TP1_21_COMMON)`. To remove every
balanced parenthesized group, including nested groups, use `strip (*)`.
For example, `Washer (Laundry Room) Power` becomes `Washer Power`.
The wildcard is specific to parentheses; no general regex syntax is used.
Put parenthetical rules before any ordinary rules that would alter their
contents. Parenthetical rules are optional; existing rules are unchanged.

Only the displayed label and its sort order change. Original entity IDs, MQTT
commands, hidden-list keys and include/exclude filters are untouched. Find
matches both original and cleaned names. Restart HOME to reload the rules.

### Custom screens

Append named sections after the global rules, for example:

```text
[Security]
include lock/
include ring
include camera/
exclude battery

[Lighting]
include light/

[Laundry]
include samsung_washer
include samsung_dryer
include laundry
exclude diagnostic
```

Each `[name]` begins a new screen. Local includes OR-match the key or friendly
name (case-insensitive literal substrings); any matching local exclusion wins.
A screen with only exclusions starts with all globally admitted entities, and
an empty screen has no additional filtering. Entities can belong to multiple
screens. Screen rules never alter subscriptions or discovery, and are combined
with global filters, hidden state, controls-only mode and search. Global rules
must precede the first named section. Up to 16 custom screens, each with up to
64 rules, are supported by default; names may contain up to 47 bytes. Invalid
configuration reports a line number. Restart HOME to reload configuration.

Custom screens appear after All entities and before the built-in domains, in
configuration order. Custom screens have yellow labels and a `>` marker; built-in
domains remain cyan. Tab or Left focuses the screens pane, Up/Down selects a
screen immediately, and Right or Tab returns to the entity pane. Page Up/Down
and Home/End navigate either focused pane. A bright white border and inverse
cyan title identify the focused pane. The active selection has a cyan background;
right-pane rows are not highlighted when the left pane has focus. The sidebar scrolls automatically, with arrows
when more screens are off-screen. Both panes remain available at 60 columns.

The Linux HOME.HID file contains one key per line, **not** CP/M 128-byte records.
Filters and hidden entities are presentation preferences, not access controls.

## UI

v0.3.1 clears the application screen on exit before restoring the alternate
screen, leaving a clean prompt on consoles without alternate-screen support.

v0.3 fixes Linux console F1–F5 (`ESC [[ A` through `ESC [[ E`),
while preserving xterm and conventional VT-style function keys. Command
feedback is transient (five seconds or the next key), and explicitly says
"unconfirmed". No state response is required to use another control.
State changes are still driven only by incoming MQTT messages. Hidden-list
changes report success or failure; revealed hidden entities retain their `*`
marker. Changing a domain or filter starts at the first matching entity.

The same logical character/attribute screen can be rendered on Linux or DOS.
The layout uses the backend-reported dimensions, not fixed 80-column constants.
The Linux backend follows terminal resizing; 80x24, 80x25, 80x43/50 and 132-column
modes use the same layout. At >=100 columns an extra Now/Target column appears;
the scrolling sidebar stays visible at widths of 60 columns or more.
At 32–59 columns HOME uses a full-width entity list or screen picker,
with Tab/left/right switching panes and Enter opening the selected screen.
The ACTION column is omitted in compact mode; detail gauges and level
controls remain available. The shared minimum is 32x16.
Linux caps the framebuffer at 240x120 for 16-bit-friendly allocation. PC-style
blue panels, cyan highlights and CP437 line art (mapped to UTF-8, VT100 or ASCII on Linux).
Non-ASCII entity text is currently replaced with `?` rather than pretending to
support a complete Unicode-to-DOS conversion.

| Key | Action |
|---|---|
| Tab / left / right | Switch focus between screens and entity list |
| Up/down or K/J | Navigate focused panel |
| PgUp/PgDn or U/D | Page through focused pane |
| Home/End | First/last item in focused pane |
| F1 / ? | Toggle help line |
| Ctrl-L | Force a complete screen repaint, preserving the current UI state |
| F2 / / | Live name/key search; Enter ends editing; Esc outside search clears |
| F3 / F | Controls-only toggle |
| F4 / H | Hide/unhide selected entity |
| F5 / A | Show/hide hidden entities |
| F6 / S | Save hidden list |
| Space | Toggle light or switch |
| F7 / Enter | Open level control for supported entity |
| F8 / V | Open Alerts / return to All Entities |
| F9 / A / Enter (Alerts) | Acknowledge all / selected event |
| + / - | Adjust dimmable light, Nest setpoint, select or number |
| L / O | Lock / unlock (unlock asks Y confirmation) |
| R | Reconnect and rediscover (clears old states) |
| F10 / Q | Quit, saving hidden changes |
| X | Quit without saving |

### Level control

The detail panel displays a live bar for dimmable lights, the supported Nest
thermostat and number entities with valid range telemetry. F7 or Enter opens a
larger character-cell control. For absolute controls, Left/Right (or Down/Up)
adjust one brightness unit or 0.5 C; +/- adjusts by 26 brightness units or 0.5 C, and Home/End
select minimum/maximum. Enter sends the preview; Esc cancels without publishing.
The gauge distinguishes the preview from the last reported device value. A
brightness of zero publishes `off` to `/set`; 1–255 publishes `/brightness`.
The device's actual physical minimum illumination may differ. The thermostat
uses half-degree steps within the 15–26 C client range, narrowed if valid
`min_temp` and `max_temp` attributes are received (rounded inward to the half-degree grid).
The bridge must accept decimal temperature payloads, e.g. `22.5`.
Existing immediate +/- shortcuts also use half-degree steps.

Number entities need both `min` and `max` attributes and a numeric state in that
range. Optional `step` is displayed if valid. Their dialog is a live gauge:
Left/Right or +/- sends one relative decrease/increase command immediately;
Enter or Esc closes it (already published commands cannot be undone). It does
not invent an absolute-value command or a default range. Missing bounds mean
no gauge, but existing relative shortcuts remain available. State is never
optimistically updated. Optional attribute topics must actually be exported by
the HA statestream configuration; simply subscribing does not create them.

## Protocol

Works with the existing Zapple-II Home Assistant statestream / MQTT bridge:

* `house/+/+/state`, `house/+/+/friendly_name`
* `house/climate/+/current_temperature`, `house/climate/+/temperature`
* `house/weather/+/temperature`
* `house/light/+/brightness`, `house/light/+/supported_color_modes`
* Optional: `house/number/+/min`, `house/number/+/max`, `house/number/+/step`
* Optional: `house/climate/+/min_temp`, `house/climate/+/max_temp`

Rejection of optional subscriptions does not prevent connecting to the broker.

Dimmer capability is inferred from advertised supported colour modes, as in
v0.7.3. An off light can be adjusted even if brightness is null or has never
been received. An on light without numeric brightness has no gauge or level
adjustment until numeric telemetry arrives. Some RGB devices advertise colour
capability without actually supporting brightness (e.g. collar lights); these
may still offer an off-state slider. No device-specific exception is applied.

Entity names and attributes may arrive before state. Only entities with a state
are displayed. Friendly names support plain strings and basic quoted JSON
strings. State updates remain authoritative; commands do not optimistically
modify state. Discovery assumes retained state messages or subsequent updates.

Commands are non-retained QoS 0 publishes:

| Domain | Topic suffix under `control/<domain>/<entity>` | Payload |
|---|---|---|
| light/switch | `/set` | `on` or `off` |
| dimmable light | `/brightness` | integer 1–255, step 26 (off + sends 26) |
| lock | `/set` | `lock` or `unlock` |
| climate/nest_thermostat only | `/temperature` | setpoint, 15–26 C, step 0.5 |
| select | `/set` | `next` or `previous` |
| number | `/set` | `increase` or `decrease` |

The existing HA bridge decides which commands are authorized. In particular,
number control will do nothing if its server-side allowlist is empty. The
client cannot infer that allowlist and displays potential rather than granted
controls. Unknown/unavailable states prevent commands. Unlocking requires
confirmation and rechecks the target entity. QoS 0 publish success does not
prove a device executed the command.

MQTT 3.1.1, clean session, broker-assigned client ID, QoS 0, 30-second keepalive,
plain TCP only. Manual reconnect with R; no TLS, offline command queue or
automatic retry. Use a trusted private LAN and broker ACLs; credentials travel
in cleartext. Do not expose this broker to the Internet. In production consider
TLS on a gateway or a future TLS backend. No live Home Assistant instance was
used during development.

## Source organization / DOS port

| File | Responsibility |
|---|---|
| `home.h` | Shared types, screen cells, normalized keys and backend contracts |
| `model.c` | Entity discovery/filtering, config, persistence, command construction |
| `alerts.c` | Portable alert rules, thresholds, active conditions and event history |
| `mqtt.c` | Portable packet codec, incremental receive parser, keepalive/session |
| `ui.c` | Shared adaptive character-cell UI, keyboard actions and main loop |
| `netunix.c` | POSIX sockets, DNS, nonblocking reads, clock with ANSI C fallback |
| `termunix.c` | POSIX termios, Unix config path, terminal size, ANSI output, selectable box drawing |

Shared sources compile with strict C89. The two Unix backends are the intended
replacement points for a DOS packet-driver/Watt-32 or mTCP backend and a BIOS
or direct video-memory backend. The DOS backend should implement `platform_config_path()` using its own file naming convention. Custom screen rules are dynamically allocated per screen; the shared configuration parser and matching logic are ANSI C. The DOS terminal-size implementation should
read the active text mode, allocate the shared screen, and report rows/cols.
The UI's PC attribute bytes and CP437 line glyphs can be written directly to
video RAM. A DOS port must also handle DOS file replacement semantics for the
hidden list and tune the memory limit (`-DMAXENT=256` for example). Linux defaults
to 2048 individually allocated entities, which is not an appropriate default
for conventional-memory DOS. Keys can be up to 255 bytes; values up to 159
bytes. Oversize MQTT packets (>4096 bytes) are drained, not stored. This is a
purpose-built home console, not a general MQTT client or hardened broker test
suite. No DOS build has been attempted yet.

## Testing

`make test` runs command/model checks and a loopback fake MQTT broker test.
Tests also cover level bounds, absolute command generation, cancel/apply against a fake broker, named screens, global exclusions, friendly-name matching, default config path, malformed configs, active-pane colours and narrow-screen navigation.
Pseudo-terminal tests verify the three charset modes, locale selection, and
ASCII restoration, and exercise 80x24, 80x50, 132x43, 60x16 and resizing to 132x44. Compact PTY tests cover
32x16, 40x25, 50x27 and 59x24, screen navigation, Alerts, level dialogs
and resizing across the 60-column threshold.
The broker test verifies CONNECT, SUBSCRIBE, fragmented retained discovery,
non-retained PUBLISH and DISCONNECT. This is not a real-broker or HA end-to-end
test. Use `--demo` for a visual smoke test before connecting to your broker.

## v0.6: DOS backend (experimental source port)

See `README.DOS` for build and networking instructions. The DOS build
uses Open Watcom 32-bit DOS/4GW and Watt-32, with direct CP437 video
memory, BIOS keyboard/geometry, and FAT-safe hidden-list replacement.
The original `make` Linux build is unchanged. The DOS configuration
defaults to `home.cfg` in the working directory. The full source tree
is shared; no bridge changes are required. No DOS executable is
included, and native DOS compilation/runtime remain unverified.
