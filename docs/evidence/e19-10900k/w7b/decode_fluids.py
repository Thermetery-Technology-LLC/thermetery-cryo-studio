import sys, re, json, hashlib
src = open(sys.argv[1], 'rb').read().decode('ascii')
body = src[src.index('{', src.index('all_fluids_JSON_binary[]')) + 1 : src.index('}', src.index('all_fluids_JSON_binary[]'))]
data = bytes(int(x, 16) for x in re.findall(r'0x[0-9a-fA-F]{2}', body))
print('payload bytes', len(data), 'sha256', hashlib.sha256(data).hexdigest())
print('last bytes', data[-3:]); j = json.loads(data.rstrip(b'\x00'))
names = [f['INFO']['NAME'] for f in j]
print('fluids', len(names))
print('order sha256', hashlib.sha256('\n'.join(names).encode()).hexdigest())
print('first 5', names[:5], 'last 3', names[-3:])
per = sorted((n, hashlib.sha256(json.dumps(f, sort_keys=True, separators=(',', ':')).encode()).hexdigest()) for n, f in zip(names, j))
print('sorted-canonical sha256', hashlib.sha256(json.dumps(sorted(j, key=lambda f: f['INFO']['NAME']), sort_keys=True, separators=(',', ':')).encode()).hexdigest())
w = [h for n, h in per if n == 'Water']
print('Water canonical sha256', w)
open(sys.argv[2], 'w').write('\n'.join(f'{n} {h}' for n, h in per) + '\n')
