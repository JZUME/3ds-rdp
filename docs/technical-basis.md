# Project 3DS RDP — technical basis

**Status:** Feasibility research complete; implementation feasibility unproven on hardware  
**Version:** 1.0 · 21 September 2026  
**Purpose:** Canonical starting point for scope, design decisions, experiments and acceptance criteria.

## Decision in one paragraph

A native Nintendo 3DS client that connects directly to a standard Microsoft RDP host, including a host requiring Network Level Authentication (NLA), appears **technically feasible**. The project is conditional on a hardware proof of concept: a stripped FreeRDP/WinPR build must connect to an unmodified NLA-enabled Windows host, authenticate using CredSSP, activate an RDP session and receive the first desktop update within the 3DS resource budget. Neither research study demonstrated a working port. A VNC-only client or a Windows-side streaming helper does **not** satisfy the project's core requirement.

## Requirements and current interpretation

| ID | Requirement | Acceptance interpretation |
| --- | --- | --- |
| R1 | RDP at the device's full resolution, with zoom | Render the remote desktop across the full **400 × 240 logical top-screen viewport** in 2D. Support a larger remote workspace with pan/zoom and a fit view; start by testing 800 × 480 as a useful second resolution. The stereoscopic top panel's 800 × 240 physical pixels represent 400 pixels per eye, not an 800-pixel-wide 2D desktop. |
| R2 | Touchscreen switches between full ANSI keyboard and remote touch interface | Lower **320 × 240** screen has a complete PC-style on-screen keyboard, including modifiers, function and navigation keys, and a switchable pointer mode. Pointer mode should support trackpad motion, clicks and drag; a direct-touch view of a scaled/cropped remote surface is an additional mode to prototype. Send RDP keyboard and pointer events, not host-side helper commands. |
| R3 | Direct, full interactive RDP without a non-RDP service on the remote | Connect to the host's built-in RDP service with TLS, certificate handling, NLA/CredSSP, authentication, licensing/capability exchange, desktop graphics and keyboard/pointer input. No Windows agent, proxy, custom streamer or VNC server may be required. |
| R4 | RDP is a go/no-go condition | If direct authenticated RDP cannot be made to work within practical device limits, stop this project as specified. VNC may be considered only after the RDP gate is passed. |
| R5 | Gaming is optional | Optimise for administration and ordinary desktop use. Evaluate gaming only after interactive desktop performance is measured; do not make video/audio quality a first-release gate. |

**Scope clarification still needed:** “Full RDP capability” could mean a complete interactive RDP session, as described in R3, or parity with modern clients across audio, RD Gateway, Kerberos-only environments, device redirection, smart cards, UDP, dynamic channels and codecs. The two studies find the former viable and do not establish the latter on all 3DS hardware. Preserve this distinction when making release promises. Other choices to settle before a polished release are the minimum supported Windows version/edition, Old versus New 3DS support policy, and which optional channels matter.

## Feasibility evidence and limits

