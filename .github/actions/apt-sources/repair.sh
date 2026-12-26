#!/usr/bin/env bash
# Put back an Ubuntu apt source the runner image lost, so apt can install
# anything. See action.yml for when and why.
#
# APT_ETC and SUDO exist for the self-test (tools/repo/check_ci_gate.py), which
# runs this against a scratch directory on any OS.
set -euo pipefail

APT_ETC="${APT_ETC:-/etc/apt}"
SUDO="${SUDO-sudo}"
OS_RELEASE="${OS_RELEASE:-/etc/os-release}"

as_root() {
  if [[ -n "${SUDO}" ]]; then "${SUDO}" "$@"; else "$@"; fi
}

if [[ "${RUNNER_OS:-Linux}" != "Linux" ]]; then
  echo "apt sources: not a Linux runner, nothing to check"
  exit 0
fi
# shellcheck disable=SC1090
. "${OS_RELEASE}"
if [[ "${ID:-}" != "ubuntu" ]]; then
  echo "apt sources: not Ubuntu (${ID:-unknown}), nothing to check"
  exit 0
fi

# `apt-get update` fails when any one source fails, and the image lists
# packages.microsoft.com, from which no job installs anything. On 2026-12-15 it
# answered 403 for eight minutes and arm-hints failed after 81 attempts, with
# Ubuntu's archive up all along. apt reads only *.list and *.sources.
for source in "${APT_ETC}/sources.list.d/"*.list "${APT_ETC}/sources.list.d/"*.sources; do
  if [[ -f "${source}" ]] && grep -qs 'packages\.microsoft\.com' "${source}" \
     && ! grep -qsE 'ubuntu\.com|apt-mirrors\.txt' "${source}"; then
    as_root mv "${source}" "${source}.disabled"
    echo "apt sources: disabled ${source}, which no job uses"
  fi
done

# Any enabled line, one-line or deb822, that points at an Ubuntu archive or at
# the image's mirror list. packages.microsoft.com, which every image has, does
# not count: with only that, apt finds none of Ubuntu's packages.
if grep -rqsE '^[[:space:]]*(URIs:|deb[[:space:]]).*(ubuntu\.com|apt-mirrors\.txt)' \
     "${APT_ETC}/sources.list" "${APT_ETC}/sources.list.d/"; then
  echo "apt sources: an Ubuntu archive is configured"
  exit 0
fi

target="${APT_ETC}/sources.list.d/ubuntu.sources"
if [[ -e "${target}" ]]; then
  state="$(wc -c < "${target}" | tr -d ' ') bytes"
else
  state="missing"
fi
echo "::warning::no Ubuntu apt source on this runner (${target}: ${state};" \
     "image ${ImageVersion:-unknown}). This is actions/runner-images#15501; writing the source again."

suites="${VERSION_CODENAME} ${VERSION_CODENAME}-updates ${VERSION_CODENAME}-backports ${VERSION_CODENAME}-security"
keyring="/usr/share/keyrings/ubuntu-archive-keyring.gpg"
signed_by=""
[[ -f "${keyring}" ]] && signed_by="Signed-By: ${keyring}"
if [[ -s "${APT_ETC}/apt-mirrors.txt" ]]; then
  # What a healthy image has: every suite through the mirror list.
  uris="mirror+file:${APT_ETC}/apt-mirrors.txt"
elif [[ "$(uname -m)" == "aarch64" ]]; then
  uris="http://ports.ubuntu.com/ubuntu-ports/"
else
  uris="http://archive.ubuntu.com/ubuntu/"
fi

as_root mkdir -p "${APT_ETC}/sources.list.d"
printf '%s\n' \
  "Types: deb" \
  "URIs: ${uris}" \
  "Suites: ${suites}" \
  "Components: main restricted universe multiverse" \
  ${signed_by:+"${signed_by}"} \
  | as_root tee "${target}" > /dev/null
echo "apt sources: wrote ${target} (${uris})"

# Callers such as ccache-action install without updating, so update here.
if [[ -z "${APT_SKIP_UPDATE:-}" ]]; then
  as_root timeout 240 apt-get -o Acquire::Retries=3 -o Acquire::http::Timeout=30 \
    -o Acquire::https::Timeout=30 update
fi
