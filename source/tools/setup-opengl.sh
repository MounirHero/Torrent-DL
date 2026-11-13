#!/usr/bin/env bash
# Collega l'OpenGL SDK PS5 in .deps/ps5-opengl/current.
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
sdk=${1:?uso: setup-opengl.sh /percorso/ps5-opengl-sdk}
mkdir -p "$root/.deps/ps5-opengl"
ln -sfn "$sdk" "$root/.deps/ps5-opengl/current"
echo "opengl sdk -> $sdk"