- A standard Windows RDP server already exposes the necessary protocol. Microsoft's [RDP core specification](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-rdpbcgr/ab35aee7-1cf7-42dc-ac74-d0d7f4ca64f7) and [CredSSP specification](https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-cssp/385a7489-d46b-464c-b224-f7340e308a5c) describe the connection and authentication sequence. Windows must be an edition configured to **host** Remote Desktop; Windows Home is not the ordinary built-in RDP host target.
- [FreeRDP](https://github.com/FreeRDP/FreeRDP) provides the security, authentication and protocol machinery that would be disproportionate to rebuild. Porting its required [WinPR](https://github.com/FreeRDP/FreeRDP) primitives, crypto dependencies and build assumptions to devkitARM/libctru is the principal early risk. The studies recommend a thin client backend, rather than porting the whole desktop application.
- The 400 × 240 top-screen viewport is modest: a full RGB565 image is 187.5 KiB; an 800 × 480 RGB565 workspace is 750 KiB. The hard performance questions are graphics decoding, cache use, colour conversion, copying and texture uploads. The [libctru API](https://libctru.devkitpro.org/) provides the 3DS services needed for networking, input and display integration.
- Old 3DS/3DS XL/2DS hardware has much less CPU and memory headroom than New models. The Old-class path should favour classic drawing orders, bitmap updates, caches, dirty rectangles and an RGB565 display surface. The New family can share that baseline. Its [MVD H.264 service](https://github.com/devkitPro/libctru/blob/36fe1ada5b7ebe53ba4decda36d764a55f8fefb6/libctru/include/3ds/services/mvd.h) makes later RDP Graphics Pipeline AVC420 experiments plausible, but RDP-specific stream integration and AVC444 reconstruction are unproven.
- Existing 3DS streaming projects establish that remote pixels and controls can be shown on the hardware; they do **not** establish direct RDP interoperability. [TinyVNC](https://github.com/badda71/TinyVNC) uses a separate VNC server, and [PinBox](https://github.com/namkazt/PinBox) uses its own PC-side software.

These are feasibility arguments, **not benchmark results for this client**. The original studies estimate roughly 8–14 engineer-weeks for an MVP *after a successful port proof of concept*, and 4–7 months for a polished application by an experienced systems developer. Treat those figures as planning estimates with substantial uncertainty.

## Proposed implementation

1. **Platform and protocol core:** devkitARM/libctru application with a pared-down FreeRDP library and required WinPR components. Bring up sockets, timing, threads/events, entropy, crypto and TLS first. Prefer FreeRDP's supported TLS backend over an unproven adapter to the 3DS SSL service.
2. **Secure session:** TCP → RDP security negotiation → TLS and server-certificate decision → CredSSP/SPNEGO with NTLMv2 initially → RDP licensing/activation. NLA stays enabled on the Windows host. Support trusted certificates and an explicit fingerprint warning/remembered decision for private certificates; never silently accept all certificates. Kerberos-only sites require later investigation.
3. **Conservative graphics:** Advertise only supported capabilities. Start with classic bitmap updates/drawing orders and pointer shapes; disable RDPGFX/H.264, RemoteFX, UDP multitransport and unnecessary channels. Paint updates into a bounded backing store and present dirty regions on the 400 × 240 top display. Verify whether actual target Windows hosts accept 400 × 240 and the selected classic fallback. If a host rejects the dimensions, negotiate a larger supported desktop and use fit/pan rather than asserting native negotiation works.
4. **Display controls:** Native fit view, 1:1 pan/zoom and a tested larger workspace. Use the 3DS graphics pipeline for scaling/compositing where practical. Preserve input coordinate mapping across every zoom and crop state.
5. **Input:** Map physical controls to pointer movement/buttons, then add lower-screen trackpad/direct-touch interaction and a keyboard layout with sticky/toggle modifiers, key-up events, arrows, function keys and Unicode input where supported. Test real PC keyboard behaviours, including drag, double-click and shortcuts.
6. **Later features:** Clipboard is a useful first channel after the core session. Consider audio and optional VNC separately. Evaluate New-only MVD/AVC420 only after the classic RDP client works. RD Gateway, Kerberos-only authentication and broad redirection need distinct compatibility and security work.

## Go/no-go experiment

Build an intentionally minimal `.3dsx` proof of concept. The first objective is to log the connection stages without a polished interface:

`TCP → TLS/certificate decision → CredSSP/NLA → authenticated RDP activation → first desktop update → clean disconnect/reconnect`

Use a stock Windows RDP host with NLA required and no companion software. Record the negotiated security and graphics modes, build size, peak heap, connection time, CPU use and failure stage on one New model; then assess the Old-class target. Do not turn off NLA to declare success. A later graphics experiment must show actual desktop updates, cursor, scrolling, overlapping windows and text, then keyboard and pointer input. Measure decode, colour conversion, texture upload and input-to-display latency separately under LAN and degraded Wi-Fi conditions.

**Pass:** A repeatable, certificate-aware, NLA-authenticated direct RDP session on actual hardware, with visible desktop and functioning input, and enough resource headroom to build the proposed interface. **Hold:** Windows fallback, memory or input issues appear fixable but need bounded experiments. **Stop:** The required FreeRDP/WinPR/NLA path cannot be made to fit or interoperate on target hardware at practical effort; a custom remote service would be required. Do not substitute VNC for this gate.

## Compatibility and release gates

| Area | Minimum evidence |
| --- | --- |
| Windows | Test supported Windows desktop and Server hosts with NLA required; document exact editions/builds and whether classic graphics and small dimensions negotiate. |
| Authentication | Correct local account and domain/NTLM scenarios where available; wrong password and rejected certificate; separate Kerberos-only result. |
| Certificates | Trusted, self-signed, mismatched, expired and changed-key cases; safe default and durable user decisions. |
| Graphics | 400 × 240 viewport; larger remote workspace with fit/pan/zoom; redraw, cursor shapes, text, scrolling and rapid window movement. |
| Input | Modifiers, key down/up, shortcuts, function/navigation keys, right click, drag, double click, Unicode text and zoom-correct pointer mapping. |
| Robustness | Weak network, reconnect, lid/suspend behaviour, repeated sessions and malformed update handling. Never log passwords; bound graphics buffers and caches. |
| Devices | New hardware first; explicit Old-model memory/CPU/performance results before promising Old-model support. |

## Decisions carried forward

- **Required:** Native direct RDP and NLA on an unchanged eligible host; top-screen full logical resolution, zoom and bottom-screen keyboard/pointer switching.
- **Recommended, pending proof:** FreeRDP/WinPR, initial NTLMv2 over TLS, classic RDP graphics, New-first development with an Old-class compatibility goal.
- **Deferred:** Clipboard, audio, Kerberos-only sites, RD Gateway, modern graphics acceleration, VNC and gaming assessment.
- **Unresolved:** Definition of “full RDP capability” beyond the complete interactive session; exact supported Windows hosts; input layout details; acceptable Old-class performance.

## Research provenance

This document synthesises two completed Deep Research reports dated **21 September 2026**: *Native Homebrew RDP Client for Nintendo 3DS: Technical Feasibility Study* and *Feasibility of a Native Homebrew RDP Client for Nintendo 3DS*. Both independently conclude that direct RDP is plausible and recommend FreeRDP/WinPR, NLA-first validation and classic graphics before New-only H.264 experiments. Their feasibility claims have not been independently reproduced by a 3DS build. The links above point to representative upstream specifications and code referenced by the studies; review current library versions and Windows behaviour when implementation begins.
