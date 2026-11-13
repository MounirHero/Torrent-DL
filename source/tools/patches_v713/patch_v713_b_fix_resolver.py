# v7.13: correzione di pp_resolver.c (bug presente anche nell'ELF).
# Il file definisce _POSIX_C_SOURCE, che su FreeBSD/prospero nasconde strcasestr (__BSD_VISIBLE).
# Il compilatore dell'ELF la accettava come dichiarazione implicita "int strcasestr()":
# su 64 bit il puntatore restituito veniva TRONCATO a 32 bit -> crash al primo uso.
# Clang 18 rifiuta la dichiarazione implicita: si aggiunge il prototipo corretto.
import io, os
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
p = os.path.join(ROOT, 'src/ppcore/pp_resolver.c')
s = io.open(p, encoding='utf-8').read()
old = '#include <string.h>\n'
assert s.count(old) == 1
s = s.replace(old, old + '/* v7.13: nascosta da _POSIX_C_SOURCE su FreeBSD; senza prototipo il puntatore si troncava */\n'
                        'char *strcasestr(const char *, const char *);\n', 1)
io.open(p, 'w', encoding='utf-8').write(s)
print('patch_v713_b_fix_resolver: ok')
