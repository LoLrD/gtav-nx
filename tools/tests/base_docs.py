import os
import re

DOCS = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), 'docs')


def left_out(port):
    with open(os.path.join(DOCS, 'ultimate-fixes.md'), encoding='utf-8') as f:
        last = max(int(number) for number in re.findall(r'^\| (\d+) \|', f.read(), re.M))
    return f"this port keeps the base's tables of ports up to {last}, docs/ultimate-sync.md has the later ones" if last < port else ''
