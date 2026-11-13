#!/usr/bin/env bash
# Genera hostbin/ con wrapper clang che puntano al toolchain Prospero locale.
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
tc=${1:?uso: setup-toolchain.sh /percorso/toolchain}
mkdir -p "$root/hostbin"
for t in clang clang++; do
cat > "$root/hostbin/$t" <<EOS
#!/bin/bash
export LD_LIBRARY_PATH="$tc/llvm-20/lib:$tc/x86_64-linux-gnu:\${LD_LIBRARY_PATH}"
exec "$tc/opt/ps5-payload-sdk/bin/$t.real" "\$@"
EOS
chmod +x "$root/hostbin/$t"
done
ln -sf clang "$root/hostbin/clang-18"
ln -sf clang++ "$root/hostbin/clang++-18"
echo "hostbin pronto -> $tc"
