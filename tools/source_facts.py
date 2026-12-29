#!/usr/bin/env python3
import glob
import os
import re
import sys


def reads_register(name, root):
    read = re.compile(r'(?:=|\(|return) *(?:\w+(?:\.|->))+%s\b' % name)
    for path in glob.glob(root + '/app/src/**/*', recursive=True):
        if path.endswith(('.h', '.cpp')):
            with open(path, encoding='utf-8', newline='') as f:
                if any(name in line and 'skip.' + name not in line and read.search(line) for line in f.read().split('\n')):
                    return path
    return ''


def sets_link_register(root):
    for folder, _, names in os.walk(root + '/app/src'):
        for name in names:
            if not name.endswith(('.h', '.cpp', '.inc')):
                continue
            text = open(os.path.join(folder, name), encoding='utf-8', errors='replace').read()
            if not re.search(r'\bctx(?:\.|->)lr\s*=[^=]', text):
                continue
            text = re.sub(r'//[^\n]*', '', text)
            for m in re.finditer(r'\bctx(?:\.|->)lr\s*=(?!=)\s*([^;]*);', text):
                value = re.sub(r'\b(?:u?int(?:32|64)_t|u32|u64|static_cast|bswap32)\b|[()<>\s]', '', m.group(1))
                if value in ('ctx.lr', 'ctx->lr'):
                    continue
                if re.fullmatch(r'\w+', value) and re.search(r'\b%s\s*(?:=|\{)[^;]*\bctx(?:\.|->)lr\b' % value, text):
                    continue
                return '%s: ctx.lr = %s' % (name, m.group(1).strip()[:60])
    return ''


def switched_off(root):
    from batch9 import mo
    return sorted(mo.natives_switched_off(root))


def xmemory_lacks(text, root):
    path = root + '/sdk/src/system/xmemory.cpp'
    return os.path.isfile(path) and text not in open(path, encoding='utf-8', newline='').read()


FACTS = {'reads ctr': lambda root: reads_register('ctr', root),
         'reads xer': lambda root: reads_register('xer', root),
         'sets lr': sets_link_register,
         'switched off': switched_off,
         'no site word': lambda root: xmemory_lacks('rex_site_empty_word', root),
         'no slot words': lambda root: xmemory_lacks('rex_slots[2048]', root)}


def value(root, name):
    found = FACTS[name](root)
    return bool(found) if isinstance(found, str) else found


def fact(root, name):
    sys.audit('codegen.fact', name)
    try:
        return FACTS[name](root)
    finally:
        sys.audit('codegen.fact', '')
