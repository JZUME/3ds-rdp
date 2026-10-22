# Network and diagnostics harness (T02)

> **Removed.** The TCP probe (**A**, **R**, and the blocking mode) is no longer in the app; this page is kept as the record of what it found. Its bounded non-blocking connect stays in `source/platform/net.c` as `net_tcp_connect()`, which the RDP client uses, and its timeout is now `timeout_ms` in `settings.cfg`. The app no longer reads `net-test.cfg`: the T27 cleanup dropped its connect timeout and the one-time import of its host and port as a first profile. `scripts/tcp-endpoint.py` remains for the WinPR socket tests.

The `.3dsx` contains a TCP probe used to check 3DS networking before FreeRDP is added. It resolves a configured host, opens a TCP connection, shuts it down and closes it, and logs each stage with timing and memory figures. It does not send any data or implement a protocol.

## Controls

| Button | Action |
| --- | --- |
| **A** | Probe once |
| **R** | Run `attempts` probes back to back, then print a summary |
| **B** | Cancel the connect in progress (non-blocking mode) and stop the run |
| **X** | Edit host (software keyboard) |
| **Y** | Edit port (number pad) |
| **L** | Toggle connect mode (non-blocking / blocking) for this session only |
| **SELECT** | RDP probe to the same host and port: asks for credentials, then connects through FreeRDP with NLA into a session (T05, T06, [nla-3ds.md](nla-3ds.md)) that receives classic graphics (T07, [graphics-3ds.md](graphics-3ds.md)). Only in the build from `scripts/freerdp-3ds-build.sh` |
| **←** / **→** | Desktop size the RDP probe asks for: 400 × 240, 640 × 480, 800 × 480, 800 × 600, 1024 × 768. Kept until the app exits |
| **START** | Exit |

The top screen shows the configuration, the last result and run progress. While a non-blocking connect is waiting, its status line counts up to the timeout. If the counter stops moving, a socket call has stalled. The bottom screen shows the log as it is written.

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

DNS uses the system resolver, which applies its own timeout; the harness cannot shorten it. Every other stage is bounded in the default non-blocking mode.

Blocking mode (**L**) swaps the bounded connect for a plain blocking `connect()`. It is a cross-check: if blocking connects succeed where non-blocking ones fail, the harness is at fault rather than the network. Blocking mode has no timeout of ours and cannot be cancelled. On a New 3DS, a blocking connect to a filtered port or an unused address was still waiting after 3 minutes. The mode therefore always starts as non-blocking and is never saved, and the top screen warns while blocking mode is on.

The non-blocking connect waits in 20 ms `poll` slices for `POLLOUT`. After each slice:

1. `connect()` is called again. `EISCONN` means connected, `EALREADY`/`EINPROGRESS` means still connecting, and anything else is the failure.
2. If it is still reported as connecting but `poll` set `POLLOUT`, a one-byte `recv(MSG_PEEK)` decides. "Would block" means connected, `ENOTCONN` means still connecting, and any other error is the failure. The peek never runs on a socket that `poll` has not reported as writable.

Three usual checks gave wrong answers on a New 3DS, so none of them is used to decide the outcome:

- `SO_ERROR` still read `EINPROGRESS` after the connection was up.
- `poll` returned only at its timeout.
- `getpeername()` succeeded on a socket the host had refused.
- `SO_ERROR` repeats the result of the last socket call (e.g. `EISCONN` after a recheck) instead of the connection's error.
- After a refusal, `connect()` kept answering `EALREADY`, `poll` reported nothing, and a `recv` peek said "would block". The refusal does not show up anywhere on a non-blocking socket.

**Known limitation:** in non-blocking mode a closed port is reported as `timed out (unreachable/filtered)` after `timeout_ms`, not as refused. Blocking mode does see the refusal, as `ECONNRESET`, but has no timeout.

The 3DS reports a refused connect as `ECONNRESET`. The harness shows that as `refused/reset by host`.

The connect line ends with raw values in brackets, e.g. `[by connect, polls 1 rev 0x10 recheck 0 peek 0 so_error 0]`:

| Value | Meaning |
| --- | --- |
| `by` | which check decided: `connect`, `peek`, `deadline`, `cancel` or `first connect` |
| `polls` | number of `poll` slices waited |
| `rev` | the last `revents`, in raw 3DS flags |
| `recheck` | the newlib errno from the last `connect()` recheck (`0` if none ran) |
| `peek` | the newlib errno from the last `recv` peek (`0` if none ran, or connected) |
| `so_error` | the raw `SO_ERROR` value |

libctru does not convert `revents` or `SO_ERROR` from the 3DS stack's own numbering. They are recorded as-is for debugging.

Any socket call in the connect stage that takes 500 ms or more is logged as it returns, e.g. `slow poll: 3012 ms`. If a probe never finishes, the last log line shows how far it got.

