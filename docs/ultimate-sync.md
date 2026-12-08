# Синхронизация с ultimate base

База: `~/work/renut-ultimate-base`. Порт начат с коммита 4c76f1c (2026-12-05, «Ports 554-561: watchdogs-nx's and
me2a-nx's fixes and speed-ups, hardened», d3987a0a).

Точка синхронизации: abdebe5b (2026-12-08, «Ports 601-610: kanelynch-nx's fixes and optimisations; exact PulseEvent
stays per game»), порты 562-610 взяты 2026-12-08.

Следующие порты базы — по одному коммиту базы, от старого к новому. Для каждого коммита `<C>`:

```bash
python3 tools/ult_port_sync.py --base ~/work/renut-ultimate-base --range <C>^..<C>
```

Затем:
- конфликты из `out/ult_port_sync.txt` разрешить руками;
- файлы с пометкой HAND (`d3d/hooks/`, `d3d.h`, `d3d_native*`, `banjo_shared_hooks.h`) перенести руками: трёхстороннее
  слияние `git merge-file` нашего файла с файлом базы до и после `<C>`, затем сверить каждый блок;
- `docs/` инструмент пропускает, а у нас там доки базы без наших правок: взять их тем же `git merge-file`;
- закоммитить один коммит на коммит базы.

Весь диапазон одним вызовом не сливать: файл с маркерами конфликта от раннего коммита идёт «нашим» в слияние
следующего. `--dry-run` не записывает слитые файлы, поэтому конфликты поздних коммитов в нём завышены.
