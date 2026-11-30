# Third-party notices

3DS RDP is licensed under the Apache License 2.0 (see [LICENSE](LICENSE)).

The `3ds-rdp.3dsx` and `3ds-rdp.cia` builds statically link the following
third-party software. The source for each is fetched at build time, at the
versions pinned in [`scripts/freerdp-pins.sh`](scripts/freerdp-pins.sh).

## FreeRDP and WinPR

- Project: https://github.com/FreeRDP/FreeRDP
- Version: 3.32.2
- Licence: Apache License 2.0 (the same text as [LICENSE](LICENSE))
- Copyright: the FreeRDP contributors

This project modifies FreeRDP and WinPR for the Nintendo 3DS. The changes are
the patches in [`ports/freerdp/patches/`](ports/freerdp/patches) and
[`ports/winpr/patches/`](ports/winpr/patches), and the 3DS platform layer in
[`ports/winpr/n3ds/`](ports/winpr/n3ds).

## OpenSSL

- Project: https://www.openssl.org/
- Version: 3.5.9
- Licence: Apache License 2.0 (the same text as [LICENSE](LICENSE))
- Copyright: The OpenSSL Project Authors

The build configuration is in [`ports/openssl/3ds.conf`](ports/openssl/3ds.conf).
OpenSSL's own source is not modified.

## libctru

- Project: https://github.com/devkitPro/libctru
- Licence: zlib License
- Copyright: the libctru contributors (smea, yellows8, WinterMute, fincs and others)

> This software is provided 'as-is', without any express or implied warranty.
> In no event will the authors be held liable for any damages arising from the
> use of this software.
>
> Permission is granted to anyone to use this software for any purpose,
> including commercial applications, and to alter it and redistribute it
> freely, subject to the following restrictions:
>
> 1. The origin of this software must not be misrepresented; you must not
>    claim that you wrote the original software. If you use this software in
>    a product, an acknowledgment in the product documentation would be
>    appreciated but is not required.
> 2. Altered source versions must be plainly marked as such, and must not be
>    misrepresented as being the original software.
> 3. This notice may not be removed or altered from any source distribution.

## Toolchain runtime

The binaries also contain the C runtime from devkitARM: newlib (various
permissive licences, listed in newlib's `COPYING.NEWLIB`) and libgcc
(GPL with the GCC Runtime Library Exception, which allows it to be linked into
software under any licence).
