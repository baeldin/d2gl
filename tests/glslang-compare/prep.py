# Splits RetroArch .slang files into the vertex and fragment sources D2GL's Upscaler::prepareShader
# hands to glslang::getGLSLCode: comments removed, #include inlined, #pragma lines dropped.
import os, re, sys
root, out = sys.argv[1], sys.argv[2]

def strip_comments(s):
    out, i, n, dq = [], 0, len(s), False
    while i < n:
        if not dq and s.startswith('/*', i):
            j = s.find('*/', i + 2); i = n if j < 0 else j + 2; continue
        if not dq and s.startswith('//', i):
            j = s.find('\n', i); i = n if j < 0 else j; continue
        if s[i] == '"': dq = not dq
        out.append(s[i]); i += 1
    return ''.join(out)

def resolve(path, depth=0):
    s = strip_comments(open(path, encoding='latin1').read())
    def inc(m):
        f = os.path.normpath(os.path.join(os.path.dirname(path), m.group(1).strip().strip('"')))
        return resolve(f, depth + 1) if os.path.isfile(f) else ''
    return re.sub(r'#include([^\n]*)', inc, s)

n = 0
for dirpath, _, files in os.walk(root):
    for f in sorted(files):
        if not f.endswith('.slang'): continue
        p = os.path.join(dirpath, f)
        stage, vert, frag = 0, [], []
        for line in resolve(p).split('\n'):
            if line.startswith('#pragma'):
                parts = line.strip().split()
                if len(parts) > 1 and parts[0] == '#pragma' and parts[1] == 'stage':
                    stage = 1 if parts[2] == 'vertex' else 2
                continue
            if stage in (0, 1): vert.append(line + '\n')
            if stage in (0, 2): frag.append(line + '\n')
        name = os.path.relpath(p, root).replace('/', '__')[:-6]
        open(os.path.join(out, name + '.vert'), 'w', encoding='latin1').write(''.join(vert))
        open(os.path.join(out, name + '.frag'), 'w', encoding='latin1').write(''.join(frag))
        n += 1
print(n, 'shaders split')
