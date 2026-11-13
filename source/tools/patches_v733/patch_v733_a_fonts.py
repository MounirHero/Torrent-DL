# v7.33: font con i caratteri europei (accenti veri)
# I font erano generati solo con ASCII + pochi simboli (bake-fonts.sh non passava "european"):
# per questo l'app scriveva "Velocita'" e un carattere mancante diventava "?".
#  - bake-fonts.sh: colonne opzionali "atlas" e "glifi" per ogni font
#  - Inter regular/semibold, Montserrat, Bebas, DejaVu Mono: set europeo (Latin-1, Latin
#    Extended-A, greco, cirillico), atlas largo 2048 (con 472 glifi il 1024 non basta)
#  - Press Start 2P e Patrick Hand invariati (font decorativi)
import io, os, subprocess
ROOT = os.environ.get('PSPLAY_ROOT', '/mnt/agents/work/bbr/ps5-homebrew-ui')
def load(rel): return io.open(os.path.join(ROOT, rel), encoding='utf-8').read()
def save(rel, s): io.open(os.path.join(ROOT, rel), 'w', encoding='utf-8').write(s)
def rep(s, old, new, n=1):
    assert s.count(old) == n, (old[:80], s.count(old))
    return s.replace(old, new)

b = load('tools/bake-fonts.sh')
b = rep(b, '''while read -r source output size range; do
    [[ -n $source ]] || continue
    "$root/build/host/bake_font" "$root/third_party/fonts/$source" \\
        "$root/assets/fonts/$output.huifont" "$size" "$range" 1024
done <<'FONTS'
Inter-Regular.ttf inter-regular 56 8
Inter-SemiBold.ttf inter-semibold 56 8
Montserrat-Medium.ttf montserrat-medium 56 8
DejaVuSansMono.ttf dejavu-sans-mono 52 8
PressStart2P-Regular.ttf press-start-2p 32 4
PatrickHand-Regular.ttf patrick-hand 56 8
BebasNeue-Regular.ttf bebas 56 8
FONTS''', '''# v7.33 (PS Play): colonne opzionali atlas (predefinito 1024) e glifi (basic|european)
while read -r source output size range atlas glyphs; do
    [[ -n $source ]] || continue
    "$root/build/host/bake_font" "$root/third_party/fonts/$source" \\
        "$root/assets/fonts/$output.huifont" "$size" "$range" "${atlas:-1024}" "${glyphs:-basic}"
done <<'FONTS'
Inter-Regular.ttf inter-regular 56 8 2048 european
Inter-SemiBold.ttf inter-semibold 56 8 2048 european
Montserrat-Medium.ttf montserrat-medium 56 8 2048 european
DejaVuSansMono.ttf dejavu-sans-mono 52 8 2048 european
PressStart2P-Regular.ttf press-start-2p 32 4
PatrickHand-Regular.ttf patrick-hand 56 8
BebasNeue-Regular.ttf bebas 56 8 2048 european
FONTS''')
save('tools/bake-fonts.sh', b)

# generazione (stesso generatore del kit, compilato per il PC)
baker = '/tmp/pp_bake_font'
subprocess.check_call(['g++', '-std=c++20', '-O2', '-w', os.path.join(ROOT, 'tools/font-baker/bake_font.cpp'), '-o', baker])
for src, out, size, rng in [('Inter-Regular.ttf', 'inter-regular', '56', '8'),
                            ('Inter-SemiBold.ttf', 'inter-semibold', '56', '8'),
                            ('Montserrat-Medium.ttf', 'montserrat-medium', '56', '8'),
                            ('DejaVuSansMono.ttf', 'dejavu-sans-mono', '52', '8'),
                            ('BebasNeue-Regular.ttf', 'bebas', '56', '8')]:
    r = subprocess.run([baker, os.path.join(ROOT, 'third_party/fonts', src),
                        os.path.join(ROOT, 'assets/fonts', out + '.huifont'), size, rng, '2048', 'european'],
                       capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    print('  ' + [l for l in r.stdout.splitlines() + r.stderr.splitlines() if 'glyphs' in l][-1])
print('patch_v733_a_fonts: ok')
