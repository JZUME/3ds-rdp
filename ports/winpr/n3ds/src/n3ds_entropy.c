/**
 * WinPR: Windows Portable Runtime
 * Nintendo 3DS platform layer: system entropy (3ds-rdp port, not upstream)
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include <errno.h>
#include <reent.h>
#include <stdint.h>

#include <3ds.h>

/*
 * newlib's getentropy() calls _getentropy_r(), which neither newlib nor
 * libctru define for the 3DS. Provide it from the system's random number
 * services so that getentropy(), arc4random() and OpenSSL's seed source
 * (built with --with-rand-seed=getrandom, which calls getentropy()) all get
 * real entropy. WinPR's winpr_RAND() goes through OpenSSL's DRBG.
 *
 * The PS service is tried first; the SSL service (what devkitPro's mbedTLS
 * port uses) is the fallback. If neither is available the call fails with
 * EIO, so callers fail instead of running unseeded.
 */

/* Request size per service call; both services take small buffers. */
#define N3DS_ENTROPY_CHUNK 256

static int fill_from_ps(uint8_t* out, size_t len)
{
	if (R_FAILED(psInit()))
		return -1;

	int rc = 0;
	for (size_t off = 0; off < len; off += N3DS_ENTROPY_CHUNK)
	{
		const size_t n = (len - off < N3DS_ENTROPY_CHUNK) ? (len - off) : N3DS_ENTROPY_CHUNK;
		if (R_FAILED(PS_GenerateRandomBytes(out + off, n)))
		{
			rc = -1;
			break;
		}
	}

	psExit();
	return rc;
}

static int fill_from_sslc(uint8_t* out, size_t len)
{
	if (R_FAILED(sslcInit(0)))
		return -1;

	int rc = 0;
	for (size_t off = 0; off < len; off += N3DS_ENTROPY_CHUNK)
	{
		const size_t n = (len - off < N3DS_ENTROPY_CHUNK) ? (len - off) : N3DS_ENTROPY_CHUNK;
		if (R_FAILED(sslcGenerateRandomData(out + off, (u32)n)))
		{
			rc = -1;
			break;
		}
	}

	sslcExit();
	return rc;
}

int _getentropy_r(struct _reent* r, void* buffer, size_t length)
{
	if (!buffer && (length > 0))
	{
		r->_errno = EFAULT;
		return -1;
	}

	if (length == 0)
		return 0;

	if ((fill_from_ps(buffer, length) == 0) || (fill_from_sslc(buffer, length) == 0))
		return 0;

	r->_errno = EIO;
	return -1;
}
