# Orbit Link, version 1 (draft)

How the Orbit phone app and the watch talk over Bluetooth LE.

Status: both sides of everything in this file are written and compile. The
watch's hello lists twelve names: `art`, `music2`, `agent`, `place`, `agenda`,
`photos`, `cfg`, `act`, `replies`, `phone`, `busy`, `day`. Nothing has run on a real watch,
and the two sides have never talked to each other. One writer only: the app
session edits this file; the firmware session asks for changes by message.

## Principles

- The app extends the link Gadgetbridge already uses, so the watch keeps one
  parser and Gadgetbridge keeps working when the app is not installed.
- Everything new is additive. A watch or app that does not know a message
  ignores it.
- The app is optional. With no app the iPhone services and Gadgetbridge
  behave exactly as they do today.

## Two channels

| Channel | Where | Carries |
| --- | --- | --- |
| Control | Nordic UART service `6e400001-b5a3-f393-e0a9-e50e24dcca9e` (exists) | Lines of text, as today |
| Bulk | New service `4f524249-5400-4c4e-8b00-000000000001` | Binary frames: album art, speech |

Bulk characteristics, visible only in the "Orbit" phone identity:

| UUID | Direction | Properties |
| --- | --- | --- |
| `4f524249-5400-4c4e-8b00-000000000002` | phone to watch | write without response |
| `4f524249-5400-4c4e-8b00-000000000003` | watch to phone | notify |

Every phone pairs before anything flows, Gadgetbridge included: the watch asks
shortly after it connects, and the owner confirms the same six-digit number on
the watch and the phone (LE Secure Connections, numeric comparison). Writing
either phone-to-watch characteristic and subscribing to either watch-to-phone
one needs a link encrypted with keys from that confirmed pairing; the stack
refuses anything else, and the watch sends nothing until then. A phone bonded
by older firmware, which paired without confirmation, is asked to pair again.
Bulk frames are written without a response, so a frame sent before the link
is ready is thrown away with no error. The rule that makes this safe: the
watch answers the hello only once the link is paired and encrypted, and the
app sends nothing bulk-related, not even a `blob` line, until it has that
answer.

The app asks for the largest packet size; the watch accepts up to 256 bytes
and never asks first. Assume the slow 1M radio mode until measured.

### Control lines

Unchanged from the Bangle.js protocol Gadgetbridge speaks:

