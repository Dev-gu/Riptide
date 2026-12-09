# One-off: renames the user-visible "Kerosene" in string literals to "Riptide" (comments and identifiers stay,
# as they credit where the code came from). Run from the riptide folder: python tools\rebrand.py
import glob
import re

STRING = re.compile(r'"(?:[^"\\]|\\.)*"')
count = 0


def fix(m):
    global count
    t = m.group(0)
    if 'Kerosene' in t:
        count += t.count('Kerosene')
        t = t.replace('Kerosene', 'Riptide')
    return t


for f in glob.glob('src/*.cpp') + glob.glob('src/*.h'):
    s = open(f, encoding='utf-8').read()
    out = []
    for line in s.split('\n'):
        if line.lstrip().startswith('//'):
            out.append(line)
        else:
            out.append(STRING.sub(fix, line))
    ns = '\n'.join(out)
    if ns != s:
        open(f, 'w', encoding='utf-8', newline='').write(ns)
print(count, 'replaced')
