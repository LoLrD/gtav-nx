# GTA V на ultimate base: заметки ребейза

## Папка игрока

`/switch/gtav-nx`: `gtav-nx.nro`, `gtav.toml`, `gtav_settings.ini` (настройки меню), данные игры в `data/`.
Ребейз сохраняет папку, имя NRO и имя конфига.

## Ключи последней сборки старого порта (`gtav/gtav_switch.toml`) и их форма в базе

| Ключ старого | Значение | В базе | Что делает новая сборка |
|---|---|---|---|
| `log_file`, `log_level` | `logs/gtav.log`, info | те же ключи | читает |
| `log_nonblocking` | true | `log_file_writer` | не читает, форма базы |
| `gpu_plugin`, `headless`, `gtav_native`, `gpu_skip_rendering`, `gpu_skip_rendering_lag_ms`, `window_presenter`, `gtav_native_spirv_dir` и все `gtav_native_*` (35 ключей рендерера) | — | Renut | не читает: рендерер старого порта не переносится |
| `vsync` | false | `vsync`, `renut_vsync` | читает |
| `dlc_enable` | true | `renut_dlc_folder` | не читает, форма базы |
| `gtav_fps_limit` | 30 | `frame_cap = "Game"` | не читает: игра просит интервал 2, база держит 30 к/с |
| `gtav_audio_unsync_at_30` | true | тот же ключ (07ee780c, `gtav_audio_unsync.cpp`) | читает |
| `guest_memory_large_pages` | 1 | `banjo_window_blocks` | не читает, форма базы |
| `guest_thread_host_stack_kb` | 2048 | `switch_thread_stack_pool` | не читает, форма базы |
| `switch_code_blocks` | hot | `banjo_code_blocks` | не читает, форма базы |
| `kernel_critsec_spin` | 256 | тот же ключ | читает |
| `thread_address_waits` | true | `thread_event_address_wait`, `thread_semaphore_address_wait` | не читает, форма базы |
| `xam_overlapped_delay_ms` | 0 | `kernel_deferred_overlapped_delay_ms` | не читает, форма базы |
| `heap_free_bitmap` | true | `heap_used_bitmap` | не читает, форма базы |
| `guest_sleep_zero_us` | 0 | `switch_yield_backoff*` | не читает, форма базы |
| `switch_guest_audio_threads`, `switch_guest_core3_threads` | 8321B728, 837C5368 | хук старта потока (порт 424), `banjo_system_core` | пересаживается через хук |
| `audio_output_gain_db` | 4.6 | свёртка 5.1 в стерео без общего ослабления (`SetStereoFold`), сверх неё `audio_output_gain` | не читает, форма базы |
| `gtav_audio_native_filters`, `gtav_audio_float_filters`, `gtav_audio_silence_db`, `gtav_audio_compact_channels` | вкл. | те же ключи (0ba3cb5e) | читает |
| `gtav_audio_quiet_xma`, `gtav_audio_quiet_loop_every`, `gtav_audio_batch_kicks` | вкл. | те же ключи (5e147dbd, 21b5620a: тихие kick и отложенное пробуждение в XMA-декодере базы) | читает |
| `xma_direct_decode`, `xma_flush_streams`, `xma_frame_cache_mb` | true, true, 96 | XMA базы, `banjo_xma_frame_cache_mb = 96` (d217c5a4; шаблон Katamari кэш выключал) | не читает, форма базы |
| `gtav_pool_list_lock` | true | тот же ключ (4e70b91d) | читает; выкл.: зависание в воде было от порядка CAS, не от ABA |
| `masseffect_io_ranges_mb`, `masseffect_io_ranges_min_kb` | 128, 4 | те же ключи (порт me2a-nx) | читает |
| `gtav_nr_lzx` и все `gtav_nr_*` | true | те же ключи (dced3af0, 717ae749) | читает |
| `dcbt_prefetch` | 2 | ключ кодогенерации базы (`dcbt_prefetch = true`) | не читает; предвыборка в нативе позы анимации всегда |
| `gtav_debug_commands` | true | уже в новой сборке | читает |

Ключ старого конфига, которого нет в базе: новая сборка должна пропускать его со строкой в журнале (проверить на шаге 3).

## Настройки в меню паузы

Строки порта стоят в меню паузы игры, в «Настройках». Значения хранит `gtav_settings.ini` рядом с NRO.

