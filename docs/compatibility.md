# Compatibility

Which hosts and consoles the client is known to work with. A host or console is listed as working only once it has been run on hardware; anything else says **untested**, and is not filled in from a similar host or a faster console.

## Summary

- **Works:** Windows 11 Pro (build 26200), local account, Network Level Authentication required, the default self-signed certificate; and GNOME Remote Desktop in Remote Login mode. On a **New 2DS XL** and a New-family console recorded as "New 3DS", over home Wi-Fi.
- **Untested:** other Windows versions and editions, Windows Server, domain and Microsoft accounts, CA-signed, changed or expired certificates on hardware, GNOME Desktop Sharing, degraded Wi-Fi, a New 3DS XL, and every Old console.
- **Not supported:** Windows Home (it cannot host Remote Desktop), hosts without NLA, Kerberos-only hosts and domains (the build has no Kerberos).
- **Old 3DS, Old 3DS XL and Old 2DS** are a goal, not a promise: none has been tested. A New 2DS XL at 268 MHz without the L2 cache is the closest estimate, and it stays usable at 1200 × 720. GNOME needs the graphics pipeline, which only New consoles run; an Old console says "Host needs a New 3DS".

## Hosts

| Host | Result |
| --- | --- |
| **Windows 11 Pro 26200**, local account, NLA and TLS required | **Works.** CredSSP with NTLMv2; the certificate prompt, saving it and connecting again without a prompt; a wrong password reported as such; repeated sessions in one run with the heap back to the same figure each time; a lost connection reported as such. Classic graphics at 16 bpp (bitmap updates only, no orders), every desktop size from 400 × 240 to 1200 × 720 |
| **GNOME Remote Desktop, Remote Login** (GDM, then redirection over RDSTLS) | **Works** on a New 2DS XL: classic refused, connected again with the pipeline, two redirections, RemoteFX progressive, usable. Decode about 24 ms an update, input 66–135 ms, peak heap under 55 MB |
| GNOME Remote Desktop, Desktop Sharing | Untested on hardware |
| Windows 10, Windows Server 2016–2025, domain or Microsoft accounts | Untested |

On Windows, a Microsoft account signs in with its e-mail address and **password** (a Windows Hello PIN does not work over NLA). Windows renews its self-signed Remote Desktop certificate about every six months, and the client then reports **SERVER CERTIFICATE CHANGED** on purpose ([security.md](security.md#certificates)).

Logins rely on NTLMv2. Microsoft has deprecated NTLM; if a future Windows release turns it off for local accounts, the client would need Kerberos support it does not have.

## Consoles

| Console | Result |
| --- | --- |
| **New 2DS XL, 268 MHz, no L2** | Works at 1200 × 720: connection thread 14–23 % busy (38 % in the busiest 10 s), presenting 0.3–0.4 ms a frame, input to screen 92 ms mean, peak heap 10.7 MB of 90 MB |
| **"New 3DS"** (model not recorded), 804 MHz + L2 | Works: peak heap 9.2 MB at 400 × 240 and 10.7 MB at 1200 × 720; connection thread 2–5 % busy; presenting about 0.1 ms a frame |
| New 2DS XL at 804 MHz, New 3DS XL | Untested |
| Old 3DS, Old 3DS XL, Old 2DS | Untested |

Connecting takes 1.4–2.2 s without the time spent at prompts (TLS about 0.5 s, NLA about 0.1 s), at either clock speed. Closing the lid ends the session: the 3DS turns Wi-Fi off in sleep. With a saved password the client tries to connect again on its own, three times over about 35 s.

## What the log records

With **Logging** on, `diag.log` has what a row above needs:

- **Header:** console model, CPU mode, Wi-Fi bars and the heap limit, such as `New 3DS (New 2DS XL), cpu 804 MHz + L2, wifi 3/3`.
- **At the end of each connection, two `rdp matrix` lines:** the console, CPU mode, Wi-Fi bars at the start and the fewest seen, the negotiated security and peak heap against the limit; then the desktop asked for and negotiated, classic or pipeline, the connection time, the first update and the outcome. A pipeline session adds two more: the codec with its decode and frame times, and the pipeline's memory.
- `rdp profile`, `rdp present`, `rdp flush` and `rdp latency` give CPU use and input-to-screen latency.

RDP does not tell the client the Windows version or build. On the host, in PowerShell:

```powershell
Get-ComputerInfo -Property WindowsProductName, OsBuildNumber
(Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control\Terminal Server\WinStations\RDP-Tcp').UserAuthentication  # 1: NLA required
Get-ChildItem 'Cert:\LocalMachine\Remote Desktop' | Format-List Subject, NotAfter, Thumbprint
```

`WindowsProductName` says Windows 10 on Windows 11 too; build 22000 or higher is Windows 11.

To add a host or console here, run the release checklist below against it with Logging on and read the figures from those lines.

## Release checklist

On a console, with the build to be released, against a stock Windows host with NLA required. Turn **Logging** on first, and delete `known-hosts` from `sdmc:/3ds/3ds-rdp/` so the certificate cases start clean.

1. **Install and start:** the `.3dsx` from the Homebrew Launcher, and the `.cia` through FBI, started from the HOME Menu.
2. **First connection:** add a profile by IP and connect. The prompt says `self-signed, name mismatch`; check the fingerprint against the host and save it with **X**.
3. **Desktop:** click, drag a window, scroll with **L**/**R**, type with **X**, use the Keys, Pad and Touch tabs, and switch fit and 1:1 with **Y**.
4. **Again:** disconnect with **START**, then **A** to connect again: no certificate prompt.
5. **Wrong password:** once, then the right one.
6. **Larger desktop:** set the profile to 1200 × 720 and repeat step 3.
7. **Saved password:** turn Passwords on, connect with **Remember**, then switch the 3DS's Wi-Fi off and on during the session: it should reconnect on its own.
8. **HOME Menu and lid:** open the HOME Menu during a session and go back (the screen is redrawn); close and open the lid (the session ends as **Connection lost**).
9. **Logging off:** turn Logging off (two touches) and check `diag.log`, `rdp-wlog.log` and any snapshots are gone. Neither log should ever contain the password.
10. **New consoles:** repeat step 3 at 268 MHz (Settings tab). If a GNOME host is available, connect to it as well.
