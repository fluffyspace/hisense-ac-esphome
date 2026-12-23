# Protocol

RS-485 style half-duplex bus, **9600 baud, 8N1**. The Wi-Fi module is the master: it sends a request and the AC replies. All offsets below count from 0 at the start of the frame, before byte stuffing.

## Frame

| Offset | Value | Meaning |
|---|---|---|
| 0..1 | `F4 F5` | Start |
| 2 | `00` request, `01` reply | Direction |
| 3 | `40` in requests | Constant |
| 4 | length | Total unstuffed frame size minus 9 |
| 5..12 | `00 00 01 01 FE 01 00 00` in requests | Header |
| 13 | command | See below |
| 14.. | payload | |
| last 4..3 | checksum | 16-bit big-endian sum of all bytes from offset 2 up to the checksum |
| last 2 | `F4 FB` | End |

**Byte stuffing:** a literal `F4` between the start and end markers, checksum included, is sent as `F4 F4`. Calculate the checksum and length before stuffing.

## Commands

| Command | Length byte | Purpose |
|---|---|---|
| `66` | `0C` | Read status; payload all zero |
| `1E` | `13` | Heartbeat; offsets 16..18 = `84 80 02` |
| `65` | `29` | Write settings; the reply carries status |

The stock module alternates `66` and `1E`, about 1.75 s apart. Poll replies start after about 50 to 60 ms. Write replies can take longer, so we allow 1.5 s.

## Writes (`65`)

Fill the payload with zeros and set one field. Zero means "leave unchanged". The component sends one field per frame.

| Offset | Function | Values |
|---|---|---|
| 16 | Fan | `(code << 1) \| 1`: auto `01`, low `0B`, medium-low `0D`, medium `0F`, medium-high `11`, high `13` |
| 17 | Sleep | `(n << 1) \| 1`: off `01`, general `03`, old `05`, young `07`, kids `09` |
| 18 | Power | on `0C`, off `04` |
| 18 | Mode | `((code << 1) \| 1) << 4`: fan only `10`, heat `30`, cool `50`, dry `70`, auto `90` |
| 19 | Target temperature | `(°C << 1) \| 1`, 16 to 32 °C; 22 °C = `2D` |
| 32 | Vertical swing | on `C0`, off `40` |
| 33 | Turbo | on `0C`, off `04` |
| 33 | Energy saving | on `30`, off `10` |
| 35 | Quiet | on `30`, off `10` |

The pattern: each field has a value and, just below it, a bit that is set to 1 when the field is being written.

- To start from off, send power on first, then the mode.
- Turbo forces 16 °C and high fan. After turning it off, write the previous temperature and fan speed again.
- The AC beeps once per write.

## Status (reply to `66` and `65`)

Write and status offsets are **not** the same for every function.

| Offset | Meaning |
|---|---|
| 16 | Fan code `<< 1` (same codes as above; not reported in heat mode) |
| 17 | Sleep `<< 1` |
| 18 | Bit 3 = power; bits 4..6 = mode (0 fan only, 1 heat, 2 cool, 3 dry, 4 auto) |
| 19 | Target temperature, °C |
| 20 | Temperature measured by the AC, °C |
| 35 | Bit 7 = vertical swing, bit 2 = energy saving, bit 1 = turbo |
| 36 | Bit 2 = quiet |

### Unconfirmed

These are guesses from recorded values. Corrections are welcome.

| Offset | Observation | Guess |
|---|---|---|
| 21 | About 40 in steady heating; also values above 200 | Indoor coil temperature, signed |
| 42 | 0 when idle, up to 90; falls as the room nears or passes the target | Compressor frequency or demand |
| 44, 45 | Small values or about 247..255 in winter | Outdoor temperatures, signed |
| 46 | 0..77, high in steady heating | Compressor-side temperature |
| 55..56 | 16-bit big-endian, 0..6400, seen in steps of 200 | A motor speed; which motor is unknown |

## Example requests

Generated with the same framing rules as the component.

Status poll:

```
F4 F5 00 40 0C 00 00 01 01 FE 01 00 00 66 00 00 00 01 B3 F4 FB
```

Heartbeat:

```
F4 F5 00 40 13 00 00 01 01 FE 01 00 00 1E 00 00 84 80 02 00 00 00 00 00 02 78 F4 FB
```

Power on:

```
F4 F5 00 40 29 00 00 01 01 FE 01 00 00 65 00 00 00 00 0C 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 01 DB F4 FB
```

Power off:

```
F4 F5 00 40 29 00 00 01 01 FE 01 00 00 65 00 00 00 00 04 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 01 D3 F4 FB
```

Heat mode:

```
F4 F5 00 40 29 00 00 01 01 FE 01 00 00 65 00 00 00 00 30 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 01 FF F4 FB
```

Target 22 °C:

```
F4 F5 00 40 29 00 00 01 01 FE 01 00 00 65 00 00 00 00 00 2D 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 01 FC F4 FB
```

Energy saving on:

```
F4 F5 00 40 29 00 00 01 01 FE 01 00 00 65 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 30 00 00 00 00 00 00 00 00 00 00 00 00 01 FF F4 FB
```

Energy saving off:

```
F4 F5 00 40 29 00 00 01 01 FE 01 00 00 65 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 10 00 00 00 00 00 00 00 00 00 00 00 00 01 DF F4 FB
```