| Строка | Где | Ключ | Значения | Когда применяется |
|---|---|---|---|---|
| Разрешение | Графика | `gtav_resolution` в портативе, `gtav_resolution_docked` в доке | портатив: 432, 504 (по умолчанию), 576, 648, 720; док: 504, 648, 720 (по умолчанию), 900, 1080 — строка показывает список текущего режима | после перезапуска; без выбора в меню док берёт `banjo_renut_render_height_docked` из конфига |
| Плотность | Графика | `gtav_density` | 50 (по умолчанию), 80, 100 % | сразу |
| Гироскоп | Управление | `input_gyro` | 0 выкл., 1 вкл. (по умолчанию) | сразу |
| Чувствительность гироскопа | Управление | `input_gyro_sensitivity` | ползунок, 1.0 по умолчанию | сразу |
| Язык | Экран | профиль игры | языки игры | игра спрашивает сама |

Служебные ключи: `gtav_game_menu` (строки порта в меню паузы), `gtav_switch_buttons` (значки кнопок Switch и
картинка Switch на экране управления), `gtav_settings_file` (читать и писать `gtav_settings.ini`; в замерах
выключен, чтобы результат не зависел от выбранного в меню; набор `play` включает).

## Ход работ

- 06.12: опись (`ultimate-rebase-plan.md`).
- 06.12: шаг 3 — конфиг GTA вместо Katamari (`gtav.toml`, `gtav_switch_defaults.toml`), слой Katamari убран,
  13 правок SDK и ключ scatter read перенесены (таблица в `ultimate-rebase-plan.md`), замок списков пулов и
  наблюдатель звука катсцены.
- 06.12: зависание в воде у причала — relaxed CAS без барьера теряет элемент очереди `sub_835E3CC0`;
  `blur_guest_cas_relaxed = false`, `banjo_cpu_guest_cas_no_barrier = false` в `gtav_defaults.toml` (разбор в
  `ultimate-rebase-plan.md`).
- 06.12: звук вступительной катсцены идёт так же, как у старого порта (снимок слотов потоков и каналов в обоих,
  `--gtav_trace_cutscene_audio=true`); правка `cutscene_audio_fix.cpp` не переносится без воспроизведения.
- 07.12: тёмная полоса внизу экрана — вид поверх EDRAM целей разбивки не видел последней полосы, оставленной
  там без сброса; ключ `gtav_renut_tiling_last_tile` (621ea4c2, разбор в `ultimate-rebase-plan.md`).
- 07.12: чёрный экран на консоли — встроенный конфиг Switch не разбирался из-за ключа, заданного в обоих файлах
  настроек, и консоль шла на значениях кода. Повтор убран, сборка проверяет склейку файлов (разбор в
  `ultimate-rebase-plan.md`).
- 07.12, ночь: шаг 7 — звук (снятие ожидания звукового кадра, биквады, отсечения), нативы через хуки базы и
  побитово, 511 машинных копий по профилю консоли, ключи кодогенерации `vmx_expte_range` и `vmx_exact_minmax`;
  проверка рендера на Маке (разбор в `ultimate-rebase-plan.md`, шаг 7).
- 07.12, утро: шаг 8 — к/с и глитчи на Маке (консоль недоступна): тихие XMA и пачки kick, кэш кадров XMA на
  Switch, ключи потока отрисовки по журналу консоли, ключи задержки kick как в базе, A/B-наборы для консоли, струи
  дождя и снежинки (порядок байт подстановки), форматы `16_*_EXPAND` (разбор в `ultimate-rebase-plan.md`, шаг 8).
- 07.12, день: цветные острова на тёмной плитке ночью — игра читает на процессоре точку 1×1 цели адаптации
  (RGBA16F) и по её EV ставит масштаб HDR, порт эту точку в память игры не возвращал, и масштаб стоял на ×2.
  Точка возвращается (3d6f8540), ночью масштаб ×7–9, как у игры; на консоли не проверено (разбор в
  `ultimate-rebase-plan.md`, шаг 8).
- 08.12: настройки и адаптации Switch из старого порта — меню паузы со строками порта («Разрешение» и
  «Плотность» вместо «Вида», язык, гироскоп), `gtav_settings.ini`, гироскоп, значки кнопок и картинка Switch,
  скрипты форвардера (опись и решения в `ultimate-rebase-plan.md`, шаг 10).
