#!/usr/bin/env bash
set -euo pipefail

# Verifies or installs stock, unaltered external tools pinned in tools-manifest.json.
# All downloads stay inside the gitignored toolchains/ directory.

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
MANIFEST="${REPO_ROOT}/tools-manifest.json"
VERIFY_ONLY=0
INSTALL_DIR=""
TOOLS="all"

while [[ $# -gt 0 ]]; do
  case "$1" in
    --verify-only)
      VERIFY_ONLY=1
      shift
      ;;
    --install-dir)
      INSTALL_DIR="$2"
      shift 2
      ;;
    --tools)
      TOOLS="$2"
      shift 2
      ;;
    -h|--help)
      cat <<EOF
Usage: $(basename "$0") [--verify-only] [--install-dir <path>] [--tools all|qt6|calculix|oidn|cadmpeg|kicad|kicad-libraries|openfoam|speech|rp2040js|esp32sim|renode|appimage|android-openssl]
"all" leaves out renode, which only the simulation of ARM and RISC-V chips needs, and appimage, which only
scripts/make_installer.py needs.
esp32sim includes the start programs of the ESP32 chips. Building with it needs Rust.
EOF
      exit 0
      ;;
    *)
      echo "Unknown option: $1" >&2
      exit 2
      ;;
  esac
done

if [[ ! -f "${MANIFEST}" ]]; then
  echo "ERROR: Manifest not found: ${MANIFEST}" >&2
  exit 1
fi

if [[ -z "${INSTALL_DIR}" ]]; then
  INSTALL_DIR="${REPO_ROOT}/$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["installDir"])' "${MANIFEST}")"
fi
DOWNLOADS_DIR="${INSTALL_DIR}/_downloads"

has_tool() {
  local name="$1"
  [[ "${TOOLS}" == "all" || ",${TOOLS}," == *",${name},"* ]]
}

verify_checksum() {
  local file="$1"
  local algo="$2"
  local expected="$3"
  local actual=""
  case "${algo}" in
    sha256) actual="$(sha256sum "${file}" | awk '{print tolower($1)}')" ;;
    *) echo "ERROR: Unsupported checksum algorithm: ${algo}" >&2; exit 1 ;;
  esac
  if [[ "${actual}" != "${expected,,}" ]]; then
    echo "ERROR: Checksum mismatch for ${file} (${algo}): expected ${expected}, got ${actual}" >&2
    exit 1
  fi
  echo "  [OK] Verified ${algo} checksum for $(basename "${file}")"
}

json_get() {
  python3 -c '
import json, sys
data = json.load(open(sys.argv[1]))
for key in sys.argv[2].split("."):
    data = data[key]
if isinstance(data, list):
    print(" ".join(str(x) for x in data))
else:
    print(data)
' "${MANIFEST}" "$1"
}

FAILURES=0
echo "SPARK3D External Tool Setup (Linux x64)"
echo "  Manifest   : ${MANIFEST}"
echo "  InstallDir : ${INSTALL_DIR}"
echo "  VerifyOnly : ${VERIFY_ONLY}"
echo ""

# --- Qt 6 ---
if has_tool "qt6"; then
  QT_VER="$(json_get 'tools.qt6.version')"
  QT_ARCH="$(json_get 'tools.qt6.platforms.linux-x64.aqtArch')"
  QT_HOST="$(json_get 'tools.qt6.platforms.linux-x64.aqtHost')"
  QT_TARGET="$(json_get 'tools.qt6.platforms.linux-x64.aqtTarget')"
  QT_MODS="$(json_get 'tools.qt6.platforms.linux-x64.aqtModules')"
  QT_SUBDIR="$(json_get 'tools.qt6.platforms.linux-x64.expectedSubdir')"
  QT_VERIFY="$(json_get 'tools.qt6.platforms.linux-x64.verifyFile')"
  AQT_VER="$(json_get 'tools.qt6.installer.version')"

  echo "==> Qt ${QT_VER} (Widgets, Quick, Multimedia, WebSockets, Svg, Pdf)"
  if [[ -x "${INSTALL_DIR}/${QT_SUBDIR}/${QT_VERIFY}" || -n "${Qt6_DIR:-}" ]]; then
    echo "  [OK] Found Qt 6 installation (${Qt6_DIR:-${INSTALL_DIR}/${QT_SUBDIR}})"
  elif [[ "${VERIFY_ONLY}" -eq 1 ]]; then
    echo "  [MISSING] Qt ${QT_VER} not found at ${INSTALL_DIR}/${QT_SUBDIR} (or Qt6_DIR)"
    FAILURES=$((FAILURES + 1))
  else
    if ! command -v aqt >/dev/null 2>&1; then
      echo "  [INFO] aqtinstall (${AQT_VER}) not found. Install with: pip install aqtinstall==${AQT_VER}"
      FAILURES=$((FAILURES + 1))
    else
      mkdir -p "${INSTALL_DIR}/qt"
      # shellcheck disable=SC2086
      aqt install-qt "${QT_HOST}" "${QT_TARGET}" "${QT_VER}" "${QT_ARCH}" \
        --outputdir "${INSTALL_DIR}/qt" --modules ${QT_MODS}
      echo "  [OK] Installed Qt ${QT_VER} into ${INSTALL_DIR}/qt"
    fi
  fi
