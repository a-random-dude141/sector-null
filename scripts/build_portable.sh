#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
IMAGE_NAME="${SECTOR_NULL_BUILDER_IMAGE:-sector-null-portable-builder:alma8}"
OUT_DIR="${ROOT_DIR}/dist"
OUT_CLIENT_BIN="${OUT_DIR}/sector-null-linux-x86_64"
OUT_SERVER_BIN="${OUT_DIR}/sector-null-server-linux-x86_64"

if command -v podman >/dev/null 2>&1; then
    CONTAINER_ENGINE="podman"
elif command -v docker >/dev/null 2>&1; then
    CONTAINER_ENGINE="docker"
else
    echo "Error: neither podman nor docker is installed." >&2
    exit 1
fi

verify_portable_binary() {
    local bin_path="$1"
    local label="$2"
    local reject_media_symbols="${3:-false}"

    echo ""
    echo "=== Verifying ${label}: ${bin_path} ==="
    ls -lh "${bin_path}"

    echo "--- Dynamic libraries (ldd) ---"
    local ldd_out
    ldd_out="$(ldd "${bin_path}")"
    echo "${ldd_out}"

    # Reject any non-core dynamic library (only linux-vdso, libc, libm, libpthread, libdl, librt, ld-linux allowed).
    local unexpected_libs
    unexpected_libs="$(echo "${ldd_out}" | awk '{print $1}' | grep -vE '^(linux-vdso\.so\.1|libc\.so\.6|libm\.so\.6|libpthread\.so\.0|libdl\.so\.2|librt\.so\.1|/lib64/ld-linux-x86-64\.so\.2)$' || true)"
    if [ -n "${unexpected_libs}" ]; then
        echo "ERROR (${label}): Unexpected dynamic library dependencies detected:" >&2
        echo "${unexpected_libs}" >&2
        exit 1
    fi

    if [ "${reject_media_symbols}" = "true" ]; then
        local leaked_media
        leaked_media="$(echo "${ldd_out}" | grep -iE '(sdl|openal|libgl|wayland|x11|vulkan|pulse|pipewire|asound)' || true)"
        if [ -n "${leaked_media}" ]; then
            echo "ERROR (${label}): Headless server linked forbidden media/display libraries:" >&2
            echo "${leaked_media}" >&2
            exit 1
        fi
    fi

    echo "--- Required symbol versions (readelf --version-info) ---"
    local versions
    versions="$(readelf --version-info "${bin_path}" | grep -oE '(GLIBC|GLIBCXX|CXXABI)_[0-9.]+' | sort -Vu || true)"
    echo "${versions}"

    if echo "${versions}" | grep -qE '^(GLIBCXX|CXXABI)_'; then
        echo "ERROR (${label}): Dynamic libstdc++/CXXABI dependency leaked into portable binary!" >&2
        exit 1
    fi

    local max_glibc
    max_glibc="$(echo "${versions}" | grep '^GLIBC_' | tail -n 1 || true)"
    if [ -n "${max_glibc}" ]; then
        local ver_num="${max_glibc#GLIBC_}"
        local highest
        highest="$(printf '%s\n2.28\n' "${ver_num}" | sort -V | tail -n 1)"
        if [ "${highest}" != "2.28" ]; then
            echo "ERROR (${label}): Binary requires ${max_glibc} which exceeds GLIBC_2.28 target!" >&2
            exit 1
        fi
    fi

    echo "OK (${label}): max glibc=${max_glibc:-none}"
}

echo "==> [1/3] Building/updating portable builder image (${IMAGE_NAME}) via ${CONTAINER_ENGINE}..."
"${CONTAINER_ENGINE}" build \
    -f "${ROOT_DIR}/packaging/Containerfile.portable" \
    -t "${IMAGE_NAME}" \
    "${ROOT_DIR}/packaging"

echo "==> [2/3] Compiling universal client + headless server binaries inside AlmaLinux 8 (glibc 2.28)..."
mkdir -p "${OUT_DIR}"
"${CONTAINER_ENGINE}" run --rm \
    -v "${ROOT_DIR}:/src:Z" \
    -w /src \
    "${IMAGE_NAME}" \
    bash -lc 'source /opt/rh/gcc-toolset-12/enable && rm -rf build/portable && make PORTABLE_STATIC=1 PORTABLE_PREFIX=/opt/portable -j"$(nproc)"'

cp "${ROOT_DIR}/build/portable/sector-null-linux-x86_64" "${OUT_CLIENT_BIN}"
cp "${ROOT_DIR}/build/portable/sector-null-server-linux-x86_64" "${OUT_SERVER_BIN}"
chmod +x "${OUT_CLIENT_BIN}" "${OUT_SERVER_BIN}"

echo "==> [3/3] Verifying binary portability (ldd + GLIBC <= 2.28 symbol ceiling)..."
verify_portable_binary "${OUT_CLIENT_BIN}" "Game Client" false
verify_portable_binary "${OUT_SERVER_BIN}" "Dedicated Server" true

echo ""
echo "--- Running headless Dedicated Server smoke test ---"
"${OUT_SERVER_BIN}" --smoke-test

echo ""
echo "SUCCESS: Universal Linux x86_64 binaries ready at:"
echo "  Client: ${OUT_CLIENT_BIN}"
echo "  Server: ${OUT_SERVER_BIN}"
echo "  Compatible with Arch, Fedora, Debian 10+, Ubuntu 20.04+, Mint 20+, openSUSE, SteamOS (GLIBC <= 2.28)"
