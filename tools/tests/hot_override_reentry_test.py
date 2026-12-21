#!/usr/bin/env python3
import os, re, sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
SPEC = re.compile(r'TryCustomOverride<&(n_[0-9A-F]{8})::Native>\(PPCContext& ctx, uint8_t\* base\) \{')
FAILS = []
found = 0
for folder, _, files in os.walk(os.path.join(ROOT, 'app', 'src')):
    for name in files:
        if not name.endswith(('.h', '.inc', '.cpp')):
            continue
        path = os.path.join(folder, name)
        text = open(path, 'rb').read().decode('utf-8', 'replace')
        for m in SPEC.finditer(text):
            found += 1
            end = text.find('\n}\n', m.end())
            body = text[m.end():end]
            if re.search(r'\b%s::Native\(' % m.group(1), body):
                FAILS.append('%s: the override of %s calls %s::Native, which re-enters the hook in place' %
                             (os.path.relpath(path, ROOT), m.group(1), m.group(1)))
if not found:
    FAILS.append('no TryCustomOverride specialization found')
for f in FAILS:
    print('FAIL:', f)
print('%d overrides checked, %d failures' % (found, len(FAILS)))
sys.exit(1 if FAILS else 0)
