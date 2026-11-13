cd /home/claude/ps5-homebrew-ui
. /home/claude/toolchain/env.sh
export LD_LIBRARY_PATH=/home/claude/toolchain/compat
export
python3 tools/gen_webui_v2.py . > /tmp/b2.log 2>&1
make app PS5_OPENGL_PREFIX= APP_RUNTIME_MODULES= HOST_CXX=clang++ USE_CCACHE=0 BUILD_JOBS=2 >> /tmp/b2.log 2>&1
echo "BUILD_RC=$?" >> /tmp/b2.log
