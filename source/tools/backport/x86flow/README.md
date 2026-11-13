# x86flow port (src/ppcore/pp_x86flow.c) vs ps5bp's core/x86flow.py — capstone 5.0.9 on both sides
Setup (no network): pip install --no-index --no-build-isolation <capstone-5.0.9 sdist> (sha256 0429af29...aac9e,
the one ps5bp's uv.lock pins); tools/capstone/build.sh builds /tmp/capstone_host/libcapstone_x86.a (+ the PS5 lib).
    gcc -I src/ppcore -I third_party/prebuilt/capstone/include -o cli tools/backport/x86flow/cli.c src/ppcore/pp_x86flow.c /tmp/capstone_host/libcapstone_x86.a
    python3 ref.py IMG IMG.va decode  > py.txt ; ./cli IMG IMG.va decode > c.txt     # every field of every insn
    PYTHONHASHSEED=0 python3 ref.py IMG IMG.va flow samples.txt > py.txt ; ./cli IMG IMG.va flow samples.txt > c.txt
Results (v1.005): decode IDENTICAL on ~400k insns (366k of PS Play's own PS5 eboot code, 3 PS5 payloads); function_at,
last_write, imm_written, read_before_write IDENTICAL on every sampled point; def_chain differs only where ps5bp differs
FROM ITSELF between runs (Python set order: 29-36 lines between hash seeds) - it is used only by memsite's memfix
analysis, not by the 4.xx rules. run_ps5bp_tests.py + pytest_shim: ps5bp's own tests without pytest (71 passed).
