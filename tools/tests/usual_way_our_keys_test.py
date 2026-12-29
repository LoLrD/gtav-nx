import os
import runpy
import sys
import tomllib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path[:0] = [os.path.join(ROOT, 'tools'), HERE]
import key_defaults

OUR_FILES = ('app/gtav_defaults.toml', 'app/gtav_switch_defaults.toml')


def text(value):
    if isinstance(value, bool):
        return str(value).lower()
    return f'"{value}"' if isinstance(value, str) else str(value)


def our_keys():
    keys = {}
    for name in OUR_FILES:
        with open(os.path.join(ROOT, name), 'rb') as f:
            keys.update(tomllib.load(f))
    return keys


class OurSources(key_defaults.Sources):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, **kwargs)
        ours = {key: text(value) for key, value in our_keys().items() if key in self.keys}
        print(f'{sum(self.keys[key] != value for key, value in ours.items())} keys of ours differ from the defaults')
        self.keys.update(ours)


key_defaults.Sources = OurSources
runpy.run_path(os.path.join(HERE, 'usual_way_test.py'), run_name='__main__')
