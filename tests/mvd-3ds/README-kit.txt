MVD test kit for the 3DS RDP AVC420 spike (T16)
===============================================

Tests whether the New 3DS hardware video decoder (MVD) decodes the H.264
(AVC420) updates of Remote Desktop's graphics pipeline, how fast, and with
which colours. The streams are real Remote Desktop updates, captured from
FreeRDP's server at three desktop sizes. New 3DS / New 2DS only.

1. Copy the 3ds folder from this kit onto the root of the SD card (merge it
   with the 3ds folder already there). That puts mvd-test.3dsx in sdmc:/3ds/
   and the streams in sdmc:/3ds/3ds-rdp/avc420/.
2. Start "3DS RDP MVD test" from the Homebrew Launcher and press A.
3. Each stream runs twice (268 MHz, then 804 MHz). The top screen shows a
   picture every 30 updates; note whether it looks like a terminal window
   with text, and whether the colours look right. Wait for "mvd: done" on
   the lower screen (a minute or two). START skips a stream that hangs.
4. Press START to exit, then send back:
     sdmc:/3ds/3ds-rdp/mvd-test.log
     sdmc:/3ds/3ds-rdp/avc420/   the whole folder (it now also holds the
                                 decoder's .mvd.txt, .mvd-268.txt and
                                 .mvd.rgb565 files)
   and what you saw on the top screen.
