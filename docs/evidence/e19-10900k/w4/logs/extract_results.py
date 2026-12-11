import json, sys
src, out = sys.argv[1], sys.argv[2]
needles = sys.argv[3:]
uses = {}
hits = []
for line in open(src, encoding='utf-8'):
    try: ev = json.loads(line)
    except Exception: continue
    msg = ev.get('message') or {}
    content = msg.get('content')
    if not isinstance(content, list): continue
    for c in content:
        if c.get('type') == 'tool_use':
            uses[c['id']] = (ev.get('timestamp'), c.get('name'), c.get('input'))
        elif c.get('type') == 'tool_result':
            body = c.get('content')
            if isinstance(body, list):
                body = '\n'.join(x.get('text', '') for x in body if isinstance(x, dict))
            body = body or ''
            if any(n in body for n in needles):
                ts, name, inp = uses.get(c.get('tool_use_id'), (None, None, None))
                cmd = (inp or {}).get('command') if isinstance(inp, dict) else None
                hits.append((ev.get('timestamp'), c.get('tool_use_id'), name, cmd, body))
with open(out, 'w', encoding='utf-8', newline='\n') as f:
    f.write('Verbatim tool results extracted by extract_results.py from this session\'s transcript\n')
    f.write('(the JSONL of session 74564b8c-326d-419a-b0b0-f77d2c69985d). Each block: the result\'s\n')
    f.write('timestamp (UTC), the tool, the command as sent, then the result text exactly as returned.\n\n')
    for ts, tid, name, cmd, body in hits:
        f.write(f'===== {ts} {name} {tid}\n----- command\n{cmd}\n----- result\n{body}\n\n')
print(len(hits))
