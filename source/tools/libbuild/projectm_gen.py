#!/usr/bin/env python3
# Python port of projectM's CMake shader generators (GenerateStaticShaders.cmake and
# GenerateShaderResourcesScript.cmake): same output, no CMake needed.
import os, re, sys
P = sys.argv[1]; OUT = sys.argv[2]
os.makedirs(OUT, exist_ok=True)
def shader_list(cmake_txt, start_marker):
    blk = cmake_txt[cmake_txt.find(start_marker):]
    blk = blk[:blk.find(')')]
    return re.findall(r'[A-Za-z0-9_/]+\.(?:frag|vert|glsl|inc)', blk)
def contents(base, files):
    out = ''
    for f in files:
        name, ext = os.path.splitext(os.path.basename(f))
        body = open(os.path.join(base, f), encoding='utf-8').read()
        out += 'static std::string k%s = R"(\n%s)";\n\n' % (name, body)
    return out
# 1) MilkdropStaticShaders.hpp/.cpp
md = os.path.join(P, 'src/libprojectM/MilkdropPreset')
cm = open(os.path.join(md, 'CMakeLists.txt'), encoding='utf-8').read()
files = shader_list(cm, 'set(SHADER_FILES')
decl = defs = ''
for f in files:
    name, ext = os.path.splitext(os.path.basename(f))
    acc = re.sub(r'Glsl([0-9]+)', '', name)
    decl += '    std::string Get%s();\n' % acc
    defs += ('DECLARE_SHADER_ACCESSOR_NO_HEADER(%s);\n' if ext == '.inc' else 'DECLARE_SHADER_ACCESSOR(%s);\n') % acc
for tmpl in ('MilkdropStaticShaders.hpp.in', 'MilkdropStaticShaders.cpp.in'):
    t = open(os.path.join(md, tmpl), encoding='utf-8').read()
    t = t.replace('@STATIC_SHADER_CONTENTS@', contents(md, files))
    t = t.replace('@STATIC_SHADER_ACCESSOR_DECLARATIONS@', decl).replace('@STATIC_SHADER_ACCESSOR_DEFINITIONS@', defs)
    open(os.path.join(OUT, tmpl[:-3]), 'w', encoding='utf-8').write(t)
print('MilkdropStaticShaders: %d shader' % len(files))
# 2) generate_shader_resources(...) users: SpriteShaders.hpp, BuiltInTransitionsResources.hpp
tpl = open(os.path.join(P, 'cmake/ShaderResources.hpp.in'), encoding='utf-8').read()
for sub, outname in (('UserSprites', 'SpriteShaders.hpp'), ('Renderer', 'BuiltInTransitionsResources.hpp')):
    d = os.path.join(P, 'src/libprojectM', sub)
    cm = open(os.path.join(d, 'CMakeLists.txt'), encoding='utf-8').read()
    i = cm.find('generate_shader_resources(')
    blk = cm[i:cm.find(')', i)]
    var = re.search(r'\$\{([A-Z_]*SHADER_FILES)\}', blk)          # list passed through a variable
    if var:
        j = cm.find('set(' + var.group(1))
        blk = cm[j:cm.find(')', j)]
    fl = re.findall(r'[A-Za-z0-9_/]+\.(?:frag|vert|glsl|inc)', blk)
    open(os.path.join(OUT, outname), 'w', encoding='utf-8').write(tpl.replace('@STATIC_SHADER_CONTENTS@', contents(d, fl)))
    print('%s: %d shader' % (outname, len(fl)))