## Log

Lines are appended to `sdmc:/3ds/3ds-rdp/diag.log` and flushed one at a time, so the log survives a crash or power-off. Once the file passes 256 KiB it is renamed to `diag.log.1` at the next start. Copy the file off the SD card (or over FTP) after a test.

Each line starts with milliseconds since app start. Stage lines also carry newlib heap in use, peak heap in use for the session, and free linear memory. An illustrative excerpt (not captured from hardware):

```
=== 3DS RDP 0.0.8 (T02 network harness) 2026-10-16 21:04:11, New 3DS ===
mem start heap 0K arena 0K linear free 28123K
[      12] soc     ok       3 ms  heap 1024K peak 1024K linear 28123K  1024 KiB buffer
[    9120] run: 10 x 192.168.1.20:3390 timeout 5000ms nonblocking
[    9121] #1 192.168.1.20:3390
[    9123] wifi    ok       1 ms  heap 1024K peak 1024K linear 28123K  local 192.168.1.42
[    9131] dns     ok       8 ms  heap 1024K peak 1025K linear 28123K  192.168.1.20
[    9140] connect ok       9 ms  heap 1024K peak 1025K linear 28123K  192.168.1.20:3390 [by connect, polls 1 rev 0x10 recheck 0 peek 0 so_error 0]
[    9141] close   ok       0 ms  heap 1024K peak 1025K linear 28123K  fd 3
...
[    9300] run done: 10/10 ok
[    9300] connect min/avg/max 6/9/14 ms
[    9300] run time 180 ms, heap 1024K -> 1024K, peak 1025K
```

The run summary compares heap use before and after so leaks across repeated attempts show up.

## Test procedure

Any machine on the LAN with a known open TCP port can be the controlled endpoint, e.g. an RDP host on 3389. Probe a port nothing listens on for the closed case. If you have Python on a PC, `scripts/tcp-endpoint.py` is a minimal endpoint that accepts, logs and closes each connection and reads nothing. Its `--echo` mode is for the T04 WinPR test ([winpr-3ds.md](winpr-3ds.md)), not for this harness.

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

- Non-blocking mode connected to 192.168.1.12:3389 11 out of 11 times (a single probe, then a 10-attempt run). Each connect took 21–23 ms with `[polls 1 rev 0x10 recheck 0 so_error 0]`, so `getpeername()` reported the connection after one slice. That check later proved unreliable (below), but blocking mode confirmed the host was reachable. The extra ~15 ms compared with blocking mode is the 20 ms slice, since `poll` does not wake early.
- Blocking mode, 10-attempt run against the same host: 10 out of 10 connected in 5–14 ms.
- Heap was 1041K before and after both runs and 17K at exit. Nothing hung.

Second 0.0.4 session:

- A closed port (192.168.1.12:3390) in blocking mode failed in 21 ms with `ECONNRESET`, which is how the 3DS reports a refusal. In non-blocking mode the same probe wrongly reported `connect ok` (`rev 0x00 recheck 0`): `getpeername()` succeeded even though the connection had been refused. Fixed in 0.0.6.
- Blocking mode against 192.168.1.1:3389 (filtered) and 192.168.1.251 (unused) never returned. The first was abandoned after about 3 minutes. Blocking mode had been saved in the config from an earlier session. From 0.0.6 the mode is per-session only.

### 0.0.6, New 3DS, 2026-10-18 (non-blocking)

| Target | Result |
| --- | --- |
| 192.168.1.12:3389 (open) | `connect ok` in 22 ms, `by connect, recheck 127 (EISCONN)` |
| 192.168.1.1:3389 (filtered) | `timed out` at 5001 ms, no stall |
| 192.168.1.251:3389 (unused) | `timed out` at 5000 ms, no stall |
| 192.168.1.12:3390 (closed) | `timed out` at 5000 ms with `rev 0x00 recheck 120 (EALREADY) so_error -7` |

The closed port should have been refused; blocking mode got `ECONNRESET` for it in 21 ms.

### 0.0.7, New 3DS, 2026-10-18 (non-blocking)

0.0.7 also asked `poll` for `POLLIN` and peeked on every slice, to try to catch the refusal.

- The closed port still timed out (`rev 0x00 recheck 120 peek 0`), so neither check sees the refusal.
- The filtered and unused addresses timed out at 5 s as before.
- The open port timed out on the first probe, then connected in 21–22 ms twice. The first probe was the only one where the connection was not up after the first slice, so it was the only one where the peek ran on a socket that was still connecting. The log cannot tell a network hiccup apart from the peek stalling the connect.

0.0.8 restores the 0.0.6 connect logic. 0.0.7 caught nothing new and is a possible cause of the failure. The 0.0.6 results above therefore apply to 0.0.8.
