# Network and diagnostics harness (T02)

The `.3dsx` contains a TCP probe used to check 3DS networking before FreeRDP is added. It resolves a configured host, opens a TCP connection, shuts it down and closes it, and logs each stage with timing and memory figures. It does not send any data or implement a protocol.

## Controls

| Button | Action |
| --- | --- |
| **A** | Probe once |
| **R** | Run `attempts` probes back to back, then print a summary |
| **B** | Cancel the connect in progress (non-blocking mode) and stop the run |
| **X** | Edit host (software keyboard) |
| **Y** | Edit port (number pad) |
| **L** | Toggle connect mode (non-blocking / blocking) |
| **START** | Exit |

The top screen shows the configuration, the last result and run progress. While a non-blocking connect is waiting, its status line counts up to the timeout. If the counter stops moving, a socket call has stalled. The bottom screen shows the log as it is written.

## Configuration

Settings live in `sdmc:/3ds/3ds-rdp/net-test.cfg`. Editing the host or port on the console rewrites the file. You can also create it on a PC:

```ini
host=192.168.1.20
port=3390
timeout_ms=5000
attempts=10
connect_mode=nonblocking
```

| Key | Default | Range |
| --- | --- | --- |
| `host` | empty (must be set) | host name or IPv4 address |
| `port` | `3389` | 1–65535 |
| `timeout_ms` | `5000` | 500–30000, connect stage only |
| `attempts` | `10` | 1–100, used by **R** |
| `connect_mode` | `nonblocking` | `nonblocking` or `blocking` |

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

DNS uses the system resolver, which applies its own timeout; the harness cannot shorten it. Every other stage is bounded in the default non-blocking mode.

`connect_mode=blocking` swaps the bounded connect for a plain blocking `connect()`, limited only by the 3DS stack's own TCP timeout. It is a cross-check: if blocking connects succeed where non-blocking ones fail, the harness is at fault rather than the network.

The non-blocking connect waits in 20 ms `poll` slices. After each slice, `getpeername()` checks whether the socket is connected. `connect()` is then called again: `EISCONN` means connected, `EALREADY`/`EINPROGRESS` means still connecting, and anything else is the failure. On a New 3DS, `SO_ERROR` still read `EINPROGRESS` after the connection was up, and `poll` returned only at its timeout, so neither one is used to decide the outcome.

The connect line ends with raw values in brackets, e.g. `[polls 1 rev 0x10 recheck 0 so_error -26]`:

| Value | Meaning |
| --- | --- |
| `polls` | number of `poll` slices waited |
| `rev` | the last `revents`, in raw 3DS flags |
| `recheck` | the newlib errno from the last `connect()` recheck (`0` if none ran) |
| `so_error` | the raw `SO_ERROR` value |

libctru does not convert `revents` or `SO_ERROR` from the 3DS stack's own numbering. They are recorded as-is for debugging.

Any socket call in the connect stage that takes 500 ms or more is logged as it returns, e.g. `slow poll: 3012 ms`. If a probe never finishes, the last log line shows how far it got.

## Log

Lines are appended to `sdmc:/3ds/3ds-rdp/diag.log` and flushed one at a time, so the log survives a crash or power-off. Once the file passes 256 KiB it is renamed to `diag.log.1` at the next start. Copy the file off the SD card (or over FTP) after a test.

Each line starts with milliseconds since app start. Stage lines also carry newlib heap in use, peak heap in use for the session, and free linear memory. An illustrative excerpt (not captured from hardware):

```
=== 3DS RDP 0.0.4 (T02 network harness) 2026-10-16 21:04:11, New 3DS ===
mem start heap 0K arena 0K linear free 28123K
[      12] soc     ok       3 ms  heap 1024K peak 1024K linear 28123K  1024 KiB buffer
[    9120] run: 10 x 192.168.1.20:3390 timeout 5000ms nonblocking
[    9121] #1 192.168.1.20:3390
[    9123] wifi    ok       1 ms  heap 1024K peak 1024K linear 28123K  local 192.168.1.42
[    9131] dns     ok       8 ms  heap 1024K peak 1025K linear 28123K  192.168.1.20
[    9140] connect ok       9 ms  heap 1024K peak 1025K linear 28123K  192.168.1.20:3390 [polls 1 rev 0x10 recheck 0 so_error -26]
[    9141] close   ok       0 ms  heap 1024K peak 1025K linear 28123K  fd 3
...
[    9300] run done: 10/10 ok
[    9300] connect min/avg/max 6/9/14 ms
[    9300] run time 180 ms, heap 1024K -> 1024K, peak 1025K
```

