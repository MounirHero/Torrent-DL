#!/bin/bash
# Compiles espeak-ng voice data on the PC (phonemes, intonation, Italian and English dictionaries) with a
# host build of the same sources, and keeps only what PS Play needs. Dictionaries are compiled with their
# language's voice loaded (as the espeak-ng tool does) - without it en_list reports "Bad phoneme".
# usage: build_espeak_data.sh <espeak-ng-source-dir> <output-espeak-ng-data-dir>
set -e
S=$1; OUT=$2; H=$(mktemp -d); mkdir -p "$H/obj"
printf '#define PACKAGE_VERSION "1.52"\n#define USE_ASYNC 0\n#define USE_LIBSONIC 0\n#define USE_LIBPCAUDIO 0\n#define USE_MBROLA 0\n#define USE_KLATT 1\n#define USE_SPEECHPLAYER 0\n#define HAVE_MKSTEMP 1\n' > "$H/config.h"
for f in $(ls "$S"/src/libespeak-ng/*.c | grep -vE 'mbrowrap|synth_mbrola|sPlayer|compilembrola') "$S"/src/ucd-tools/src/*.c; do
    gcc -c -O1 -w -DHAVE_CONFIG_H -I"$H" -I"$S/src/include" -I"$S/src/libespeak-ng" -I"$S/src/ucd-tools/src/include" "$f" -o "$H/obj/$(echo $f | md5sum | cut -c1-6)_$(basename $f).o"
done
cat > "$H/mkdata.c" <<'C'
#include <stdio.h>
#include <espeak-ng/espeak_ng.h>
static int ok(espeak_ng_STATUS s, espeak_ng_ERROR_CONTEXT c, const char *w){ if(s!=ENS_OK){ fprintf(stderr,"%s failed\n",w); espeak_ng_PrintStatusCodeMessage(s,stderr,c); return 0;} return 1; }
int main(int argc,char**argv){ espeak_ng_ERROR_CONTEXT c=NULL; espeak_ng_InitializePath(argv[2]);
 if(!ok(espeak_ng_CompilePhonemeDataPath(22050,argv[4],argv[2],stdout,&c),c,"phonemes")) return 1;
 if(!ok(espeak_ng_CompileIntonationPath(argv[1],argv[2],stdout,&c),c,"intonation")) return 1;
 if(!ok(espeak_ng_Initialize(&c),c,"init")) return 1;
 for(int i=5;i<argc;i++){ if(!ok(espeak_ng_SetVoiceByName(argv[i]),c,"voice")) return 1; if(!ok(espeak_ng_CompileDictionary(argv[3],argv[i],stdout,0,&c),c,argv[i])) return 1; }
 return 0; }
C
gcc -O1 -w -I"$S/src/include" "$H/mkdata.c" "$H"/obj/*.o -lm -lpthread -o "$H/mkdata"
W="$H/espeak-ng-data"; mkdir -p "$W"; cp -a "$S/espeak-ng-data/lang" "$S/espeak-ng-data/voices" "$W/"
(cd "$S/dictsource" && "$H/mkdata" "$S/espeak-ng-data" "$W" "$S/dictsource/" "$S/phsource" en it | grep -E 'error' || true)
rm -rf "$OUT"; mkdir -p "$OUT/lang/roa" "$OUT/lang/gmw"
cp "$W"/phontab "$W"/phonindex "$W"/phondata "$W"/intonations "$W"/en_dict "$W"/it_dict "$OUT/"
cp "$W/lang/roa/it" "$OUT/lang/roa/"; cp "$W/lang/gmw/en" "$OUT/lang/gmw/"
rm -rf "$H"
echo "espeak-ng-data: $(find "$OUT" -type f | wc -l) files, $(du -sk "$OUT" | cut -f1) KB"
