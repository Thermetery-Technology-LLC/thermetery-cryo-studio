import sys, json, struct
mine = json.load(open(sys.argv[1]))['table']; dgx = json.load(open(sys.argv[2]))
def ulp(a, b):
    ia = struct.unpack('<q', struct.pack('<d', a))[0]; ib = struct.unpack('<q', struct.pack('<d', b))[0]
    return abs(ia - ib)
print('mine keys', sorted(mine.keys()))
print('Tsat mine', repr(mine['Tsat']), 'dgx', repr(dgx['Tsat']), 'equal', mine['Tsat'] == dgx['Tsat'])
print('knotHash mine', mine.get('knotHashFnv1a64'), 'dgx', dgx['knotHashFnv1a64'], 'n', mine.get('n'), dgx['n'])
for k in ['T', 'rho', 'cp', 'h', 'k', 'mu']:
    a, b = mine[k], dgx[k]
    assert len(a) == len(b) == 64, (k, len(a), len(b))
    d = [i for i in range(64) if a[i] != b[i]]
    mx = max((ulp(a[i], b[i]) for i in d), default=0)
    s = f'{k}: {len(d)} of 64 differ, max {mx} ULP'
    if d:
        i = d[0]; s += f'; first index {i}: mine {a[i]:.17g} dgx {b[i]:.17g}'
    print(s)
