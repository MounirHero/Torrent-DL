# v7.11: correzione di pp_subtrans.c (bug presente anche nell'ELF PS Play 3.0).
# La risposta gtx e' [[["trad1","orig1",...],["trad2","orig2",...]],...]: il parser dell'ELF
#  - trattava "orig1" come un secondo pezzo di traduzione -> "Ciao, come stai?Hello, how are you?"
#  - si fermava al primo segmento -> le battute di due frasi perdevano la seconda.
# Ora si prende la PRIMA stringa di OGNI segmento. Il resto del modulo resta invariato.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
p = os.path.join(ROOT, 'src/ppcore/pp_subtrans.c')
s = io.open(p, encoding='utf-8').read()
old_head = '''    const char *p = strstr(js, "[[[\\"");
    if (!p) return 0;
    p += 3;   /* sul primo '"' */
    for (;;) {
        if (*p != '"') break;
        p++;'''
new_head = '''    const char *p = strstr(js, "[[[\\"");
    if (!p) return 0;
    p += 2;   /* v7.11: sul '[' del primo segmento */
    while (*p == '[') {
        p++;
        if (*p != '"') break;
        p++;'''
old_tail = '''        if (*p != '"') break;
        p++;
        /* fine segmento: altro segmento? pattern ,"  a seguire dentro il blocco */
        if (p[0] == ',' && p[1] == '"') { p += 1; continue; }
        break;
    }'''
new_tail = '''        if (*p != '"') break;
        p++;
        /* v7.11: salta il resto del segmento ("originale", null, ...) fino alla sua ']' */
        int depth = 0, inq = 0;
        while (*p) {
            if (inq) {
                if (*p == '\\\\' && p[1]) { p += 2; continue; }
                if (*p == '"') inq = 0;
                p++;
                continue;
            }
            if (*p == '"') { inq = 1; p++; continue; }
            if (*p == '[') depth++;
            else if (*p == ']') { if (depth == 0) { p++; break; } depth--; }
            p++;
        }
        if (*p == ',') p++; /* prossimo segmento "[..." oppure fine del blocco "]" */
    }'''
for old, new in [(old_head, new_head), (old_tail, new_tail)]:
    assert s.count(old) == 1, old[:50]
    s = s.replace(old, new)
io.open(p, 'w', encoding='utf-8').write(s)
print('patch_v711_c_fix_subtrans: ok')