fi

# --- CalculiX (ccx) ---
if has_tool "calculix"; then
  CCX_VER="$(json_get 'tools.calculix.version')"
  CCX_URL="$(json_get 'tools.calculix.platforms.linux-x64.url')"
  CCX_ARCH="$(json_get 'tools.calculix.platforms.linux-x64.archiveName')"
  CCX_ALGO="$(json_get 'tools.calculix.platforms.linux-x64.checksum.algorithm')"
  CCX_SUM="$(json_get 'tools.calculix.platforms.linux-x64.checksum.value')"
  CCX_DIR="${INSTALL_DIR}/$(json_get 'tools.calculix.platforms.linux-x64.expectedSubdir')"
  CCX_FILE="${CCX_DIR}/${CCX_ARCH%.zip}/bin/ccx"
  echo "==> CalculiX ${CCX_VER} (ccx)"
  if [[ -x "${CCX_FILE}" ]]; then
    echo "  [OK] Found ${CCX_FILE}"
  elif [[ "${VERIFY_ONLY}" -eq 1 ]]; then
    echo "  [MISSING] CalculiX not found at ${CCX_FILE}"
    FAILURES=$((FAILURES + 1))
  else
    mkdir -p "${DOWNLOADS_DIR}" "${CCX_DIR}"
    if [[ ! -f "${DOWNLOADS_DIR}/${CCX_ARCH}" ]]; then
      echo "  [DOWNLOAD] ${CCX_URL}"
      curl -fSL --retry 3 -o "${DOWNLOADS_DIR}/${CCX_ARCH}.part" "${CCX_URL}"
      mv "${DOWNLOADS_DIR}/${CCX_ARCH}.part" "${DOWNLOADS_DIR}/${CCX_ARCH}"
    fi
    verify_checksum "${DOWNLOADS_DIR}/${CCX_ARCH}" "${CCX_ALGO}" "${CCX_SUM}"
    python3 -m zipfile -e "${DOWNLOADS_DIR}/${CCX_ARCH}" "${CCX_DIR}"
    chmod +x "${CCX_FILE}" # Python leaves that out.
    echo "  [OK] CalculiX ${CCX_VER} ready in ${CCX_DIR}"
  fi
fi

