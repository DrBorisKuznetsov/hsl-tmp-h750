import re
def extract(path, name):
    s = open(path, encoding='utf-8').read()
    key = f'\n  (symbol "{name}"'
    i = s.find(key)
    assert i >= 0, name
    i += 3
    depth = 0; j = i
    while True:
        c = s[j]
        if c == '(':
            depth += 1
        elif c == ')':
            depth -= 1
            if depth == 0:
                return s[i:j+1]
        elif c == '"':
            j += 1
            while s[j] != '"':
                if s[j] == '\\': j += 1
                j += 1
        j += 1

def pins(symtext):
    out = {}
    for m in re.finditer(r'\(pin (\w+) (\w+) \(at ([-\d.]+) ([-\d.]+) ([-\d.]+)\) \(length ([-\d.]+)\)(.*?)\(number "([^"]+)"', symtext, re.S):
        out[m.group(8)] = (float(m.group(3)), float(m.group(4)), float(m.group(5)), m.group(1))
    return out
