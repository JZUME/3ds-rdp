# T14: Windows compatibility and the Old-model budget

**Status:** Matrix and procedure in place; **most cells untested**. One Windows 11 host and one New 3DS have been measured. No Old-class console has run the client.
**Milestone:** B, usable desktop. Depends on T09–T13.

This page is the test matrix the issue asks for: which Windows hosts and which consoles the client is known to work with, what was measured on each, and how to fill in the rest the same way. Every cell says where its figure came from. A cell that no run has covered says **untested**; it is not filled in from a similar host or a faster console.

## Supported-host and supported-device statement

What the evidence supports today, and nothing more:

> **Tested:** a New 3DS (sessions at 804 MHz + L2; connecting also at 268 MHz) connecting over home Wi-Fi to one Windows 11 host (edition and build not recorded), local account, Network Level Authentication required, the host's default self-signed certificate, classic graphics at 16 bpp, at desktop sizes from 400 × 240 to 1200 × 720.
>
> **Not tested:** any other Windows version, edition or build; Windows Server; domain accounts; Microsoft accounts; a CA-signed certificate; any Old 3DS, Old 3DS XL or Old 2DS; a New 3DS XL or New 2DS XL running the RDP client; degraded Wi-Fi.
>
> **Old-class consoles are not supported.** Supporting them is still a goal. Nothing measured on New hardware, including the 268 MHz mode, is a result for Old hardware.

**Old-class hardware is out of scope for T14** (the project owner, 21 October 2026): no Old 3DS, Old 3DS XL or Old 2DS is available to test with. Their rows stay **untested** and Old-class support stays a goal for a later task, not a release promise. The 268 MHz row is the closest estimate available meanwhile.