# --- Open Image Denoise ---
if has_tool "oidn"; then
  OIDN_VER="$(json_get 'tools.oidn.version')"
  OIDN_URL="$(json_get 'tools.oidn.platforms.linux-x64.url')"
  OIDN_ARCH="$(json_get 'tools.oidn.platforms.linux-x64.archiveName')"
  OIDN_ALGO="$(json_get 'tools.oidn.platforms.linux-x64.checksum.algorithm')"
  OIDN_SUM="$(json_get 'tools.oidn.platforms.linux-x64.checksum.value')"
  OIDN_DIR="${INSTALL_DIR}/$(json_get 'tools.oidn.platforms.linux-x64.expectedSubdir')"
  OIDN_VERIFY="$(json_get 'tools.oidn.platforms.linux-x64.verifyFile')"
  echo "==> Open Image Denoise ${OIDN_VER}"
  if [[ -e "${OIDN_DIR}/${OIDN_VERIFY}" ]]; then
    echo "  [OK] Found ${OIDN_DIR}/${OIDN_VERIFY}"
  elif [[ "${VERIFY_ONLY}" -eq 1 ]]; then
    echo "  [MISSING] Open Image Denoise ${OIDN_VER} not found in ${OIDN_DIR}"
    FAILURES=$((FAILURES + 1))
  else
    mkdir -p "${DOWNLOADS_DIR}" "${OIDN_DIR}"
    if [[ ! -f "${DOWNLOADS_DIR}/${OIDN_ARCH}" ]]; then
      echo "  [DOWNLOAD] ${OIDN_URL}"
      curl -fSL --retry 3 -o "${DOWNLOADS_DIR}/${OIDN_ARCH}.part" "${OIDN_URL}"
      mv "${DOWNLOADS_DIR}/${OIDN_ARCH}.part" "${DOWNLOADS_DIR}/${OIDN_ARCH}"
    fi
    verify_checksum "${DOWNLOADS_DIR}/${OIDN_ARCH}" "${OIDN_ALGO}" "${OIDN_SUM}"
    tar -xzf "${DOWNLOADS_DIR}/${OIDN_ARCH}" -C "${OIDN_DIR}"
    [[ -e "${OIDN_DIR}/${OIDN_VERIFY}" ]] || { echo "ERROR: The archive has no ${OIDN_VERIFY}" >&2; exit 1; }
    echo "  [OK] Open Image Denoise ${OIDN_VER} ready in ${OIDN_DIR}"
  fi
fi

# --- cadmpeg ---
if has_tool "cadmpeg"; then
  CMP_VER="$(json_get 'tools.cadmpeg.version')"
  CMP_URL="$(json_get 'tools.cadmpeg.platforms.linux-x64.url')"
  CMP_ARCH="$(json_get 'tools.cadmpeg.platforms.linux-x64.archiveName')"
  CMP_ALGO="$(json_get 'tools.cadmpeg.platforms.linux-x64.checksum.algorithm')"
  CMP_SUM="$(json_get 'tools.cadmpeg.platforms.linux-x64.checksum.value')"
  CMP_DIR="${INSTALL_DIR}/$(json_get 'tools.cadmpeg.platforms.linux-x64.expectedSubdir')"
  CMP_VERIFY="$(json_get 'tools.cadmpeg.platforms.linux-x64.verifyFile')"
  echo "==> cadmpeg ${CMP_VER}"
  if [[ -e "${CMP_DIR}/${CMP_VERIFY}" ]]; then
    echo "  [OK] Found ${CMP_DIR}/${CMP_VERIFY}"
  elif [[ "${VERIFY_ONLY}" -eq 1 ]]; then
    echo "  [MISSING] cadmpeg ${CMP_VER} not found in ${CMP_DIR}"
    FAILURES=$((FAILURES + 1))
  else
    mkdir -p "${DOWNLOADS_DIR}" "${CMP_DIR}"
    if [[ ! -f "${DOWNLOADS_DIR}/${CMP_ARCH}" ]]; then
      echo "  [DOWNLOAD] ${CMP_URL}"
      curl -fSL --retry 3 -o "${DOWNLOADS_DIR}/${CMP_ARCH}.part" "${CMP_URL}"
      mv "${DOWNLOADS_DIR}/${CMP_ARCH}.part" "${DOWNLOADS_DIR}/${CMP_ARCH}"
    fi
    verify_checksum "${DOWNLOADS_DIR}/${CMP_ARCH}" "${CMP_ALGO}" "${CMP_SUM}"
    tar -xJf "${DOWNLOADS_DIR}/${CMP_ARCH}" -C "${CMP_DIR}"
    [[ -e "${CMP_DIR}/${CMP_VERIFY}" ]] || { echo "ERROR: The archive has no ${CMP_VERIFY}" >&2; exit 1; }
    echo "  [OK] cadmpeg ${CMP_VER} ready in ${CMP_DIR}"
  fi
fi

