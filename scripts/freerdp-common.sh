# Shared helpers for the FreeRDP/WinPR build scripts. Sourced, not run.
# shellcheck shell=bash

log() { printf '==> %s\n' "$*"; }

run_logged() {
	local logfile=$1
	shift
	if ! "$@" >"${logfile}" 2>&1; then
		tail -n 40 "${logfile}"
		echo "failed: $* (full log: ${logfile})" >&2
		exit 1
	fi
}

# fetch <dir> <repo> <tag> <commit>
# Clones a pinned tag once and refuses a checkout at another commit or with
# local changes; builds always start from pristine upstream.
fetch() {
	local dir=$1 repo=$2 tag=$3 commit=$4
	if [[ ! -d "${dir}/.git" ]]; then
		log "cloning ${repo} ${tag}"
		git -c advice.detachedHead=false clone --quiet --depth 1 --branch "${tag}" "${repo}" "${dir}"
	fi
	local head
	head="$(git -C "${dir}" rev-parse HEAD)"
	if [[ "${head}" != "${commit}" ]]; then
		echo "${dir} is at ${head}, expected ${commit} (${tag}); remove it and re-run" >&2
		exit 1
	fi
	if [[ -n "$(git -C "${dir}" status --porcelain)" ]]; then
		echo "${dir} has local changes; builds must start from pristine upstream" >&2
		exit 1
	fi
}
