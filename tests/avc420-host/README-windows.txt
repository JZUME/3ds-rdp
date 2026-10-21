AVC420 capture for the 3DS RDP spike (T16)
==========================================

avc420-capture.exe records what a Windows Remote Desktop host sends to a
client that offers H.264 (AVC420), to test the New 3DS video decoder with.
Nothing to install. It opens no window: it signs in, acts as a user for
75 seconds by itself (opens a Command Prompt, types, runs a long scrolling
listing, snaps and maximises the window, closes it) and writes files.

While it runs, nobody can use that Windows account: if you are signed in to
the host (at its screen or over Remote Desktop, from this machine too),
Windows moves your session to the capture and back to you afterwards. Save
your work first, and do not touch the host during the 75 seconds.

Easiest: double-click capture-windows.bat. It asks for the host and the user
name, then runs the three desktop sizes one after the other (about 4 minutes).
Each asks for the password (never written anywhere) and, the first time,
whether to trust the host's certificate: answer Y.

Or run one size from a Command Prompt in this folder:

  avc420-capture.exe --out capture-800x480 --name win800x480 /v:HOST /u:USER /cert:tofu /gfx:AVC420 /size:800x480 /bpp:32

Each capture-<size> folder then has:

  summary.txt   what the host sent: the line "N AVC420" is what matters
  activity.txt  when each step of the activity happened
  streams\      <name>-<n>.h264 and .idx: copy these to the 3DS SD card,
                into sdmc:/3ds/3ds-rdp/avc420/
  raw\          everything as received, for the analysis

Zip all the capture-* folders and send them back.

If summary.txt says 0 AVC420, the host sent no H.264 to this client. That is
a result too: send the folders anyway.