# --- KiCad ---
if has_tool "kicad"; then
  KI_VER="$(json_get 'tools.kicad.version')"
  KI_ARCH="$(json_get 'tools.kicad.platforms.linux-x64.archiveName')"
  KI_DIR="${INSTALL_DIR}/$(json_get 'tools.kicad.platforms.linux-x64.expectedSubdir')"
  KI_FILE="${KI_DIR}/$(json_get 'tools.kicad.platforms.linux-x64.verifyFile')"
  echo "==> KiCad ${KI_VER}"
  if [[ -x "${KI_FILE}" ]]; then
    echo "  [OK] Found ${KI_FILE}"
  elif [[ "${VERIFY_ONLY}" -eq 1 ]]; then
    echo "  [MISSING] KiCad ${KI_VER} not found in ${KI_DIR}"
    FAILURES=$((FAILURES + 1))
  else
    mkdir -p "${DOWNLOADS_DIR}" "${KI_DIR}"
    if [[ ! -f "${DOWNLOADS_DIR}/${KI_ARCH}" ]]; then
      KI_URL="$(json_get 'tools.kicad.platforms.linux-x64.url')"
      echo "  [DOWNLOAD] ${KI_URL}"
      curl -fSL --retry 3 -o "${DOWNLOADS_DIR}/${KI_ARCH}.part" "${KI_URL}"
      mv "${DOWNLOADS_DIR}/${KI_ARCH}.part" "${DOWNLOADS_DIR}/${KI_ARCH}"
    fi
    verify_checksum "${DOWNLOADS_DIR}/${KI_ARCH}" "$(json_get 'tools.kicad.platforms.linux-x64.checksum.algorithm')" \
      "$(json_get 'tools.kicad.platforms.linux-x64.checksum.value')"
    tar -xf "${DOWNLOADS_DIR}/${KI_ARCH}" -C "${KI_DIR}"
    chmod 755 "${KI_FILE}"
    echo "  [OK] KiCad ${KI_VER} ready in ${KI_DIR}"
  fi
fi

# --- Libraries for KiCad ---
if has_tool "kicad-libraries"; then
  echo "==> Libraries of other makers for KiCad"
  if [[ "${VERIFY_ONLY}" -eq 1 ]]; then
    python3 "${REPO_ROOT}/scripts/setup_kicad_libraries.py" "${INSTALL_DIR}" --verify-only || FAILURES=$((FAILURES + 1))
  else
    python3 "${REPO_ROOT}/scripts/setup_kicad_libraries.py" "${INSTALL_DIR}"
  fi
fi

# --- OpenFOAM ---
if has_tool "openfoam"; then
  OF_VER="$(json_get 'tools.openfoam.version')"
  OF_URL="$(json_get 'tools.openfoam.platforms.linux-x64.url')"
  OF_ARCH="$(json_get 'tools.openfoam.platforms.linux-x64.archiveName')"
  OF_ALGO="$(json_get 'tools.openfoam.platforms.linux-x64.checksum.algorithm')"
  OF_SUM="$(json_get 'tools.openfoam.platforms.linux-x64.checksum.value')"
  OF_SUBDIR="$(json_get 'tools.openfoam.platforms.linux-x64.expectedSubdir')"
  echo "==> OpenFOAM ${OF_VER} (out-of-process)"
  if command -v simpleFoam >/dev/null 2>&1 || [[ -x "${INSTALL_DIR}/${OF_SUBDIR}/simpleFoam" ]]; then
    echo "  [OK] Found OpenFOAM ($(command -v simpleFoam || echo "${INSTALL_DIR}/${OF_SUBDIR}/simpleFoam"))"
  elif [[ "${VERIFY_ONLY}" -eq 1 ]]; then
    echo "  [MISSING] OpenFOAM ${OF_VER} not found on PATH or in ${INSTALL_DIR}/${OF_SUBDIR}"
    FAILURES=$((FAILURES + 1))
  else
    mkdir -p "${DOWNLOADS_DIR}"
    if [[ ! -f "${DOWNLOADS_DIR}/${OF_ARCH}" ]]; then
      echo "  [DOWNLOAD] ${OF_URL}"
      curl -fSL --retry 3 -o "${DOWNLOADS_DIR}/${OF_ARCH}" "${OF_URL}"
    fi
    verify_checksum "${DOWNLOADS_DIR}/${OF_ARCH}" "${OF_ALGO}" "${OF_SUM}"
    echo "  [INFO] Extract or install stock OpenFOAM ${OF_VER} package from https://dl.openfoam.com/"
  fi
