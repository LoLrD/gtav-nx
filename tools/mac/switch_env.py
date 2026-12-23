#!/usr/bin/env python3
import sys
import tomllib
from pathlib import Path

APP = Path(__file__).resolve().parents[2] / 'app'
MAC_ONLY = {'renut_resolution': '480p'}
KEPT = {'renut_gpu_backend', 'log_level', 'log_file', 'log_file_writer', 'log_max_files', 'banjo_stall_watch_seconds',
        'banjo_hot_guard_calls', 'banjo_hot_guard_period'}


def text(value):
    return str(value).lower() if isinstance(value, bool) else str(value)


def main():
    with open(APP / 'gtav_switch_defaults.toml', 'rb') as f:
        settings = tomllib.load(f)
    settings = {k: v for k, v in settings.items() if k not in KEPT and not isinstance(v, dict)} | MAC_ONLY
    sys.stdout.write(''.join(f'REX_{k.upper()}={text(v)}\0' for k, v in settings.items()))


if __name__ == '__main__':
    main()
