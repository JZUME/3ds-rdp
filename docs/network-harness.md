# Network and diagnostics harness (T02)

The `.3dsx` contains a TCP probe used to check 3DS networking before FreeRDP is added. It resolves a configured host, opens a TCP connection, shuts it down and closes it, and logs each stage with timing and memory figures. It does not send any data or implement a protocol.

## Controls

| Button | Action |
| --- | --- |
| **A** | Probe once |
| **R** | Run `attempts` probes back to back, then print a summary |
| **B** | Stop a run after the current probe |
| **X** | Edit host (software keyboard) |
| **Y** | Edit port (number pad) |
| **START** | Exit |

The top screen shows the configuration, the last result and run progress. The bottom screen shows the log as it is written.

## Configuration

Settings live in `sdmc:/3ds/3ds-rdp/net-test.cfg`. Editing the host or port on the console rewrites the file. You can also create it on a PC:

```ini
host=192.168.1.20
port=3390
timeout_ms=5000
attempts=10
```

| Key | Default | Range |
| --- | --- | --- |
| `host` | empty (must be set) | host name or IPv4 address |
| `port` | `3389` | 1–65535 |
| `timeout_ms` | `5000` | 500–30000, connect stage only |
| `attempts` | `10` | 1–100, used by **R** |

No credentials belong in this file, and the harness never asks for or logs any.

## Stages

Each probe reports these stages in order and stops at the first failure. The socket is always closed, including after a failed or timed-out connect.

| Stage | Checks | Typical failure |
| --- | --- | --- |
| `soc` | `socInit` with a 1 MiB buffer, once at startup | `init` on every probe if this failed |
| `wifi` | Wi-Fi status from `ac`; logs the console's IP | `Wi-Fi not connected` |
| `dns` | `getaddrinfo` (IPv4) | resolver error text, e.g. unknown host |
| `socket` | `socket(AF_INET, SOCK_STREAM)` | out of sockets |
| `connect` | non-blocking `connect` + `poll` up to `timeout_ms` | `refused (nothing listening)`, `timed out (unreachable/filtered)` |
| `close` | `shutdown` + `close` | close error |

DNS uses the system resolver, which applies its own timeout; the harness cannot shorten it. Every other stage is bounded.

## Log

Lines are appended to `sdmc:/3ds/3ds-rdp/diag.log` and flushed one at a time, so the log survives a crash or power-off. Once the file passes 256 KiB it is renamed to `diag.log.1` at the next start. Copy the file off the SD card (or over FTP) after a test.

Each line starts with milliseconds since app start. Stage lines also carry newlib heap in use, peak heap in use for the session, and free linear memory. An illustrative excerpt (not captured from hardware):

```
=== 3DS RDP 0.0.2 (T02 network harness) 2026-10-16 21:04:11, New 3DS ===
mem start heap 0K arena 0K linear free 28123K
[      12] soc     ok       3 ms  heap 1024K peak 1024K linear 28123K  1024 KiB buffer
[    9120] run: 10 x 192.168.1.20:3390 timeout 5000ms
[    9121] #1 192.168.1.20:3390
[    9123] wifi    ok       1 ms  heap 1024K peak 1024K linear 28123K  local 192.168.1.42
[    9131] dns     ok       8 ms  heap 1024K peak 1025K linear 28123K  192.168.1.20
[    9140] connect ok       9 ms  heap 1024K peak 1025K linear 28123K  192.168.1.20:3390
[    9141] close   ok       0 ms  heap 1024K peak 1025K linear 28123K  fd 3
...
[    9300] run done: 10/10 ok
[    9300] connect min/avg/max 6/9/14 ms
[    9300] run time 180 ms, heap 1024K -> 1024K, peak 1025K
```

The run summary compares heap use before and after so leaks across repeated attempts show up.

## Test procedure

Use `scripts/tcp-endpoint.py` on a PC on the same network as a controlled endpoint. It accepts, logs and closes each connection and reads nothing.

```sh
python3 scripts/tcp-endpoint.py --port 3390
```

| Case | Setup | Expected |
| --- | --- | --- |
| Open endpoint | endpoint running, `host` = PC address, `port=3390` | all stages `ok`; one line per probe on the PC |
| Closed endpoint | stop the endpoint | `connect FAIL ... refused (nothing listening)` within milliseconds |
| Unreachable host | `host` = an unused LAN address, or `10.255.255.1` | `connect FAIL ... timed out` after `timeout_ms` |
| Unknown name | `host=no-such-host.invalid` | `dns FAIL` |
| No Wi-Fi | Wi-Fi off (or out of range) | `wifi FAIL Wi-Fi not connected` |
| Repeats | **R** with `attempts=100` against each of the above | every probe finishes; heap returns to its starting value |

A firewall that drops rather than rejects packets looks like the unreachable case.

## Hardware verification

**Pending.** The probe logic was exercised on Linux against open, refused, timed-out and unknown-name endpoints, and the `.3dsx` builds in CI. It has not yet been run on a 3DS. Record results here (model, firmware, each case above, the `soc` heap figure and a repeated-run summary) once it has.