fi

# --- Speech model (voice control) ---
if has_tool "speech"; then
  SPEECH_DIR="${INSTALL_DIR}/$(json_get 'tools.speech.platforms.any.expectedSubdir')"
  SPEECH_FILE="${SPEECH_DIR}/$(json_get 'tools.speech.platforms.any.verifyFile')"
  echo "==> Speech model $(json_get 'tools.speech.version')"
  if [[ -f "${SPEECH_FILE}" ]]; then
    echo "  [OK] Found ${SPEECH_FILE}"
  elif [[ "${VERIFY_ONLY}" -eq 1 ]]; then
    echo "  [MISSING] Speech model not found at ${SPEECH_FILE}"
    FAILURES=$((FAILURES + 1))
  else
    mkdir -p "${SPEECH_DIR}"
    SPEECH_URL="$(json_get 'tools.speech.platforms.any.url')"
    echo "  [DOWNLOAD] ${SPEECH_URL}"
    curl -fSL --retry 3 -o "${SPEECH_FILE}.part" "${SPEECH_URL}"
    verify_checksum "${SPEECH_FILE}.part" "$(json_get 'tools.speech.platforms.any.checksum.algorithm')" \
      "$(json_get 'tools.speech.platforms.any.checksum.value')"
    mv "${SPEECH_FILE}.part" "${SPEECH_FILE}"
  fi
fi

# --- What simulates the chips of a Raspberry Pi Pico and of ESP32 boards ---
install_archive() {
  local name="$1" dir file arch url
  dir="${INSTALL_DIR}/$(json_get "tools.${name}.platforms.any.expectedSubdir")"
  file="$(json_get "tools.${name}.platforms.any.verifyFile")"
  arch="$(json_get "tools.${name}.platforms.any.archiveName")"
  url="$(json_get "tools.${name}.platforms.any.url")"
  echo "==> ${name} $(json_get "tools.${name}.version")"
  if [[ -f "${dir}/${file}" ]]; then
    echo "  [OK] Found ${dir}/${file}"
  elif [[ "${VERIFY_ONLY}" -eq 1 ]]; then
    echo "  [MISSING] ${name} not found in ${dir}"
    FAILURES=$((FAILURES + 1))
  else
    mkdir -p "${DOWNLOADS_DIR}" "${dir}"
    if [[ ! -f "${DOWNLOADS_DIR}/${arch}" ]]; then
      echo "  [DOWNLOAD] ${url}"
      curl -fSL --retry 3 -o "${DOWNLOADS_DIR}/${arch}" "${url}"
    fi
    verify_checksum "${DOWNLOADS_DIR}/${arch}" "$(json_get "tools.${name}.platforms.any.checksum.algorithm")" \
      "$(json_get "tools.${name}.platforms.any.checksum.value")"
    tar -xzf "${DOWNLOADS_DIR}/${arch}" -C "${dir}"
    [[ -f "${dir}/${file}" ]] || { echo "ERROR: ${name} has no ${file}" >&2; exit 1; }
    echo "  [OK] ${name} ready in ${dir}"
  fi
}
if has_tool "rp2040js"; then
  install_archive "rp2040js"
fi
# Only for building the Android app, so "all" leaves it out.
if [[ ",${TOOLS}," == *",android-openssl,"* ]]; then
  install_archive "android-openssl"
fi
if has_tool "esp32sim"; then
  install_archive "esp32sim"
  install_archive "esp-rom-elfs"
fi

