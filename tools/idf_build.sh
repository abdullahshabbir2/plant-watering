#!/usr/bin/env bash
# Build the firmware inside the official ESP-IDF container (same image as CI).
#   tools/idf_build.sh            -> build
#   tools/idf_build.sh size       -> build and print the size summary
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
IDF_IMAGE="${IDF_IMAGE:-espressif/idf:v5.3.2}"
docker run --rm -v "$ROOT":/project -w /project/firmware "$IDF_IMAGE" \
  bash -c "idf.py -B /project/build/firmware build ${1:+&& idf.py -B /project/build/firmware $1}"
