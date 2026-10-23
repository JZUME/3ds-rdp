# T14: Windows compatibility and the Old-model budget

**Status:** Matrix and procedure in place, with one logged run of the procedure ([run 2](#run-2)). One Windows 11 host and New-family consoles have been measured; degraded Wi-Fi, other hosts and Old-class consoles have not (Old-class hardware is [out of scope](#supported-host-and-supported-device-statement)).
**Milestone:** B, usable desktop. Depends on T09–T13.

This page is the test matrix the issue asks for: which Windows hosts and which consoles the client is known to work with, what was measured on each, and how to fill in the rest the same way. Every cell says where its figure came from. A cell that no run has covered says **untested**; it is not filled in from a similar host or a faster console.

## Supported-host and supported-device statement

What the evidence supports today, and nothing more:

> **Tested:** a **New 2DS XL** at 268 MHz without L2 ([run 2](#run-2)), and a New-family console recorded only as "New 3DS" at 804 MHz + L2 (T05–T09), connecting over home Wi-Fi with a good signal to **Windows 11 Pro, build 26200**, with a local account, Network Level Authentication required and the host's default self-signed certificate. On that host: NLA, the certificate prompt, saving it and connecting again without a prompt, a wrong password reported as such, repeated sessions in one app run with no heap growth, a lost connection reported as such, classic graphics at 16 bpp, and desktop sizes from 400 × 240 to 1200 × 720.
>
> **Not tested:** any other Windows version, edition or build; Windows Server; domain accounts; Microsoft accounts; a CA-signed, changed or expired certificate; reconnecting after a lost connection; degraded Wi-Fi; a New 3DS XL; the New 2DS XL at 804 MHz; any Old 3DS, Old 3DS XL or Old 2DS.
>
> **Old-class consoles are not supported.** Supporting them is still a goal. Nothing measured on New hardware, including the 268 MHz mode, is a result for Old hardware.

**Old-class hardware is out of scope for T14** (the project owner, 21 October 2026): no Old 3DS, Old 3DS XL or Old 2DS is available to test with. Their rows stay **untested** and Old-class support stays a goal for a later task, not a release promise. The 268 MHz row is the closest estimate available meanwhile.

Windows Home editions cannot host Remote Desktop and are out of scope ([technical basis](technical-basis.md#feasibility-evidence-and-limits)). **GNOME Remote Desktop** needs the graphics pipeline, which only New consoles run ([T18](pipeline-3ds.md)); its rows are [below](#matrix-gnome-remote-desktop). Remote Login works on a New 2DS XL; Desktop Sharing has not been run on hardware.

Update this statement whenever a matrix row changes. A host or device is added to **Tested** only after a logged run of the whole [procedure](#procedure).

## Matrix: Windows hosts

All over LAN Wi-Fi: T05–T07 on a "New 3DS" at 268 MHz (the default then), T08–T09 on a "New 3DS" at 804 MHz + L2 (the default from T08 until the Settings tab made 268 MHz the default again), [run 2](#run-2) on a New 2DS XL at 268 MHz. NLA required on the host in every row: the client offers nothing else.

| Host | NLA (CredSSP) | Wrong password | Certificates | Classic graphics, 16 bpp | 400 × 240 accepted | Larger desktops | Reconnect | Source |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| **Windows 11 Pro, build 26200** (25H2), local account; NLA required (`UserAuthentication` 1), TLS (`SecurityLayer` 2) | **Pass**: `HYBRID (CredSSP)`, NTLMv2 through SPNEGO, every attempt | **Pass**: fails in `nla` with `ERRCONNECT_LOGON_FAILURE`, shown as "Wrong user name or password" ([run 2](#run-2)) | Self-signed + name mismatch: prompt, saved with **X**, later connections use the saved decision without a prompt: **pass**. Rejected, changed, expired: untested on hardware | **Pass**: surface command flags 0x0, no graphics pipeline, `PIXEL_FORMAT_RGB16`; only bitmap updates, no orders | **Pass**: no fallback needed | 1200 × 720 **pass** ([T09](dirty-regions-3ds.md#hardware-results), [run 2](#run-2)); larger sizes reported fitting the screen, no logs ([T08 run 2](desktop-3ds.md#hardware-results)) | **Pass** in one app run: 2 sessions, the wrong password and a 3rd session, each back to 1,289K heap ([run 2](#run-2)); T06's 4th-connection timeout did not recur. After a lost connection: untested | [T06](nla-3ds.md#hardware-results), [T07](graphics-3ds.md#hardware-results), [T08](desktop-3ds.md#hardware-results), [T09](dirty-regions-3ds.md#hardware-results), [run 2](#run-2) |
| Windows 11, domain or Microsoft account | Untested | Untested | Untested | Untested | Untested | Untested | Untested | |
| Windows 10 Pro / Enterprise | Untested | Untested | Untested | Untested | Untested | Untested | Untested | |
| Windows Server 2016 | Untested | Untested | Untested | Untested | Untested | Untested | Untested | |
| Windows Server 2019 | Untested | Untested | Untested | Untested | Untested | Untested | Untested | |
| Windows Server 2022 | Untested | Untested | Untested | Untested | Untested | Untested | Untested | |
| Windows Server 2025 | Untested | Untested | Untested | Untested | Untested | Untested | Untested | |
| Kerberos-only host or domain | **Not supported**: built without Kerberos (`WITH_KRB5=OFF`, [audit](freerdp-audit.md#authentication-coverage)) | | | | | | | |

Server rows: a Server host without the Remote Desktop Session Host role allows two administrative sessions; record which was used. A Server host with RDS licensing behaves differently in the licensing stage, which no run has seen yet.

## Matrix: GNOME Remote Desktop

GNOME refuses any client without the graphics pipeline, 32 bpp and the `drdynvc` channel. The client connects to it again with the pipeline on a New console, at 804 MHz with the L2 cache, decoding RemoteFX progressive; an Old console says "Host needs a New 3DS" ([T18](pipeline-3ds.md#how-a-connection-goes-now)). Remote Login has run on hardware ([T18 results](pipeline-3ds.md#hardware-results)); Desktop Sharing has run only in the [loopback check](pipeline-3ds.md#desktop-loopback-check).

| Host | Console | Hardware encoder | Codec | Connects | Frame rate and input usable | Update timings | Peak heap | Source |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| GNOME Remote Desktop, **Desktop Sharing** (version not yet recorded) | New 3DS / New 2DS XL | Untested | Untested (RemoteFX progressive expected) | Untested | Untested | Untested | Untested | [procedure](pipeline-3ds.md#hardware-test-procedure) |
| GNOME Remote Desktop, **Remote Login** (GDM, then redirection over RDSTLS); version not recorded | **New 2DS XL**, 804 MHz + L2 (switched on by the pipeline) | Not recorded | RemoteFX progressive (AVC not offered) | **Pass**: classic refused, pipeline, two redirections over RDSTLS, 2,427 ms | **Pass**, reported usable | Decode mean 23.9 ms per update (max 392 ms); frame mean 49 ms; input 66–135 ms (one 5.9 s outlier at logoff) | 54,993K of 90,168K (before the redirection fix) | [T18](pipeline-3ds.md#hardware-results) |
| GNOME Remote Desktop, either mode | **Old 3DS / Old 2DS** | | | Expected to refuse with **"Host needs a New 3DS"**: untested on hardware | | | | |

A GNOME row is filled from the `rdp matrix: pipeline` lines ([below](#what-the-log-records)) together with the GNOME version and whether the host has a hardware H.264 encoder, which the client cannot learn.

## Matrix: consoles

| Console | Ran | Heap limit | Peak heap | Connection thread (`rx` busy) | Present / flush | Input to screen | Source |
| --- | --- | --- | --- | --- | --- | --- | --- |
| **"New 3DS"** (model not recorded), 804 MHz + L2 | RDP sessions (T08–T09) | **90,496K** | **9,244K** at 400 × 240, **10,659K** at 1200 × 720 (with patch 0003); 14,609K at 400 × 240 before it ([T07](graphics-3ds.md#hardware-results)) | 1.7 % mean, 17.6 % worst 10 s at 400 × 240; 4.5 % mean, 20.1 % worst at 1200 × 720 | `dirty` 0.06–0.13 ms a drawn frame; flush 0.30 ms every frame | Mean **138 ms** (50 probes) and **316 ms** (20 probes) on two runs; outliers to 1.96 s | [T09](dirty-regions-3ds.md#hardware-results) |
| "New 3DS" (model not recorded), 268 MHz, no L2 | Connecting and the first updates (T05–T07, the default speed then); an interactive session **reported working**, no figures ([run 1](#run-1)) | 90,496K | 14,609K at 400 × 240 (T07, before patch 0003) | Not recorded | Not recorded | Not recorded | [T05](freerdp-3ds.md#hardware-results)–[T07](graphics-3ds.md#hardware-results), [run 1](#run-1) |
| **New 2DS XL, 268 MHz, no L2** (Old-class **approximation**) | RDP sessions at 1200 × 720 ([run 2](#run-2)); the WinPR test ([T04](winpr-3ds.md#hardware-results)) | **90,288K** | **10,659K** at 1200 × 720 | **14.1–23.4 %** mean over a session, **37.9 %** worst 10 s | `dirty` 0.29–0.40 ms a drawn frame (max 5.8 ms); flush 0.25 ms every frame | Mean **92 ms** (13 probes), max 234 ms | [run 2](#run-2) |
| New 2DS XL, 804 MHz + L2 | WinPR test only | Untested | Untested | Untested | Untested | Untested | |
| New 3DS XL | Not run | Untested | Untested | Untested | Untested | Untested | |
| **Old 3DS** | Not run | Untested | Untested | Untested | Untested | Untested | |
| **Old 3DS XL** | Not run | Untested | Untested | Untested | Untested | Untested | |
| **Old 2DS** | Not run | Untested | Untested | Untested | Untested | Untested | |

Which New model the T05–T09 runs used was not recorded beyond "New 3DS" (before T14 the log could only tell New from Old). It may be the same New 2DS XL; that is not assumed here. From T14 the log header names the exact model ([logging](#what-the-log-records)).

## Matrix: network

| Condition | Host | Console | Connect (no user waits) | First update after activation | Latency | Session survived | Source |
| --- | --- | --- | --- | --- | --- | --- | --- |
| LAN, home Wi-Fi, signal not recorded | Windows 11 | "New 3DS" | 1,427–2,226 ms (T06), 1,688–1,868 ms (T07), both at 268 MHz | 2,226–2,696 ms | 138 and 316 ms mean (T09, 804 MHz) | Yes, minutes at a time; ended by the user or by signing out | [T06](nla-3ds.md#hardware-results), [T07](graphics-3ds.md#hardware-results), [T09](dirty-regions-3ds.md#hardware-results) |
| **LAN, home Wi-Fi, 3 of 3 bars throughout** | Windows 11 Pro 26200 | New 2DS XL, 268 MHz | **1,422–1,985 ms** | **1,920–2,054 ms** (1200 × 720) | 92 ms mean | Yes; ended by the user, or by the Wi-Fi loss below | [run 2](#run-2) |
| Degraded Wi-Fi (1 bar or less) | | | Untested | Untested | Untested | Untested | |
| Wi-Fi lost mid-session (lid closed) | Windows 11 | New 3DS | | | | **No**, by design: the 3DS turns Wi-Fi off in sleep, the session ends and the log says `session lost` ([T09 run 2](dirty-regions-3ds.md#run-2)) | [T09](dirty-regions-3ds.md#run-2) |
| The 3DS's Wi-Fi lost mid-session | Windows 11 Pro 26200 | New 2DS XL, 268 MHz | | | | **No**, as expected: the session ended at once with "Connection lost" (`ERRCONNECT_CONNECT_TRANSPORT_FAILED`; FreeRDP: "Network interface is not configured"), cleanly, heap back to 1,289K | [run 2](#run-2) |
| Reconnecting with **A** once the network is back | | | Untested | | | | |

## Old-class budget

The figures that decide whether Old hardware is possible, and what is known about each. None of them has been measured on an Old console.

- **Memory.** On New consoles the heap limit is 90,288–90,496K and a session peaks at 9.2–10.7 MB, the same at 268 MHz ([run 2](#run-2)) ([T09](dirty-regions-3ds.md#hardware-results)), about 7 MB of which is FreeRDP's context before connecting (mostly the bulk compression contexts, [T05](freerdp-3ds.md#hardware-results)). An Old console gives an application much less memory than a New one, and how much a `.3dsx` gets depends on how the Homebrew Launcher was started. The log header now records the heap limit and the `rdp matrix` line records peak against limit, so the first Old run answers this. If the limit turns out tight, the [deferred memory pass](freerdp-3ds.md#open-items) (the bulk compression contexts, 6.9 MB) is the next thing to try.
- **CPU in a session.** An Old console has a 268 MHz ARM11 and no L2 cache. At 1200 × 720 on New hardware, dropping from 804 MHz + L2 to 268 MHz without L2 took the connection thread from 4.5 % to 14–23 % busy over a session, and from 20 % to 38 % in the busiest 10 s; presenting a drawn frame went from about 0.07 ms to 0.3–0.4 ms, still about 2 % of a frame ([run 2](#run-2), [T09](dirty-regions-3ds.md#hardware-results)). A full-screen repaint costs up to 150 ms of decoding at that speed (the `paint` maximum), which is a visible pause but not a stall. So the CPU leaves headroom at Old-class clock speed, on New hardware. An Old console's memory bus and Wi-Fi are different, so this stays an estimate.
- **Connecting.** T05–T07 ran before the app turned on 804 MHz, so they are the figures measured at Old-class clock speed (on New hardware, whose default 268 MHz mode was then used): the TLS handshake took about 0.5 s, NLA about 0.1 s, and a whole connection 1.4–2.2 s without user waits, with the first desktop update 2.2–2.7 s after activation ([T05](freerdp-3ds.md#hardware-results), [T06](nla-3ds.md#hardware-results), [T07](graphics-3ds.md#hardware-results)). Run 2 repeats these on a New 2DS XL at 268 MHz: TLS 461–467 ms once the certificate was known, NLA 88–107 ms, connections in 1.4–2.0 s. Connecting is affordable at that speed.
- **Network.** The Old consoles' Wi-Fi has not been tried with this client.
- **Display.** The 400 × 240 viewport is the same on every model. Scaling a 1200 × 720 desktop to fit costs more per update than 400 × 240; an Old-class row should record both sizes.

Old-class support stays an aspiration until a row for an Old console is filled in from its own run.

## Procedure

One pass of this procedure fills one row of the host matrix and one row of the console matrix. Use the latest `freerdp-3ds` CI artifact and note its version from the log header. The steps reuse the earlier tasks' procedures, which say in more detail what to look for.

### Prepare the host

1. A stock Windows Pro, Enterprise or Server host. Remote Desktop on, **"Require devices to use Network Level Authentication" ticked**, nothing else changed. No companion software.
2. Record, in PowerShell as administrator:

   ```powershell
   Get-ComputerInfo -Property WindowsProductName, WindowsEditionId, OsBuildNumber, OsVersion
   (Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control\Terminal Server\WinStations\RDP-Tcp').UserAuthentication  # 1: NLA required
   (Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control\Terminal Server\WinStations\RDP-Tcp').SecurityLayer       # 2: TLS
   Get-ChildItem 'Cert:\LocalMachine\Remote Desktop' | Format-List Subject, Issuer, NotAfter, Thumbprint
   ```

   Also `winver`'s full build (for example 26100.2314), and the account type: local, domain or Microsoft. `WindowsProductName` says **Windows 10** on Windows 11 too (Windows never updated that registry value); go by `OsBuildNumber`: 22000 or higher is Windows 11.
3. Sign in at the host as the test user and open Task Manager on the **Performance** tab, so something redraws during the session ([T07](graphics-3ds.md#hardware-test-procedure)).

### Prepare the console

4. Note the model and, if possible, the system version (System Settings, top right). The log header records the model and Wi-Fi bars; check that it does.
5. On the **Settings** tab, set **Logging** to on (it is off by default, and without it there is no `diag.log`) and **CPU** to **804 MHz + L2**. Delete `known-hosts` from `sdmc:/3ds/3ds-rdp/` so the certificate cases start clean. Keep the old `diag.log` somewhere else, or note the time, so one run's lines are easy to find.

### Run (LAN, good signal)

6. **NLA and certificate:** add a profile for the host by IP, connect, enter the password. Record the prompt's problems (expected `self-signed, name mismatch`) and check the SHA-256 fingerprint against the host. Press **X** to save it ([T13 steps 3–4](profiles-3ds.md#hardware-test-procedure)).
7. **Graphics, 400 × 240:** on the desktop, five clicks on the Start button with **A** (open, close), with the desktop otherwise still: each is a latency probe. Drag a window with **A** held for about 10 s. **START** to disconnect.
8. **Reconnect:** press **A** on the "Session ended" screen and enter the password: no prompt, `cert saved certificate`. Repeat until there are **five sessions** in this app run. Each should reach the desktop; the `rdp context freed` heap should be the same after each.
9. **Wrong password:** once, then the right one ([T13 step 5](profiles-3ds.md#hardware-test-procedure)).
10. **Larger desktops:** change the profile's **Size** to 800 × 480 and then 1200 × 720. At each, the five Start clicks and a window drag; press **Y** for one to one and back.
11. **Lost connection:** during a session, switch the host's network off (unplug it or disable the adapter) for 10 s, or move the 3DS out of range. Record what the screen says and whether **A** reconnects once the network is back.
12. **268 MHz** (New consoles only): with no connection open, set **CPU** on the **Settings** tab to **268 MHz**; the log says `settings: cpu 268 MHz, no L2`. Repeat steps 7 and 10 at 400 × 240 and 1200 × 720. This is the Old-class approximation row.

### Run (degraded Wi-Fi)

13. Move the 3DS away from the access point until the HOME Menu shows **one bar** (or fewer), or put a wall or two between them. Repeat steps 7 and 10 at 400 × 240. The log's `wifi … (min …)` shows what the signal actually was; a run whose minimum stayed at 3 bars is not a degraded run.

### Record

14. Exit with **START** and copy `diag.log` and `rdp-wlog.log`. Check neither holds the password.
15. For each session, copy the two `rdp matrix:` lines, `rdp profile`, `rdp latency … probes`, `rdp present` and `rdp flush`, into a new run section below. Fill the matrix rows from them, and mark anything the run skipped **untested**.
16. Update the [statement](#supported-host-and-supported-device-statement).

## Hardware results

### Run 1

New 3DS switched to 268 MHz without L2, 21 October 2026; reported by the project owner, no logs posted. Host: the Windows 11 machine from T05–T09. **"It all seems to work fine."** Which build, desktop sizes and activities were used was not recorded.

This is the first interactive session at the Old-class clock speed: the client stays usable at a third of the clock without the L2 cache, on New hardware. It is not an Old-console result (memory and Wi-Fi differ), and it gives no figures: a logged run of [steps 7, 10 and 12](#run-lan-good-signal) would give `rx` busy, `present`, latency and peak heap at 268 MHz for the row above.

### Run 2

New 2DS XL, 268 MHz without L2, Wi-Fi 3 of 3 bars from start to end; build `509ccfd` (this branch after merging main), 21 October 2026; `diag.log`, `rdp-wlog.log` and the host's details posted by the project owner [on the PR](https://github.com/soup-bowl/3ds-rdp/pull/33#issuecomment-6312867817). Host: Windows 11 Pro, build 26200 (`Get-ComputerInfo` names it Windows 10 Pro; see [step 2](#prepare-the-host)), the machine from T05–T09: certificate CN `DESKTOP-79P3JDR`, self-signed, valid 2026-09-10 to 2027-03-12, SHA-1 thumbprint `365DC71E…52FB`, SHA-256 `65:b8:9a:8f:…:4d:07` (the same as in T05–T07). NLA required, TLS, local account. Every connection asked for 1200 × 720. The saved certificate decision was forgotten on the Hosts tab before the first one.

| # | Connection | Connect / first update | Session | `rx` busy (worst 10 s) | `present` mean (max); flush | Latency | Peak heap; after | Outcome |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 1 | Prompt: `self-signed, name mismatch`; **X**, `accepted and saved` | 1,985 / 1,992 ms | 47 s | 23.4 % (37.9 %) | 398 µs (5,750); 245 µs | 11 probes, mean 92 ms, max 234 | 10,656K; 1,289K | Session ended (user) |
| 2 | `saved earlier`, no prompt; zoom 1:1 and back | 1,435 / 2,054 ms | 25 s | 20.1 % (27.3 %) | 292 µs (5,815); 247 µs | 2 probes, mean 92 ms | 10,659K; 1,289K | Session ended (user) |
| 3 | Wrong password | fails in `nla` after 1,073 ms | | | | | 8,514K; 1,289K | Wrong user name or password (`ERRCONNECT_LOGON_FAILURE`) |
| 4 | `saved earlier`, right password | 1,422 / 1,920 ms | 19 s | 14.1 % (24.8 %) | 395 µs (5,795); 247 µs | none answered | 10,656K; 1,289K | Connection lost: the 3DS's Wi-Fi went (`BIO_read`: "Network interface is not configured") |

Every session: `HYBRID (CredSSP)`, 1200 × 720 at 16 bpp, classic (surface command flags 0x0), only bitmap updates (210, 92 and 53; no orders), 0 rectangles outside the surface, 0 pointer shapes not decoded. Bitmap repeats were 16 %, 14 % and 2 % of bytes, under the [cache rule](dirty-regions-3ds.md#bitmap-caching). `paint` averaged 15.6–18.9 ms per update, at most 149 ms (a full-screen repaint). The snapshots written at session end took **0.88–0.91 s** at 1200 × 720, against 3.5–3.8 s at 400 × 240 before the 64 KiB buffer ([T07](graphics-3ds.md#hardware-results)). `rdp-wlog.log` had only the lines seen since T05 (SO_KEEPALIVE, no AAD, FreeRDP's own certificate banners, which the client's own decision overrides) and the transport error at the Wi-Fi loss. Only the user name (`casey`) is in the logs.

**Reading.**

- **On this host the client meets every case the run covered**: NLA, the certificate prompt and its saved decision, the wrong password, repeated sessions in one app run, and a lost connection reported in plain words. The heap returned to 1,289K after every connection, failed ones included.
- **At 268 MHz the 1200 × 720 desktop stays usable.** The connection thread was never more than 38 % busy in any 10 s and the main thread spent about 0.6 ms a frame presenting and flushing. Input-to-screen latency (92 ms mean) was lower than in the 804 MHz runs (138 and 316 ms): it is dominated by the host's answer, not by the 3DS's clock speed.
- **Not covered:** 400 × 240 and 800 × 480 in this build; 804 MHz on this console; five sessions (there were three, plus the wrong password); reconnecting with **A** after the Wi-Fi loss; degraded Wi-Fi (the signal stayed at 3 bars).

## What the log records

From this change on, the log has what a matrix row needs:

- **Log header:** console family and exact model from the system settings, CPU mode, Wi-Fi bars at start, and the heap limit (`=== 3DS RDP 1a2b3c4 …, New 3DS (New 2DS XL), cpu 804 MHz + L2, wifi 3/3 ===`).
- **Each connection's first line:** model, CPU mode and Wi-Fi bars (`rdp connect 192.168.1.15:3389, desktop 400x240, New 2DS XL, cpu 804 MHz + L2, wifi 3/3`).
- **At the end of each connection, two `rdp matrix` lines**, after the existing summary:

  ```
  rdp matrix: New 2DS XL, cpu 804 MHz + L2, wifi 3/3 (min 1); HYBRID (CredSSP); heap peak 9244K of 90496K
  rdp matrix: 400x240 -> 400x240 16 bpp classic; connect 1688 ms, 1st update 2226 ms; Session ended
  ```

  (Illustrative, assembled from earlier runs' figures; not captured from hardware.) The first has the console, the CPU mode, the Wi-Fi bars at the start and the fewest seen while the connection lasted, the negotiated security and the peak heap against the limit. The second has the desktop asked for and what the host negotiated, whether graphics stayed classic, the connection time without user waits, the first update after activation, and the outcome in the same words the screen shows. A connection that failed before graphics shows `0x0 0 bpp -`.

A graphics pipeline session (T18, GNOME) adds **two more `rdp matrix` lines**: the codec that carried most commands with its decode time per command and the frame time, and the pipeline's peak heap, the decoders' memory, the memory the codec kept and the surfaces' ([pipeline-3ds.md](pipeline-3ds.md#what-the-log-records)). The second line above then says `pipeline` instead of `classic`, or `capabilities refused` for a host that refused the client.

The existing lines still give the rest: `rdp profile` (the connection thread's busy share, paint and copy; decode and convert separately in a [`PROFILE=1` build](desktop-3ds.md#profiling-builds-t25)), `rdp present` and `rdp flush` (the main thread's cost per frame), and `rdp latency` (input to screen). CPU use in the matrix is the connection thread's `rx` busy share plus the main thread's present and flush per 16.7 ms frame; the client does not measure total CPU load.

What the client cannot learn from the connection is the Windows version, edition and build: RDP does not send them. Those come from step 2.

## Open items

- **Every untested cell above.** The runs that would change the statement most: **degraded Wi-Fi** (the issue asks for it; [step 13](#run-degraded-wi-fi), about five minutes), a Windows Server host, a Windows 10 host, and any Old console.
- **Windows 11 row gaps:** rejected, changed and expired certificates, and reconnecting with **A** after a lost connection (the [T13 procedure](profiles-3ds.md#hardware-test-procedure) covers them).
- **The fourth connection timing out** in T06 after three good sessions did not recur in run 2 (four connections); keep watching for it.
- **Old-class decision:** once an Old console has run the procedure, decide whether to support it, and at which desktop sizes.
- **GNOME rows:** Desktop Sharing, the GNOME version and encoder, and an Old console ([T18 procedure](pipeline-3ds.md#hardware-test-procedure)); Remote Login is done.