# --- Renode ---
if [[ ",${TOOLS}," == *",renode,"* ]]; then
  RN_VER="$(json_get 'tools.renode.version')"
  RN_URL="$(json_get 'tools.renode.platforms.linux-x64.url')"
  RN_ARCH="$(json_get 'tools.renode.platforms.linux-x64.archiveName')"
  RN_ALGO="$(json_get 'tools.renode.platforms.linux-x64.checksum.algorithm')"
  RN_SUM="$(json_get 'tools.renode.platforms.linux-x64.checksum.value')"
  RN_DIR="${INSTALL_DIR}/$(json_get 'tools.renode.platforms.linux-x64.expectedSubdir')"
  RN_FILE="$(json_get 'tools.renode.platforms.linux-x64.verifyFile')"
  echo "==> Renode ${RN_VER} (out-of-process)"
  if [[ -x "${RN_DIR}/${RN_FILE}" ]]; then
    echo "  [OK] Found ${RN_DIR}/${RN_FILE}"
  elif [[ "${VERIFY_ONLY}" -eq 1 ]]; then
    echo "  [MISSING] Renode ${RN_VER} not found in ${RN_DIR}"
    FAILURES=$((FAILURES + 1))
  else
    mkdir -p "${DOWNLOADS_DIR}" "${RN_DIR}"
    if [[ ! -f "${DOWNLOADS_DIR}/${RN_ARCH}" ]]; then
      echo "  [DOWNLOAD] ${RN_URL}"
      curl -fSL --retry 3 -o "${DOWNLOADS_DIR}/${RN_ARCH}" "${RN_URL}"
    fi
    verify_checksum "${DOWNLOADS_DIR}/${RN_ARCH}" "${RN_ALGO}" "${RN_SUM}"
    tar -xzf "${DOWNLOADS_DIR}/${RN_ARCH}" -C "${RN_DIR}"
    [[ -x "${RN_DIR}/${RN_FILE}" ]] || { echo "ERROR: Renode has no ${RN_FILE}" >&2; exit 1; }
    echo "  [OK] Renode ${RN_VER} ready in ${RN_DIR}"
  fi
fi

# --- The start program of an AppImage ---
if [[ ",${TOOLS}," == *",appimage,"* ]]; then
  AI_DIR="${INSTALL_DIR}/$(json_get 'tools.appimage.platforms.linux-x64.expectedSubdir')"
  AI_FILE="${AI_DIR}/$(json_get 'tools.appimage.platforms.linux-x64.verifyFile')"
  echo "==> Start program of an AppImage $(json_get 'tools.appimage.version')"
  if [[ -f "${AI_FILE}" ]]; then
    echo "  [OK] Found ${AI_FILE}"
  elif [[ "${VERIFY_ONLY}" -eq 1 ]]; then
    echo "  [MISSING] It is not in ${AI_DIR}"
    FAILURES=$((FAILURES + 1))
  else
    mkdir -p "${AI_DIR}"
    curl -fSL --retry 3 -o "${AI_FILE}.part" "$(json_get 'tools.appimage.platforms.linux-x64.url')"
    verify_checksum "${AI_FILE}.part" "$(json_get 'tools.appimage.platforms.linux-x64.checksum.algorithm')" \
      "$(json_get 'tools.appimage.platforms.linux-x64.checksum.value')"
    mv "${AI_FILE}.part" "${AI_FILE}"
  fi
  # The small libraries that go into every AppImage, as packages of Ubuntu
  while read -r AI_URL AI_SUM; do
    AI_LIBRARY="${AI_DIR}/libraries/${AI_URL##*/}"
    if [[ -f "${AI_LIBRARY}" ]]; then
      continue
    elif [[ "${VERIFY_ONLY}" -eq 1 ]]; then
      echo "  [MISSING] ${AI_LIBRARY}"
      FAILURES=$((FAILURES + 1))
    else
      mkdir -p "${AI_DIR}/libraries"
      curl -fsSL --retry 3 -o "${AI_LIBRARY}.part" "${AI_URL}"
      verify_checksum "${AI_LIBRARY}.part" sha256 "${AI_SUM}"
      mv "${AI_LIBRARY}.part" "${AI_LIBRARY}"
    fi
  done < <(python3 -c 'import json,sys
for l in json.load(open(sys.argv[1]))["tools"]["appimage"]["libraries"]: print(l["url"], l["sha256"])' "${MANIFEST}")
fi

echo ""
if [[ "${VERIFY_ONLY}" -eq 1 && "${FAILURES}" -gt 0 ]]; then
  echo "Verification completed with ${FAILURES} missing tool(s)." >&2
  exit 1
fi
if [[ "${FAILURES}" -gt 0 ]]; then
  echo "Setup finished with ${FAILURES} manual step(s) remaining."
  exit 0
fi
echo "All selected external tools verified/configured."