Windows Home editions cannot host Remote Desktop and are out of scope ([technical basis](technical-basis.md#feasibility-evidence-and-limits)). GNOME Remote Desktop has reached the NLA request ([T05](freerdp-3ds.md#hardware-results)) but not a session; it is not a Windows host and not part of the statement.

Update this statement whenever a matrix row changes. A host or device is added to **Tested** only after a logged run of the whole [procedure](#procedure).

## Matrix: Windows hosts

All on a New 3DS over LAN Wi-Fi: T05–T07 at 268 MHz (the default then), T08–T09 at 804 MHz + L2 (the default from T08 until the Settings tab made 268 MHz the default again). NLA required on the host in every row: the client offers nothing else.

| Host | NLA (CredSSP) | Wrong password | Certificates | Classic graphics, 16 bpp | 400 × 240 accepted | Larger desktops | Reconnect | Source |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| **Windows 11** (edition, build not recorded), local account | **Pass**: `HYBRID (CredSSP)`, NTLMv2 through SPNEGO, every attempt | Untested (loopback only) | Self-signed + name mismatch: prompt, accept for the run, **pass**. Saved, rejected, changed, expired: untested on hardware | **Pass**: surface command flags 0x0, no graphics pipeline, `PIXEL_FORMAT_RGB16` | **Pass**: no fallback needed | 1200 × 720 **pass** ([T09](dirty-regions-3ds.md#hardware-results)); larger sizes reported fitting the screen, no logs ([T08 run 2](desktop-3ds.md#hardware-results)) | Partial: 3 of 3 sessions in one run, then the 4th timed out in `tcp` ([T06](nla-3ds.md#hardware-results)). **A** to reconnect (T13): untested | [T06](nla-3ds.md#hardware-results), [T07](graphics-3ds.md#hardware-results), [T08](desktop-3ds.md#hardware-results), [T09](dirty-regions-3ds.md#hardware-results) |
| Windows 11, domain or Microsoft account | Untested | Untested | Untested | Untested | Untested | Untested | Untested | |
| Windows 10 Pro / Enterprise | Untested | Untested | Untested | Untested | Untested | Untested | Untested | |
| Windows Server 2016 | Untested | Untested | Untested | Untested | Untested | Untested | Untested | |
| Windows Server 2019 | Untested | Untested | Untested | Untested | Untested | Untested | Untested | |
| Windows Server 2022 | Untested | Untested | Untested | Untested | Untested | Untested | Untested | |
| Windows Server 2025 | Untested | Untested | Untested | Untested | Untested | Untested | Untested | |
| Kerberos-only host or domain | **Not supported**: built without Kerberos (`WITH_KRB5=OFF`, [audit](freerdp-audit.md#authentication-coverage)) | | | | | | | |

Server rows: a Server host without the Remote Desktop Session Host role allows two administrative sessions; record which was used. A Server host with RDS licensing behaves differently in the licensing stage, which no run has seen yet.

## Matrix: consoles

| Console | Ran | Heap limit | Peak heap | Connection thread (`rx` busy) | Present / flush | Input to screen | Source |
| --- | --- | --- | --- | --- | --- | --- | --- |
| **New 3DS**, 804 MHz + L2 | RDP sessions (T05–T09) | **90,496K** | **9,244K** at 400 × 240, **10,659K** at 1200 × 720 (with patch 0003); 14,609K at 400 × 240 before it ([T07](graphics-3ds.md#hardware-results)) | 1.7 % mean, 17.6 % worst 10 s at 400 × 240; 4.5 % mean, 20.1 % worst at 1200 × 720 | `dirty` 0.06–0.13 ms a drawn frame; flush 0.30 ms every frame | Mean **138 ms** (50 probes) and **316 ms** (20 probes) on two runs; outliers to 1.96 s | [T09](dirty-regions-3ds.md#hardware-results) |
| New 3DS, 268 MHz, no L2 (Old-class **approximation**) | Connecting and the first updates (T05–T07, the default speed then); an interactive session **reported working**, no figures ([run 1](#run-1)) | as above | 14,609K at 400 × 240 (T07, before patch 0003); a session: not recorded | Not recorded | Not recorded | Not recorded | [T05](freerdp-3ds.md#hardware-results)–[T07](graphics-3ds.md#hardware-results), [run 1](#run-1) |
| New 3DS XL | Not run | Untested | Untested | Untested | Untested | Untested | |
| New 2DS XL | WinPR test only ([T04](winpr-3ds.md#hardware-results)); not the RDP client | Untested | Untested | Untested | Untested | Untested | |
| **Old 3DS** | Not run | Untested | Untested | Untested | Untested | Untested | |
| **Old 3DS XL** | Not run | Untested | Untested | Untested | Untested | Untested | |
| **Old 2DS** | Not run | Untested | Untested | Untested | Untested | Untested | |

Which New model the T05–T09 runs used was not recorded beyond "New 3DS". From this build the log header names the exact model ([logging](#what-the-log-records)).

## Matrix: network

| Condition | Host | Console | Connect (no user waits) | First update after activation | Latency | Session survived | Source |
| --- | --- | --- | --- | --- | --- | --- | --- |
| LAN, home Wi-Fi, signal not recorded | Windows 11 | New 3DS | 1,427–2,226 ms (T06), 1,688–1,868 ms (T07), both at 268 MHz | 2,226–2,696 ms | as above | Yes, minutes at a time; ended by the user or by signing out | [T06](nla-3ds.md#hardware-results), [T07](graphics-3ds.md#hardware-results), [T09](dirty-regions-3ds.md#hardware-results) |
| Degraded Wi-Fi (1 bar or less) | | | Untested | Untested | Untested | Untested | |
| Wi-Fi lost mid-session (lid closed) | Windows 11 | New 3DS | | | | **No**, by design: the 3DS turns Wi-Fi off in sleep, the session ends and the log says `session lost` ([T09 run 2](dirty-regions-3ds.md#run-2)) | [T09](dirty-regions-3ds.md#run-2) |
| Wi-Fi lost mid-session (access point off), then **A** | | | Untested | | | Untested | |

## Old-class budget

The figures that decide whether Old hardware is possible, and what is known about each. None of them has been measured on an Old console.

- **Memory.** On a New 3DS the heap limit is 90,496K and a session peaks at 9.2–10.7 MB ([T09](dirty-regions-3ds.md#hardware-results)), about 7 MB of which is FreeRDP's context before connecting (mostly the bulk compression contexts, [T05](freerdp-3ds.md#hardware-results)). An Old console gives an application much less memory than a New one, and how much a `.3dsx` gets depends on how the Homebrew Launcher was started. The log header now records the heap limit and the `rdp matrix` line records peak against limit, so the first Old run answers this. If the limit turns out tight, the [deferred memory pass](freerdp-3ds.md#open-items) (the bulk compression contexts, 6.9 MB) is the next thing to try.
- **CPU in a session.** An Old console has a 268 MHz ARM11 and no L2 cache. On a New 3DS at 804 MHz, the connection thread was at most 20 % busy in any 10 s and presenting a frame took about 0.1 ms; at a third of the clock and with no L2 both grow, by an amount no run has measured. The 268 MHz mode on a New 3DS is the cheapest estimate: run the [procedure](#procedure) with it, but record it in its own row, not as Old.
- **Connecting.** T05–T07 ran before the app turned on 804 MHz, so they are the figures measured at Old-class clock speed (on New hardware, whose default 268 MHz mode was then used): the TLS handshake took about 0.5 s, NLA about 0.1 s, and a whole connection 1.4–2.2 s without user waits, with the first desktop update 2.2–2.7 s after activation ([T05](freerdp-3ds.md#hardware-results), [T06](nla-3ds.md#hardware-results), [T07](graphics-3ds.md#hardware-results)). Connecting is affordable at that speed; using the desktop has not been measured at it.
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

   Also `winver`'s full build (for example 26100.2314), and the account type: local, domain or Microsoft.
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

## What the log records

From this change on, the log has what a matrix row needs:

- **Log header:** console family and exact model from the system settings, CPU mode, Wi-Fi bars at start, and the heap limit (`=== 3DS RDP 1a2b3c4 (T14 compatibility) …, New 3DS (New 2DS XL), cpu 804 MHz + L2, wifi 3/3 ===`).
- **Each connection's first line:** model, CPU mode and Wi-Fi bars (`rdp probe 192.168.1.15:3389, desktop 400x240, New 2DS XL, cpu 804 MHz + L2, wifi 3/3`).
- **At the end of each connection, two `rdp matrix` lines**, after the existing summary:

  ```
  rdp matrix: New 2DS XL, cpu 804 MHz + L2, wifi 3/3 (min 1); HYBRID (CredSSP); heap peak 9244K of 90496K
  rdp matrix: 400x240 -> 400x240 16 bpp classic; connect 1688 ms, 1st update 2226 ms; Session ended
  ```

  (Illustrative, assembled from earlier runs' figures; not captured from hardware.) The first has the console, the CPU mode, the Wi-Fi bars at the start and the fewest seen while the connection lasted, the negotiated security and the peak heap against the limit. The second has the desktop asked for and what the host negotiated, whether graphics stayed classic, the connection time without user waits, the first update after activation, and the outcome in the same words the screen shows. A connection that failed before graphics shows `0x0 0 bpp -`.

The existing lines still give the rest: `rdp profile` (the connection thread's busy share, decode, convert, copy), `rdp present` and `rdp flush` (the main thread's cost per frame), and `rdp latency` (input to screen). CPU use in the matrix is the connection thread's `rx` busy share plus the main thread's present and flush per 16.7 ms frame; the client does not measure total CPU load.

What the client cannot learn from the connection is the Windows version, edition and build: RDP does not send them. Those come from step 2.

## Open items

- **Every untested cell above.** The first runs that would change the statement most: a Windows Server host, a Windows 10 host, the 268 MHz row, a degraded Wi-Fi row, and any Old console.
- **Windows 11 row gaps:** the edition and build, the wrong password, saved/changed/expired certificates, five sessions in one run and reconnecting with **A** (the [T13 procedure](profiles-3ds.md#hardware-test-procedure) covers most of them).
- **The fourth connection timing out** in T06 after three good sessions: watch the reconnect step for it.
- **Old-class decision:** once an Old console has run the procedure, decide whether to support it, and at which desktop sizes.
