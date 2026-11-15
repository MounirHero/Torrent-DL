# Sourced by the scripts here: where things are.
#   H  this folder          R  the source tree          W  where the test builds, logs and pictures go (build/hosttest)
H=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
R=$(cd "$H/../../.." && pwd)
W=$R/build/hosttest
mkdir -p "$W"
export HT_WORK=$W
ctl() { python3 "$H/ctl.py" "$@"; }
