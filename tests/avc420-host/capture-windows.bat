@echo off
rem AVC420 capture for the 3DS RDP spike (T16): the three desktop sizes in a row.
setlocal
cd /d "%~dp0"
echo AVC420 capture: three sessions of 75 seconds (400x240, 800x480, 1200x720).
echo Each one signs in as the user below and acts on its own; do not use the host meanwhile.
echo.
set /p HOST=Windows host (name or IP address): 
set /p RDPUSER=User name on that host: 
for %%S in (400x240 800x480 1200x720) do (
	echo.
	echo === %%S ===
	avc420-capture.exe --out capture-%%S --name win%%S /v:%HOST% /u:%RDPUSER% /cert:tofu /gfx:AVC420 /size:%%S /bpp:32
)
echo.
echo Done. Copy the files in each capture-*\streams folder to the 3DS SD card,
echo into sdmc:/3ds/3ds-rdp/avc420/, and zip the capture-* folders to send back.
pause
