import re, sys
src = open(sys.argv[1], encoding='utf-8').read()
def enc(m):
    b = m.group(1).encode('cp1251')
    return '"' + ''.join(chr(c) if 32 <= c < 127 and chr(c) not in '"\\' else '\\x%02X""' % c for c in b) + '"'
out = re.sub(r'U"((?:[^"\\]|\\.)*)"', enc, src)
out = out.replace('""""', '""').replace('"""', '"')
open(sys.argv[2], 'w', encoding='utf-8').write(out)
