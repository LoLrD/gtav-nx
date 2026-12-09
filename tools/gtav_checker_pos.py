#!/usr/bin/env python3
import argparse
import os
import re

POS_RE = re.compile(r'float4 (r\d+) = float4\(\(iPos\.xy / g_ResolutionScale - 0\.5 - g_PixelOrigin\)')
HALF = '0x3F000000'


def constant_lane(text, name, lane):
    m = re.search(r'float4 ' + name + r' = asfloat\(uint4\(([^)]*)\)\);', text)
    if m:
        return m.group(1).split(',')[lane].strip()
    m = re.search(r'float4 ' + name + r' = float4\((.*)\);', text)
    if not m:
        return None
    parts = re.split(r',\s*(?![^()]*\))', m.group(1))
    found = re.fullmatch(r'asfloat\((0x[0-9A-F]+)u\)', parts[lane].strip())
    return found.group(1) if found else None


def rewrite(text):
    m = POS_RE.search(text)
    if not m:
        return text, 0
    reg = m.group(1)
    head, body = text[:m.end()], text[m.end():]
    checker = re.compile(r'dot\(abs\(' + reg + r'\.(xy|yx)\), (c\d+)\.([xyzw])\3\)')
    written = re.compile(r'^\s*' + reg + r'\.[xyzw]*[xy][xyzw]*\s*=', re.M)
    out, at, count = [], 0, 0
    for c in checker.finditer(body):
        if written.search(body[:body.rfind('\n', 0, c.start()) + 1]):
            break
        if constant_lane(text, c.group(2), 'xyzw'.index(c.group(3))) != HALF:
            continue
        out.append(body[at:c.start()])
        swizzle = '' if c.group(1) == 'xy' else '.yx'
        out.append(f'dot(abs(banjoCheckerPos(iPos.xy){swizzle}), {c.group(2)}.{c.group(3) * 2})')
        at = c.end()
        count += 1
    out.append(body[at:])
    body = ''.join(out)
    scaled = re.compile(r'abs\(' + reg + r'\.(xy|yx)\) \* (c\d+)\.([xyzw])\3;')
    out, at = [], 0
    for c in scaled.finditer(body):
        if written.search(body[:body.rfind('\n', 0, c.start()) + 1]):
            break
        if constant_lane(text, c.group(2), 'xyzw'.index(c.group(3))) != HALF:
            continue
        out.append(body[at:c.start()])
        swizzle = '' if c.group(1) == 'xy' else '.yx'
        out.append(f'abs(banjoCheckerPos(iPos.xy){swizzle}) * {c.group(2)}.{c.group(3) * 2};')
        at = c.end()
        count += 1
    out.append(body[at:])
    body = ''.join(out)
    whole = re.compile(r'trunc\(abs\(' + reg + r'\.xy\)\)')
    lane = re.compile(r'ps = abs\(' + reg + r'\.([xy])\);(?=(?:\n[^\n]*){1,3}\n\s*ps = (c\d+)\.([xyzw]) \* ps;)')
    out, at = [], 0
    for c in sorted(list(whole.finditer(body)) + list(lane.finditer(body)), key=lambda found: found.start()):
        if written.search(body[:body.rfind('\n', 0, c.start()) + 1]):
            break
        if c.re is lane and constant_lane(text, c.group(2), 'xyzw'.index(c.group(3))) != HALF:
            continue
        out.append(body[at:c.start()])
        if c.re is whole:
            out.append('trunc(abs(banjoCheckerPos(iPos.xy)))')
        else:
            out.append(f'ps = abs(banjoCheckerPos(iPos.xy).{c.group(1)});')
        at = c.end()
        count += 1
    out.append(body[at:])
    return head + ''.join(out), count


def main():
    ap = argparse.ArgumentParser(description='GTA V: the pixel checkerboard of cutout materials per host pixel')
    ap.add_argument('folder')
    folder = ap.parse_args().folder
    shaders = 0
    for name in sorted(os.listdir(folder)):
        if not name.startswith('ps_'):
            continue
        path = os.path.join(folder, name)
        text = open(path, encoding='utf-8').read()
        text, count = rewrite(text)
        if count:
            open(path, 'w', encoding='utf-8', newline='\n').write(text)
            shaders += 1
    print(f'gtav_checker_pos: {shaders} shaders rewritten')


if __name__ == '__main__':
    main()
