#!/usr/bin/env bash
# Builds zero-link.tmod with the TRACK3R-OS SDK tools.
#
#   ZL_SDK_TREE  a TRACK3R-OS checkout that has module/sdk/o3module.h (ABI 1.15) and tools/o3m_*.py.
#                Developed against branch feat/OS-APPMIDI-C1, commit c9c80b11 (unmerged when this was
#                written: the branch and its tag may move, so pin the commit you build against).
#   ZL_CXX       arm-none-eabi-g++ (the track3r-os 15.3.rel1 toolchain was used), default: from PATH.
#
# Output: build/zero_link.tmod (and the generated header next to it).
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
sdk="${ZL_SDK_TREE:?set ZL_SDK_TREE to a TRACK3R-OS checkout (see header comment)}"
cxx="${ZL_CXX:-arm-none-eabi-g++}"
out="$here/build"
mkdir -p "$out"

python3 "$sdk/tools/o3m_gen.py" gen "$here/module.json" --out "$out/zero_link_gen.h"
python3 "$sdk/tools/o3m_pack.py" build --cxx "$cxx" \
    --src "$here/zero_link.cpp" --out "$out/zero_link.tmod" --elf "$out/zero_link.elf" \
    -I "$sdk/module/sdk" -I "$out" -I "$here" --caps midi_out,project_blob --version "${ZL_VERSION:-0.1.0}"
python3 "$sdk/tools/o3m_gen.py" verify "$here/module.json" "$out/zero_link.tmod"
python3 "$sdk/tools/o3m_pack.py" info "$out/zero_link.tmod"
echo "built $out/zero_link.tmod"
