#!/bin/sh
# Host-side syntax check of the kext sources against a minimal IOKit stub.
# Catches typos/undeclared identifiers without needing the macOS SDK.
#
#   sh tests/host/syntax-check.sh
set -e
cd "$(dirname "$0")/../.."
CXX=${CXX:-clang++}
echo "== syntax check (kext) =="
$CXX -std=c++17 -fsyntax-only -Wno-c99-designator \
     -Itests/host/iokit-stub -Ikext/RedrixSOFAudio \
     kext/RedrixSOFAudio/RedrixSOFAudioDevice.cpp
echo "OK"
