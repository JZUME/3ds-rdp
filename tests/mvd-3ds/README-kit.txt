MVD test kit for the 3DS RDP AVC420 spike (T16)
===============================================

Tests whether the New 3DS hardware video decoder (MVD) decodes the H.264
(AVC420) updates of Remote Desktop's graphics pipeline, how fast, and with
which colours. The streams are real Remote Desktop updates, captured from
FreeRDP's server at three desktop sizes. New 3DS / New 2DS only.

MVD is a system service: a stream it cannot take can crash the whole console
(a Luma exception screen). That is a result, not a fault on your side. The
test writes what it is about to do to sdmc:/3ds/3ds-rdp/mvd-progress.txt
before every decoder call, so after a crash that file says where.

1. Copy the 3ds folder from this kit onto the root of the SD card (merge it
   with the 3ds folder already there). That puts mvd-test.3dsx in sdmc:/3ds/
   and the streams in sdmc:/3ds/3ds-rdp/avc420/.
2. Start "3DS RDP MVD test" from the Homebrew Launcher. The top screen lists
   the streams, smallest first.
3. With the first one (400x240) selected, press A. It runs twice (268 MHz,
   then 804 MHz); the top screen shows a picture every 30 updates. Note
   whether it looks like a terminal window with text and whether the colours
   look right. Wait for "mvd: done" on the lower screen and the list again.
4. Choose the next stream with Down and press A; then the last one.
5. If the console crashes: note which stream, restart, and send
   sdmc:/3ds/3ds-rdp/mvd-progress.txt and mvd-test.log before running again
   (the next run overwrites mvd-progress.txt). Then, if you can, try the
   same stream again with B (leaves the encoder's SEI block out) and then
   with Y (one NAL unit a decoder call instead of the whole update).
6. Send back:
     sdmc:/3ds/3ds-rdp/mvd-test.log
     sdmc:/3ds/3ds-rdp/mvd-progress.txt
     sdmc:/3ds/3ds-rdp/avc420/   the whole folder (it now also holds the
                                 decoder's .mvd.txt, .mvd-268.txt and
                                 .mvd.rgb565 files)
   and what you saw on the top screen.
