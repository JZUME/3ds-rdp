# Upstream versions for the FreeRDP/WinPR port (T03). Sourced by build scripts.
#
# Bump these together with docs/freerdp-audit.md. The commit hashes are what
# the scripts verify; the tags are only used to fetch.

FREERDP_REPO=https://github.com/FreeRDP/FreeRDP.git
FREERDP_TAG=3.32.2
FREERDP_COMMIT=97eff6ddfbbfaa8e42a126d362686bd001ff8bdc

# OpenSSL 3.5 is the current LTS branch (supported to April 2030).
OPENSSL_REPO=https://github.com/openssl/openssl.git
OPENSSL_TAG=openssl-3.5.9
OPENSSL_COMMIT=45e844fa2a14ec92d146bd8f5778ac130b6625fb

# Static, no plugins, nothing that needs ucontext, dlopen or OpenSSL's own
# sockets (FreeRDP brings its own socket BIOs). MD4 and RC4 come from WinPR's
# internal copies, so the legacy provider and those algorithms are dropped.
OPENSSL_CONFIG_OPTIONS=(
	no-asm no-shared no-module no-dso no-engine no-legacy
	no-sock no-async no-dtls no-quic no-ssl3 no-comp
	no-apps no-tests no-docs no-ui-console no-autoload-config
	no-md4 no-rc4 no-rc2 no-rc5 no-idea no-mdc2 no-bf no-cast no-seed
	no-camellia no-aria no-sm2 no-sm3 no-sm4 no-whirlpool no-srp
	no-ml-kem no-ml-dsa no-slh-dsa no-argon2 no-scrypt no-siphash no-blake2
	no-rmd160 no-dsa no-ec2m no-gost no-ocsp no-ts no-cms no-ct no-cmp
	no-srtp no-nextprotoneg no-ssl-trace
)

# The devkitARM image every devkitARM CI job and the devcontainer run in: a
# dated tag plus its digest, so a release builds with the toolchain its pull
# request was reviewed with. The workflows and .devcontainer/devcontainer.json
# repeat it; the Build workflow's pins job checks they match this line. See
# docs/toolchain.md for how to bump it.
DEVKITARM_IMAGE=devkitpro/devkitarm:20260610@sha256:116afba8df8453961de2936ffab20dd441edf4d682856c1ec8b0e53d7ed0bbf5