The run summary compares heap use before and after so leaks across repeated attempts show up.

## Test procedure

Any machine on the LAN with a known open TCP port can be the controlled endpoint, e.g. an RDP host on 3389. Probe a port nothing listens on for the closed case. If you have Python on a PC, `scripts/tcp-endpoint.py` is a minimal endpoint that accepts, logs and closes each connection and reads nothing.

```sh
python3 scripts/tcp-endpoint.py --port 3390
```

| Case | Setup | Expected |
| --- | --- | --- |
| Open endpoint | `host` = a machine with an open port (or `tcp-endpoint.py` on 3390) | all stages `ok` |
| Closed endpoint | same host, a port nothing listens on | `connect FAIL ... refused (nothing listening)` within milliseconds |
| Unreachable host | `host` = an unused LAN address, or `10.255.255.1` | `connect FAIL ... timed out` after `timeout_ms` |
| Unknown name | `host=no-such-host.invalid` | `dns FAIL` |
| No Wi-Fi | Wi-Fi off (or out of range) | `wifi FAIL Wi-Fi not connected` |
| Repeats | **R** with `attempts=100` against each of the above | every probe finishes; heap returns to its starting value |

A firewall that drops rather than rejects packets looks like the unreachable case.

## Hardware verification

Record results here: model, firmware, each case above, the `soc` heap figure and a repeated-run summary.

### 0.0.2, New 3DS, 2026-10-18

- `soc` started in 2 ms. Heap use was 1041K with the 1 MiB socket buffer, and linear free was 31193K. Heap returned to 17K at exit.
- Wi-Fi and DNS stages passed. The console's address was 192.168.1.68.
- Every connect to 192.168.1.64:3389 and 192.168.1.12:3389 (both RDP hosts) failed. A 10-attempt run completed in 46.8 s with no hang and no heap growth. Most failures took 5 s, and some took 1.5–4.9 s.
- 0.0.2 logged most of these failures with blank error text. libctru returns `SO_ERROR` in 3DS numbering, and 0.0.2 printed it as a newlib errno. Fixed in 0.0.3, which also logs the raw values.

### 0.0.3, New 3DS, 2026-10-18

- Non-blocking connects to 192.168.1.12:3389 (Ubuntu RDP) failed after about 5 s with `[poll 1 rev 0x10 so_error -26]`. -26 is the 3DS's `EINPROGRESS`. 0.0.3 treated any non-zero `SO_ERROR` as a failure.
- In blocking mode, the same host connected 14 out of 14 times in 5–45 ms (median about 7 ms), including a 10-attempt run. There was no heap growth.
- Conclusion: the network and host were fine, and the non-blocking completion check was wrong. 0.0.4 stops trusting `SO_ERROR` and `poll` (see Stages).

### 0.0.4, New 3DS, 2026-10-18

- Non-blocking mode connected to 192.168.1.12:3389 11 out of 11 times (a single probe, then a 10-attempt run). Each connect took 21–23 ms with `[polls 1 rev 0x10 recheck 0 so_error 0]`, so `getpeername()` confirmed the connection after one slice. The extra ~15 ms compared with blocking mode is the 20 ms slice, since `poll` does not wake early.
- Blocking mode, 10-attempt run against the same host: 10 out of 10 connected in 5–14 ms.
- Heap was 1041K before and after both runs and 17K at exit. Nothing hung.

Still to do on 0.0.4: a closed port and an unused address in non-blocking mode (both failure paths changed in this version), plus a 100-attempt run.
