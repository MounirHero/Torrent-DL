# v7.11: raccordo per il traduttore dell'ELF (pp_http_request sull'HTTP nativo, lingua di
# destinazione) e video.hpp che punta al nuovo motore (src/psplay/video_engine*.hpp)
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def rd(r): return io.open(os.path.join(ROOT, r), encoding='utf-8').read()
def wr(r, t): io.open(os.path.join(ROOT, r), 'w', encoding='utf-8').write(t)
c = rd('src/ppcore/ppcore_glue.cpp')
assert c.count('#include <cstdio>') == 1 and 'pp_http_request' not in c
c = c.replace('#include <cstdio>', '#include <atomic>\n#include <cstdio>', 1) + '\n// ---------------------------------------------------------------- v7.11\n// pp_subtrans.c (traduttore sottotitoli dell\'ELF) usa pp_http_request e legge la lingua\n// di destinazione dall\'impostazione "sub_trans" (indice: 0 = spento, 1 = it, 2 = en ...)\nextern "C"\n{\n#include "ppcore/pp_http.h"\n}\n\nnamespace\n{\nstd::atomic<int> g_sub_trans{0};\n}\n\nnamespace ppcore\n{\nvoid set_sub_trans_index(int index)\n{\n    g_sub_trans = index;\n}\n} // namespace ppcore\n\nextern "C" int pp_db_setting_get_int(const char *key, int def)\n{\n    if (key && std::strcmp(key, "sub_trans") == 0)\n        return g_sub_trans.load();\n    return def;\n}\n\nextern "C" int pp_http_request(const char *method, const char *url, const char *extra_headers,\n                               const char *body, pp_http_response *resp, char *err, size_t errsz)\n{\n    if (!resp || !url)\n        return 0;\n    std::memset(resp, 0, sizeof(*resp));\n    std::string out;\n    const bool post = method && std::strcmp(method, "POST") == 0;\n    const int st = post ? psplay::http_post(url, extra_headers ? extra_headers : "",\n                                            body ? body : "", out, 4 << 20)\n                        : psplay::http_get(url, out, 4 << 20);\n    if (st <= 0)\n    {\n        if (err && errsz)\n            std::snprintf(err, errsz, "trasporto (%d)", st);\n        return 0;\n    }\n    resp->status = st;\n    resp->body = static_cast<char *>(std::malloc(out.size() + 1));\n    if (resp->body)\n    {\n        std::memcpy(resp->body, out.data(), out.size());\n        resp->body[out.size()] = 0;\n        resp->body_len = out.size();\n    }\n    return 1;\n}\n\nextern "C" void pp_http_response_free(pp_http_response *resp)\n{\n    if (!resp)\n        return;\n    std::free(resp->body);\n    std::free(resp->headers);\n    resp->body = nullptr;\n    resp->headers = nullptr;\n    resp->body_len = 0;\n}\n'
wr('src/ppcore/ppcore_glue.cpp', c)
h = rd('src/ppcore/ppcore_glue.hpp')
for old, new in [('#include "ppcore/pp_xtream.h"', '#include "ppcore/pp_xtream.h"\n#include "ppcore/pp_subtrans.h"\n#include "ppcore/pp_clock.h"'),
                 ('bool parse_base_url(', '// v7.11: lingua di destinazione del traduttore (indice di pp_subtrans, 0 = spento)\nvoid set_sub_trans_index(int index);\nbool parse_base_url(')]:
    assert h.count(old) == 1
    h = h.replace(old, new)
wr('src/ppcore/ppcore_glue.hpp', h)
v = rd('src/psplay/video.hpp')
assert 'class VideoPlayer' in v
wr('src/psplay/video.hpp', '// PS Play Native GL - player video. Dalla v7.11 il motore e\' in video_engine.hpp\n// (sincronizzazione A/V, decodifica video su thread proprio, tracce, sottotitoli).\n// Il decoder v5-v7.10 e\' nella storia dei sorgenti (vedi CHANGELOG_v7.11).\n#pragma once\n#include "psplay/video_engine.hpp"\n')
print('patch_v711_b_glue_video: ok')