- Phone to watch: `\x10GB({...json...})\n`, and `\x10setTime(utc);E.setTimeZone(hours);\n`.
- Watch to phone: one JSON object per line, ending `\n`.
- Strings are JSON-escaped UTF-8. A line to the watch is at most 1000 bytes
  (the watch's line buffer is 1500).

### Bulk frames

One write or notification is one frame:

```
byte 0   kind      1 album art, 2 microphone speech, 3 reply speech
byte 1   sequence  counts up from 0 for each stream, wraps at 255
byte 2.. payload   up to (MTU - 5) bytes
```

A stream is opened and closed by control lines (below). A receiver that sees
a gap in the sequence drops that stream and says so on the control channel.
Kind 16 is a photo for the watch's library; 17 and up are reserved for map
tiles and firmware.

## Messages

### Hello

The app sends this first, straight after subscribing. It is how the watch
tells the app from Gadgetbridge.

```
phone: GB({"t":"orbit","v":1,"app":"android 0.1","caps":["art","music2","agent"]})
watch: {"t":"orbit","v":1,"fw":"Orbit 0.9","caps":["art","music2","agent"],
        "art":{"w":240,"h":240,"max":20000},"mtu":256}
```

`caps` lists what each side can do; a feature is used only when both list it.
`art` is the picture the watch wants: size in pixels and the largest file in
bytes.

- On the hello the watch asks to pair, then answers at once if the link is
  already paired and encrypted, otherwise when that comes up. Its answer is two
  lines: this one, then the assistant's tool list (see below).
- Until the watch answers, each side treats the other as plain Gadgetbridge:
  no extras in either direction.
- If pairing is declined or fails the watch never answers on that connection.
  Sending the hello again makes it ask to pair again; the app offers that as
  "Ask to pair again" and never repeats the hello by itself.
- A disconnect clears a hello that is still waiting. The app says hello afresh
  on every connection.

### Everything Gadgetbridge already does

The app sends and understands the same messages the firmware handles today:
`notify`, `notify-`, `call`, `musicinfo`, `musicstate`, `gps`, `weather`,
`find`, `is_gps_active` to the watch; `ver`, `status`, `music`, `notify`
(`DISMISS`, `REPLY`), `call`, `findPhone`, `gps_power` from it.

One extra field on `notify`: `"reply":true` when the notification accepts a
typed reply, so the watch can offer its quick replies only where they work.

### Richer playback (`music2`)

Phone to watch, extra fields on the existing messages:

```
GB({"t":"musicinfo","artist":"..","album":"..","track":"..","dur":215,
    "app":"Spotify","art":"3fa9c1d2"})
GB({"t":"musicstate","state":"play","position":42,"shuffle":1,"repeat":0,
    "vol":63,"can":["seek","shuffle","repeat","like"]})
```

- `art` is a short key for this track's picture; `""` means there is none and
  the watch clears what it shows.
- `vol` is 0 to 100. `can` lists the extra controls the current player accepts.

Watch to phone, new values of `n` on the existing `music` message:

```
{"t":"music","n":"seek","pos":95}
{"t":"music","n":"vol","v":40}
{"t":"music","n":"shuffle"}   {"t":"music","n":"repeat"}   {"t":"music","n":"like"}
```

`pos` is the place to jump to, in seconds from the start. Once the app's hello
has been seen the watch's volume buttons send `vol` with the level they want,
and these five are never sent to Gadgetbridge.

### Album art (`art`)

The watch keeps one picture. The phone sends a picture after a `musicinfo`
whose `art` key differs from the last one it delivered on this connection.

```
phone: GB({"t":"blob","kind":"art","key":"3fa9c1d2","len":18234,"crc":"9a3f00c1"})
phone: bulk frames, kind 1, until len bytes are sent
watch: {"t":"blob","kind":"art","key":"3fa9c1d2","ok":true}
```

The picture is a baseline (not progressive) JPEG, 4:2:0, at exactly the size
the watch asked for in its hello. `crc` is CRC-32 (the zlib one) of the file,
in hex. Keys are letters and digits, at most 15.

- A missing frame, a wrong checksum or size, or a picture that will not decode
  gets `ok:false` at once, and the rest of that stream is ignored. The phone
  may send it once more.
- The watch does not time out a half-received picture. Silence means the
  frames never arrived; a new `blob` line starts again. The app tries three
  times, 20 seconds apart, then leaves that picture alone.
- The watch shows its one picture only while its key equals the latest
  `musicinfo` key, so returning to that track needs no resend.

### Assistant through the phone (`agent`)

The watch records, the phone does the internet work with the key saved in the
app, and the watch shows and plays the answer. The watch falls back to its
own Wi-Fi path when the app is not connected.

```
watch: {"t":"agent","n":"start","rate":16000,"codec":"ima"}
watch: bulk frames, kind 2, while the user speaks or all together afterwards
watch: {"t":"agent","n":"stop"}            or  {"t":"agent","n":"cancel"}

phone: GB({"t":"agent","n":"heard","text":"set a timer for five minutes"})
phone: GB({"t":"agent","n":"tool","id":1,"name":"start_timer","args":{"seconds":300}})
watch: {"t":"agent","n":"result","id":1,"out":"Timer started."}
phone: GB({"t":"agent","n":"reply","text":"Five minutes, starting now.","more":false})
phone: GB({"t":"agent","n":"speak","rate":16000,"codec":"ima","len":41200})
phone: bulk frames, kind 3
phone: GB({"t":"agent","n":"done"})
phone: GB({"t":"agent","n":"error","text":"No internet on the phone."})   instead, on failure
```

- The watch owns the list of tools. Once per connection it sends
  `{"t":"agent","n":"tools","tools":[...]}` with the same JSON it gives OpenAI
  today, so the app never has to know what the watch can do.
- A long `reply` comes as several lines with `"more":true` on all but the last.
  The watch keeps at most 479 bytes of the joined text and cuts the rest, so
  the app should keep a whole reply within that (it clips to 470).
  `done` or `error` also ends any reply speech still waiting for frames.
- `speak` is optional. Without it the watch shows the text only. `len` is the
  total of the frame payloads that follow, so the watch can reserve one buffer
  and play it when complete.
- `stop` marks the end of the question, so the watch may record into its one
  buffer as it does today and send the frames once recording ends.
- The watch listens for `agent` lines only while a question is in flight, and
  gives up 60 seconds after the last one it heard. No single step on the phone
  may run longer than that without a line (`heard`, `tool`, `reply`) going out.
- Reply speech of more than 327680 bytes is not played; the app sends `done`
  without it. `rate` may be 8000 to 48000.
- If a reply-speech frame goes missing the watch drops the clip and says
  nothing; the words are already on its screen.

Speech codec `ima`: IMA ADPCM, 4 bits a sample, mono. Every bulk frame stands
alone so a lost frame cannot spoil the next:

```
bytes 0-1  predictor, signed 16-bit little-endian
byte  2    step index, 0 to 88
byte  3    0
bytes 4..  samples, two per byte, low half first
```

The header is the coder's state before the first sample of the frame, and
every half-byte yields one sample, so a frame always holds an even number.

At 16 kHz that is 8 kB a second, which a Bluetooth LE link carries with room
to spare.

## More the app and watch can do

Each part is switched on by the name in brackets appearing in both hellos.
The watch sends `cfg` and `act` only if the app's hello lists them; it accepts
everything phone-to-watch whenever it arrives.

Weather needs nothing new: the app sends Gadgetbridge's `weather` line, which
the watch reads today. It is off until the user turns it on in the app.

### Where the phone is (`place`)

```
phone: GB({"t":"place","lat":51.51,"lon":-0.13})
```

Rounded to two decimal places (about a kilometre), sent on connecting and
hourly while weather is on. For sunrise and sunset without opening Maps. The
watch ignores a position outside -90..90 and -180..180, saves one only when it
differs from what it has, and prefers a live fix while Maps is streaming.

### Calendar (`agenda`)

```
phone: GB({"t":"agenda","i":0,"n":2,"s":1794300000,"e":1794303600,"title":"Dentist","loc":"High St","allday":false})
phone: GB({"t":"agenda","i":1,"n":2,"s":1794310000,"e":1794313600,"title":"Band practice","loc":"","allday":false})
```

The next entries within 30 days, soonest first, at most 64, one to a line
(the watch's hello gives both limits as `agenda.days` and `agenda.max`; `n` above 64 is ignored).
`i` is the entry's place in a list of `n`; a line with `i` 0 replaces the old
list, and `"n":0` means there is nothing coming up. `s` and `e` are seconds
since 1970 UTC. Titles are at most 40 characters and places 30. Sent on
connecting, hourly, and when the phone's calendar changes.

- Lines must arrive in order: the watch keeps an entry only if its `i` is the
  number it already holds, and drops the rest until the next `i` 0.
- A timed entry is a real moment; the watch shows it in its own time zone.
- An all-day entry is a date, not a moment: `s` is midnight UTC on its first
  date and `e` midnight UTC after its last, wherever the phone is (Android's
  convention). The watch dates it by reading `s` as UTC with no shift. The
  app decides which all-day entries to send by the date where the phone is.
- The watch drops a timed entry from its screen once `e` has passed. An
  all-day entry counts as on now from the watch's local date of `s` read as
  UTC, and ends when the watch's local date reaches the date of `e` read as
  UTC. An all-day entry whose `e` is not after `s` is treated as one day long.
- The watch keeps the list through a disconnect and loses it on restart. Its
  font is Latin only.

### Photos over Bluetooth (`photos`)

The phone cuts each picture to 466 x 466 and compresses it to a baseline JPEG
of at most 100000 bytes, so the watch stores it as it arrives.

```
phone: GB({"t":"blob","kind":"photo","key":"8ef26a33","len":41674,"crc":"8ef26a33"})
phone: bulk frames, kind 16
watch: {"t":"blob","kind":"photo","key":"8ef26a33","ok":true,"name":"p0007.jpg"}
phone: GB({"t":"photos","n":"delete","name":"p0007.jpg"})
```

One photo at a time; the phone waits for the reply before the next. `name` is
the file name the watch gave it, which the phone uses later to delete it.

- `len` is 200 to 100000 and the file must be a baseline JPEG of exactly
  466 x 466. The library holds 60 photos, shared with any added from the
  watch's own setup page, which the phone is not told about.
- The reply comes once the file is saved, which can take a second or two. As
  with album art there is no timeout on a half-received photo.
- `"ok":false` always says `why`, and the app acts on it:

| `why` | Meaning | The app |
| --- | --- | --- |
| `lost`, `busy` | Arrived damaged, or the last one is still being saved | Tries that photo once more, then waits for the next connection |
| `bad`, `size` | Not a picture the watch can use | Marks it "Not accepted" and moves on |
| `full`, `space`, `storage`, `memory` | No room, or the watch is in trouble | Stops and tells the user; tries again after they add or remove a photo, or on the next connection |

- `delete` gets no reply, and a name the watch does not know is ignored.

### Watch settings from the phone (`cfg`)

```
watch: {"t":"cfg","brightness":70,"dnd":false,"h24":true,"raise":true,"sound":true,"aod":1,"timeout":12,"goal":8000,"face":0,"accent":0,"compL":0,"compR":1,"grid":false,"light":false,"flick":true,"night":true,"faces":[0,1,2,3,4,5],"styles":[0,0,0,0,0,0],"tiles":[1,2,3,4,5,7]}
phone: GB({"t":"cfg","set":{"brightness":40}})
phone: GB({"t":"cfg","set":{"tiles":[1,3,7,2,4,5]}})
```

The watch always sends all settings: after its hello, whenever one changes on
the watch, and after every `set` (even one that changed nothing), so the app is
corrected at once if a change did not take. The phone changes one at a time,
though several in one `set` are all applied. `aod` is 0 off, 1 clock, 2
photos; `timeout` is seconds; `goal` is steps a day; `face` is 0 Digital,
1 Analog, 2 Modular, 3 Photo, 4 Minimal, 5 Custom; `compL`/`compR` are 0..6 (Battery, Steps,
Weather, Day, Pet, Agenda, None); `faces` is the ordered list of visible face
indices (0..5, unique, as in `face`); `styles` is the 0..2 style per face; `grid` toggles the
3-column tile app launcher; `light` toggles the Watch Light theme (AoD remains black);
`flick` enables wrist-flick gestures; `night` enables the Nightstand bedside clock when charging; `tiles` is the ordered list of Start Screen Live Tile IDs (`1` Music, `2` Activity, `3` Weather, `4` Timer, `5` Alarm, `6` Pet, `7` Agenda; up to 6 unique entries). Limits:
brightness 5 to 100, timeout 5 to 120, goal 1000 to 60000.

### Step history (`act`)

```
watch: {"t":"act","steps":2850,"day":"2026-11-10"}
```

Today's count so far: after the hello (once the watch knows the time), on
each hour, and at 23:59 so the phone gets the day's total. The count restarts
at the watch's local midnight. The phone keeps the highest count seen for each
day and shows the week. `day` is the watch's local date.

### Quick replies (`replies`)

```
phone: GB({"t":"replies","list":["OK","On my way","Can't talk now","Call you later","Thanks"]})
```

Up to five, each at most 24 characters, replacing the watch's built-in ones.
An empty list brings the built-in ones back. Sent on connecting and when the
user edits them; the watch keeps them until it restarts.

### Phone battery (`phone`)

```
phone: GB({"t":"phone","bat":80,"chg":false})
```

On connecting, then when it moves by five percent or charging starts or stops.
`bat` is 0 to 100 and required. The watch forgets it on disconnect.

### Firmware update (`ota`)

Two paths share the same physical **Settings > System > Allow update** 5-minute approval window:

#### 1. Wi-Fi OTA handoff
```
watch: {"t":"ota","ip":"192.168.1.42","pin":"482910","window":300}
```

Sent over the encrypted link when **Allow update** is pressed on the watch (and
again when Wi-Fi obtains an IP). The phone app uses `ip` and `pin` to stream
`orbit.bin` directly to `http://<ip>/api/update` with `X-Orbit-Pin`.

#### 2. Direct Bluetooth (BLE) OTA (`"ota"` cap, bulk kind `17`)
```
phone: GB({"t":"ota","n":"begin","len":2599344,"crc":"a1b2c3d4","chunk":16384})
watch: {"t":"ota","n":"ready","off":0,"chunk":16384}

phone: GB({"t":"ota","n":"chunk","off":0,"len":16384,"crc":"11223344"})
phone: bulk frames, kind 17 (sequence 0..N-1)
watch: {"t":"ota","n":"ack","off":16384}    (or {"t":"ota","n":"nak","off":0,"why":"lost"|"crc"})
...
phone: GB({"t":"ota","n":"end"})
watch: {"t":"ota","n":"done","ok":true}     (watch reboots into the new partition)
```

- Every chunk (up to 16 KB) is verified by CRC-32 before being written to the
  spare OTA flash slot on a dedicated internal-RAM worker task; a `nak` causes
  the phone to retry only that chunk.
- `end` verifies the full-image CRC-32 and ESP-IDF image integrity (`esp_ota_end`)
  before switching boot partitions. `{"t":"ota","n":"abort"}` or disconnect
  aborts cleanly without touching the running firmware.
- `{"t":"ota","n":"err","why":"allow"|"size"|"begin"|"write"|"verify"|"busy"}`
  reports terminal failures (`allow` means **Allow update** has not been pressed
  on the watch).

### Synced Checklist (`notes`)

```
both: {"t":"notes","items":[{"text":"Buy milk","done":false},{"text":"Charge watch","done":true}]}
```

Up to 16 items, each at most 39 characters. Persisted on the watch in `/data/notes.json`.
Sent after hello and whenever items are edited or toggled on either side.

### Smart Home Webhooks (`hooks`)

```
both: {"t":"hooks","items":[{"name":"Desk lamp","url":"http://192.168.1.50/api/toggle","method":"POST"}]}
```

Up to 6 tiles (`name` ≤ 23 chars, `url` ≤ 127 chars, `method` `GET` or `POST`).
Persisted in `/data/hooks.json` (also editable via `GET`/`POST /api/hooks` on the watch web console).

### Custom Watch Faces over BLE (`cfaces`)

```
both: {"t":"cfaces","items":[{"name":"Neon","time":1,"date":2,"accent":0,"bg":0,"sec":true,"c":[0,1,2]}]}
```

Up to 6 custom watch faces (`time` 0..4, `date` 0..3, `accent` 0..7, `bg` 0..2, `sec` bool,
`c` three slot indices 0..6). Persisted in `/data/faces.json`.

### Camera Shutter (`shutter`)

```
watch: {"t":"shutter"}
```

Emitted by the **Shutter** app (alongside a Bluetooth HID Volume Up press when in HID mode)
so the companion app can trigger the phone's camera shutter key.

### Orbit Face Studio (`studio`)

```
both:  {"t":"cface","i":0,"tot":3,"n":"Cyber Neon","s":5,"a":1,"ah":"#00F0FF","p":0,"d":true,"c":true,"b":"#04070D","fx":3,"sec":true,"rb":5,"rt":"ORBIT STUDIO","cx":0,"cy":0,"dx":0,"dy":0,"ky":0,"sc":100,"live":false,"use":true,"save":true}
phone: GB({"t":"cface","cancel":true})
```

Per-slot layered custom watch face sync (each line well under `Link.MAX_LINE`). Supports 9 clock styles (`s` 0..8: Digital, Compact, Analog, Minimal, LCD, Neon, Flip, Dot, Comet), 5 backdrop FX (`fx` 0..4: None, Stars, Meteors, Grid, Halo), curved bezel rim text (`rb` 0..5 + `rt`), custom hex accent (`ah`), drag offsets (`cx`/`cy`/`dx`/`dy`/`ky`), scale (`sc` 70..120), and transient RAM-only live previews (`live: true`, restored via `cancel: true`). Persisted on the watch in NVS `"cfaces2"`.

### Rich Open-Meteo Weather (`weather2`)

```
phone: GB({"t":"weather2","i":0,"tot":2,"city":"Sydney","txt":"Mostly clear","temp":18,"hi":22,"lo":13,"fl":17,"hum":58,"wnd":14,"prs":1016,"tr":1,"code":1,"h0":10,"ht":[18,19,20,21,22,22,21,19,18,16,15,14],"hp":[0,0,10,15,25,35,20,10,0,0,5,10]})
phone: GB({"t":"weather2","tot":0})
```

Multi-city weather sync (up to 3 cities: slot 0 is current phone location, slots 1..2 are pinned extra cities). Includes feels-like (`fl`), humidity (`hum`), wind km/h (`wnd`), barometer hPa (`prs`), 3-hour pressure trend (`tr` -1/0/+1), WMO code (`code`), starting hour (`h0`), and 12-hour temperature (`ht`) + precipitation probability (`hp`) arrays. `tot: 0` clears weather on the watch.

### Internet Radio Stations (`radio`)

```
both:  {"t":"radio","i":0,"tot":4,"n":"Groove Salad","g":"Ambient","u":"https://ice1.somafm.com/groovesalad-128-mp3","save":true}
both:  {"t":"radio","tot":0}
```

Atomic per-slot sync for up to 12 direct HTTP/HTTPS MP3 or AAC Internet Radio stations (`n` ≤ 23 B, `g` ≤ 15 B, `u` ≤ 127 B without whitespace/control chars). Persisted on the watch in NVS `"radio"`. The watch streams directly over Wi-Fi with `Icy-MetaData: 1` now-playing extraction and a 32-ray circular bezel equalizer.

## Later

Map tiles over the bulk channel; GPS, weather and find-my-phone for iPhone
through an iPhone app that speaks this same protocol next to Apple's own
services.
