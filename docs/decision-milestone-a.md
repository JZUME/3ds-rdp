# Milestone A decision record: direct RDP on 3DS

**Status:** **Decided: PASS.** The project owner judged milestone A passed on 19 October 2026, after two T08 hardware runs on a New 3DS against an unchanged NLA-required Windows 11 host: the desktop rendered on the top screen, every 3DS control worked as an RDP client should, and desktops up to 1200 × 720 fitted the screen ("works perfectly, and proves the project works"). Direct, NLA-authenticated RDP on the 3DS is viable; the project continues. The logged timing and memory figures were not posted and remain to be recorded; the decision does not rest on the proposed thresholds [below](#proposed-reading-of-the-t08-hardware-run).
**Date:** 19 October 2026
**Issue:** [T08](https://github.com/soup-bowl/3ds-rdp/issues/8)
**Basis:** [technical-basis.md](technical-basis.md), "Go/no-go experiment" and R1–R5

## Decision

| | |
| --- | --- |
| Outcome | **Pass** |
| Decided by | Project owner, 19 October 2026 ([PR discussion](https://github.com/soup-bowl/3ds-rdp/pull/26)) |
| Evidence | T05–T07 hardware runs; T08 loopback; T08 hardware runs 1 and 2 (owner's reports, no logs) |
| Still to record | `diag.log` figures from a T08 session: heap limit and peak, `rx`/`paint`/`convert`/`copy`/`present`, input-to-screen latency, and the same at 268 MHz |

The technical basis defines the three outcomes:

- **Pass:** a repeatable, certificate-aware, NLA-authenticated direct RDP session on actual hardware, with a visible desktop, functioning input, and enough resource headroom to build the proposed interface.
- **Hold:** Windows fallback, memory or input issues appear fixable but need bounded experiments.
- **Stop:** the required FreeRDP/WinPR/NLA path cannot be made to fit or interoperate on target hardware at practical effort; a custom remote service would be required. VNC is not a substitute.

## Evidence

| Criterion | Evidence | Where | State |
| --- | --- | --- | --- |
| FreeRDP/WinPR builds and runs on the 3DS | WinPR primitives pass on a New 2DS XL (sockets still untested in that test app); FreeRDP core links at about 3.4 MB | [T04](winpr-3ds.md#hardware-results), [T05](freerdp-3ds.md#hardware-results) | **Met** |
| Direct RDP to an unchanged host, no helper | Windows' own RDP service; nothing installed on the host | T05–T07 | **Met** |
| NLA required and used | `HYBRID (CredSSP)`, NTLMv2 through SPNEGO; NLA-only client, no downgrade | [T06](nla-3ds.md#hardware-results) | **Met** |
| Certificate-aware | Self-signed certificate shown with SHA-256 fingerprint, accepted explicitly, remembered in memory; changed certificate rejected without a prompt (loopback); no accept-all | T06 | **Met** for the experiment; durable decisions are T13 |
| Repeatable | Three NLA sessions in one app run (T06); two runs with graphics (T07). A fourth T06 connect timed out in TCP, unexplained | T06, T07 | **Met on New 3DS**, one open anomaly |
| Clean disconnect | `disconnected by user` every time; heap back to the same 1,290K after each context is freed | T06, T07 | **Met** |
| First desktop update | 400 × 240 at 16 bpp accepted by Windows 11; classic bitmap updates decoded with no buffer errors; `desktop.bmp` shows the desktop | [T07](graphics-3ds.md#hardware-results) | **Met** |
| Visible desktop on the device | Presentation into the top-screen framebuffer; loopback: framebuffer equals the decoded viewport outside the cursor. Hardware: "the desktop renders fine" | [T08](desktop-3ds.md#hardware-results) | **Met on hardware** (owner's report) |
| Functioning input | Pointer, left/right click, drag, wheel, arrow keys, Enter and Unicode text. Hardware: "all button options work perfectly" and it "operates as I would expect from an RDP client" | T08 | **Met on hardware** (owner's report) |
| Text, scrolling, moving window | Typed text and the wheel worked on hardware; the logged procedure covers the rest | T08 procedure | **Partly shown**, logs to come |
| Larger workspace (R1) | Desktops up to 1200 × 720 are scaled to fit the screen; loopback verified against an independent filter. Hardware run 2: "works perfectly". Small text needs zoom at 2.5× and 3× (T10) | [T08](desktop-3ds.md#larger-desktops-fit-to-the-screen) | **Met on hardware** for fit (owner's report); zoom is T10 |
| Memory headroom | Peak heap 14.6 MB at 400 × 240 (T07), 20.3 MB at 800 × 480 (T06), before the codec patch. With it, the loopback peak fell from 15.6 to 8.4 MB at 400 × 240 and from 30.7 to 9.9 MB at 1200 × 720. The heap limit is now logged; not yet known | T06, T07, [T08](desktop-3ds.md#decoders-and-memory) | **Partly known** |
| CPU headroom | Connection time 1.4–2.2 s; first update 2.2–2.7 s after activation (Windows logging on). Decode, conversion, copy and presentation are now timed separately | T06, T07, T08 | **To measure** |
| Latency | Input-to-screen probes per click and key | T08 | **To measure** |
| Old-class hardware | No Old 3DS run. The New 3DS can now run at 268 MHz without L2 for an estimate | T08 | **Open** |

## Proposed reading of the T08 hardware run

The basis gives no numbers for "enough headroom". These thresholds were proposed for reading a logged run; the owner decided on the hardware behaviour instead, so they now serve as targets to check when the figures are logged:

| Measure | Pass | Hold | Stop |
| --- | --- | --- | --- |
| Desktop on screen, legible text | Yes | Artefacts or corruption with a likely cause | Cannot be shown |
| Clicks, drag, wheel, typed text on Windows | All work | One fails with a likely fix (for example Unicode text needing scancodes) | Input cannot reach the host |
| Input-to-screen latency, Start button clicks on LAN | Under 250 ms typical | 250–1,000 ms | Over a second, with no single stage to blame |
| Connection thread busy (`rx`) while dragging a window at 804 MHz | Under 50 % | Above 50 % but one stage dominates and has a known fix (caches, second core, dirty regions) | Saturated and spread across stages |
| Peak heap against the heap limit at 400 × 240 | Under half | Over half, with large known consumers to trim (codec contexts, bulk compression) | Does not fit |
| Repeat sessions in one run | At least two clean | Failures with a cause found | Unexplained failures |

A **pass** at 804 MHz with a **hold** at 268 MHz would mean New-first development as the basis recommends, with Old-class support decided later on measured figures.

## Unresolved risks

These stay open whatever the outcome; none of them is covered by milestone A.

1. **Old 3DS.** No run on Old hardware. 268 MHz on a New 3DS is only an approximation; the Old 3DS also has less memory for applications and slower Wi-Fi.
2. **Heap at larger workspaces.** 20.3 MB at 800 × 480 before T08's codec patch (T06); the patch removes the decoders that grew with the desktop, but the 3DS figure at 1200 × 720 is still to measure. The bulk compression contexts (about 7 MB) are the next large consumer.
3. **Bitmap-only graphics.** With no bitmap or glyph cache, Windows sends text and images as bitmaps. Scrolling and window moves may cost much more bandwidth and decode time than an idle desktop; T09 adds caches where traces justify them.
4. **One core.** The connection thread and presentation share the application core; the New 3DS's second application core is unused.
5. **Keyboard.** Text goes as Unicode key events. Windows accepts them in ordinary applications, but some programs read scancodes only; modifiers and shortcuts need the T10–T12 keyboard.
6. **Small desktop.** At 400 × 240 Windows lays out a cramped desktop. Larger desktops now fit the screen, but small text needs a 1:1 zoom with panning to read at 2.5× and 3× (T10).
7. **Certificates.** No CA bundle and no durable decisions on the SD card yet (T13).
8. **Password residue.** The system keyboard's shared memory is freed without being cleared (T06).
9. **FreeRDP large-pointer bug.** Worked around in the client; to be reported upstream (T07).
10. **Robustness.** The fourth T06 connect that timed out, repeated sessions with graphics in one run, the HOME Menu, sleep, weak Wi-Fi and reconnect are untested.
11. **Windows coverage.** One Windows 11 host, edition and build not recorded; no Windows Server or domain account.

## After the decision

The outcome is **pass**, so the first line applies. The owner has asked about a zoom for the larger desktops; it is part of T10, and nothing seen so far makes memory the obstacle: the full desktop surface is already held (1.65 MiB at 1200 × 720) and a 1:1 view is a 400 × 240 crop of it.

- **Pass:** milestone B (T09 onwards): dirty regions and caches, pan and zoom, the lower-screen keyboard and pointer, durable certificates. Optional VNC work may be considered only after this point (R4).
- **Hold:** list the bounded experiments, each with its measure and a limit, and repeat the T08 procedure after them.
- **Stop:** record the failing stage and figures here and close the project as specified.
