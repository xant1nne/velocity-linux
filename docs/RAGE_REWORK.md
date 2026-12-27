# Rage и hide-shots: переработка — 2026-12-27

Запрос пользователя: «хайдшут не ворк, и рейджа по фуллу импрувай». Смысл hide-shots из предыдущего задания сохранён: базовая AA-поза остаётся отдельной от угла настоящего выстрела. Tick-shift и подмена серверного времени не добавлялись. Поведение на удалённом наблюдателе/демо пока не проверено.

Работа продолжает дерево после `COMBAT_AUDIT.md` и переноса пользовательского `rage.cpp`; прежние изменения legit сохранены. Legit по-прежнему не содержит backtrack и использует одну галочку silent для общего aim. Текущий Git HEAD — `cc3c30ff5ea59ed50153f40379339a887ccb74d6`; изменения локальные.

## Hide-shots и повторная обработка команды

Подтверждённые по исходникам дефекты:

- Самостоятельный hide-shots при выключенных обычном silent и AA отсутствовал в условии сохранения камеры.
- Replay rage исключался при зажатой физической кнопке огня; snapshot снимался только с синтетически принадлежащих боту кнопок.
- Replay каждый раз добавлял press на времени 0, не сохраняя исходные subtick press/release; список мог расти при повторных callbacks.
- Replay не имел собственного checkpoint для отказа после частичной модификации.
- При совместном владении объектом protobuf-углов невозможно независимо сохранить base и history. Проверки присутствия/vtable этого не устраняли.

Изменения в `core/features/combat/impl/rage.cpp`, `combat.hpp`, `shot_angles.hpp`, `antiaim_logic.hpp`, `core/systems/impl/commands.cpp`:

1. Хранится снимок пары history/base и исходного угла выстрела. Флаг фактически отличающейся hide-позы участвует в политике сохранения камеры независимо от остальных toggles. При отсутствии пригодной AA-позы requested и applied различимы в `[shot-pose]`; подмена неизвестных привязок не выполняется.
2. В replay сохраняются реальная запрошенная кнопка, владелец, оружие, камера, два набора углов, часы и исходные attack-события. Удержание физического огня больше не отменяет восстановление. Поля событий без button presence bit не считаются атаками.
3. `replace_command_steps` восстанавливает исходные press/release с их временем, сохраняет чужие movement-события и сортирует список. При отсутствии исходного attack edge новый не придумывается. Повторная обработка не наращивает список.
4. `apply_replay_shot` проходит собственный checkpoint и сохраняет изменения после CRC. При отказе логические поля откатываются; arena-owned storage остаётся игре.
5. `prepare_command_history` разъединяет совместно используемые base/history angle messages через существующий проверяемый native allocator. Копия сохраняет исходные поля. Откат возвращает старые указатели; освобождение чужой arena не выполняется. Реальный allocator не запускался в fixtures.
6. После публикации углов в native input проверяется пара protobuf base/history. Если публикация изменила её, пара восстанавливается и CRC пересчитывается. При отказе восстанавливается прежний native input, затем срабатывает общий rollback. Это инвариант записи команды, а не доказательство того, какую позу покажет сервер наблюдателю.
7. Adaptive hide больше не возвращает реальный угол при близком yaw: выбирается противоположный yaw с сохранением допустимого pitch и выстрельного roll.
8. On-shot pose теперь публикуется после `confirm_fire(true)` из собственной копии костей. Отклонённая команда не публикует этот визуальный снимок. Это изменение проверено исходниками/сборкой; живой рендер не проверялся.

Режим base/history сам по себе не доказывает серверное сокрытие выстрела. Дополнительные history-записи, неподтверждённые сетевые манипуляции и несуществующие engine bindings не добавлялись.

## Момент и направление выстрела

- Удалено прибавление lerp к собственному player clock при backtrack. Отдача и seed используют native player tick/fraction выбранного выстрельного образца; при отсутствии player tick остаётся прежний явный fallback на tickbase. Target rewind продолжает менять render/interpolation metadata существующим writer. Серверная интерпретация этих metadata всё ещё требует проверки.
- `make_shot_angles` вычитает полный punch, нормализует yaw/roll и отклоняет решение, требующее выхода wire pitch за [-89,89]. Принудительное ограничение такого pitch изменило бы уже проверенный луч.
- Перед окончательной оценкой заново получается bullet angle из фактически записываемого float wire angle плюс punch, без дополнительной нормализации этого результата нашим кодом. Native seed сам нормализует углы; это видно в ELF VA `0x1b1bc2e`–`0x1b1bcf4`. Проверка геометрии и seed используют именно этот результат, включая эффекты округления.
- Такой порядок соответствует статически прослеженному Linux shot-state path из `COMBAT_AUDIT_SIGNATURES.json`: punch прибавляется до seed/basis. Эквивалентность серверу и конкретному runtime не измерялась.

## Вероятность, урон и выбор точки

`shot_evaluation.hpp` считает события за одно нажатие, суммируя все native pellets. Сохранены различия unknown/zero, configured hitchance, minimum damage и force-shot.

Добавлены:

- `lethal_chance`: доля native seed patterns, где суммарный урон не меньше здоровья;
- `effective_damage`: среднее от `min(урон за нажатие, здоровье)`, а не ограничение уже посчитанного среднего;
- lethal-признак, основанный на измеренной вероятности убийства и настроенном пороге, вместо сравнения среднего необрезанного урона со здоровьем.

Порядок ранга: прохождение настроенного hitchance, предпочтение наблюдаемой позы, lethal-признак, lethal chance, effective damage, chance и прежние direct/center/FOV/tick tie-breakers. Это явная политика выбора, не универсальное доказательство минимального времени убийства. Модель не выдаёт overkill за гарантированное убийство.

Refinement больше не прекращает поиск улучшения при одном лишь 100% minimum-damage hitchance: для раннего выхода нужны также 100% lethal chance. Spatial refinement остаётся ограниченным существующим 64-point disk и повторной native-pattern проверкой; он не подменяет RNG.

В `refine_shots` повторная полная сортировка заменена одной стабильной сортировкой и стабильной вставкой изменившегося лидера. Остальные ранги не меняются. Порядок ties и удаления unknown-кандидатов проверен против прежнего алгоритма на 10 000 наборах, включая точный порядок оценок и итогового массива. Top-K отбрасывание не добавлялось.

Изолированный CPU benchmark, GCC `-O2`: 128 кандидатов, 300 полных отказных проходов, медиана 7 замеров — старый цикл 395.455 ms, новый 35.590 ms. В benchmark нет native трассировок; это не FPS и не скорость полного rage в игре.

## Autostop и экстраполяция

- Aim context читает доступную текущую `m_vecAbsVelocity` pawn, а не полагается только на сохранённую локальную velocity.
- Air-brake estimator и фактически отправляемый counter-input используют общий `predict_air_brake`. Удалена искусственная минимальная величина 15 при нулевом/недостаточном air acceleration. Неизвестные convars/friction не заменяются выдуманными рабочими значениями.
- Air stop path проверяется player-hull трассировками. Стены ограничивают путь; landing, требующий нового набора flags/accuracy, не выдаётся за восстановленную native симуляцию. Эта будущая поза используется для решения об остановке, а не как уже достигнутая позиция текущего выстрела.
- Экстраполяция требует прочитанные collision bounds; старый fallback на стоячий hull [-16,-16,0]…[16,16,72] удалён. Невалидные bounds/числа/трассы отменяют только неподтверждённый прогноз.
- На один прогноз фиксируются gravity и `sv_standable_normal`; вместо жёсткого 0.7 берётся существующий runtime convar. Для ветки торможения требуются пригодные friction/stop-speed.
- Ограничения horizon, discontinuity и locally stalled receive-time сохраняются.

Это остаётся приближённой моделью: параметры кривизны/тренда и унаследованная ступень 18 единиц не восстановлены как native movement. Поворачивающаяся анимация костей не симулируется; перенос костей по origin не называется точной будущей позой. Native SimState/серверная экстраполяция не реализованы и не объявлены исправленными.

## Привязка диагностики к реальному ELF

Перед изменением повторно проверен SHA-256 установленного `libclient.so`: он совпал с артефактом аудита. ELF Build ID: `a14cb5ccafed788555392ab057e10d798adc3c2c`.

В resolver добавлен именованный `verified_builds`: для этого конкретного ELF разрешён один проверенный seed-callsite. Для прочих ID сохранено прежнее требование двух callsites. Проверки executable range, signature и цели E8 не ослаблялись. В production не добавлены RVA, runtime VA, vtable slots или новые native prototypes. Результат фактической установки по-прежнему выводится как active/unavailable; в игре этот hook не запускался.

Дополнительно `RAGE_REWORK_SCHEMA.json` фиксирует offline-реконструкцию ELF relocations по алгоритму существующего `discover_schema_class`: все 91 обязательное поле имеют уникальный class match и допустимую ширину/границы класса. В combat/commands не найдено literal-запросов `combat_offset` вне каталога. Конструкторы и native функции не выполнялись; успешное runtime binding этим не доказано. Новые hardcoded offsets в production не перенесены.

## Изолированные проверки

Scratch: `/tmp/velocity-rage-rework-checks`.

- `pure.cpp`: 20 000 наборов angle/air-brake; 18 865 допустимых пар углов, остальные отклонены из-за wire pitch. Проверяются round-trip punch, roll и восстановление пары, adaptive hide, вероятность убийства/overkill, unknown samples, валидность hull и точное соответствие refinement прежней стабильной сортировке на 10 000 pools.
- `replay.cpp` включает настоящий `commands.cpp`, protobuf и checkpoint. Проверяются удерживаемый огонь, 100 повторов без роста списка, исходные press/release fractions, сохранение player clock, отказ CRC с откатом, отсутствие придуманных edges, игнорирование отсутствующего button presence и клонирование shared angle objects с откатом.
- `extrapolation.cpp` включает настоящий implementation. Свободный воздушный шаг сравнивается с аналитической баллистикой, проверяются плоская земля, отказ trace и невалидные hull/convars.
- Fixtures используют ограниченный test-only memory adapter и синтетические native allocator/CRC/trace providers. Реальные native allocator, camera setter, CRC, чтение памяти игры и game physics не проверялись. UI registry подключён реальным объектом `xui.cpp.o`, без рендера.
- Проверки source helpers выполняются с AddressSanitizer/UBSan, `detect_leaks=0`; весь игровой модуль под sanitizer не запускался. Регрессионные normal/silent legit и native-pattern adapter проверки запускаются отдельно теми же scratch harnesses.

Окончательные Debug и MinSizeRel сборки завершились с exit 0; в последних логах нет warning:/error:. Предварительная сборка нашла const-квалификацию в чтении subtick; она исправлена безопасным чтением копии. Первый build exit 2 не считается успешной сборкой.

Команды:

```sh
cmake --build /tmp/velocity-rage-port-bmh3f27b/build-make -j3
cmake -S /tmp/velocity-rage-port-bmh3f27b -B /tmp/velocity-rage-port-bmh3f27b/build-rage-release -G 'Unix Makefiles' -DCMAKE_BUILD_TYPE=MinSizeRel -DCMAKE_CXX_COMPILER=g++
cmake --build /tmp/velocity-rage-port-bmh3f27b/build-rage-release -j2
```

403 исходных/CMake файла побайтово совпали с build mirror. Mirror переиспользован и больше не представляет старые checkpoints. Поставка: `bin/rage-rework-20261227/libvelocity.so` (MinSizeRel), `debug/libvelocity.so` (Debug), соответствующий LuaJIT, build/check logs, `BUILD.txt`, `SHA256SUMS`, `SOURCE_SHA256SUMS`. Предыдущие артефакты сохранены.

Последний запуск пяти sanitizer executables: `pure-final-sanitized`, `replay-final-sanitized`, `extrapolation-sanitized`, `legit-math-sanitized`, `probability-sanitized`; каждый с `ASAN_OPTIONS=detect_leaks=0`, каждый exit 0. Полные пути и результаты в `checks.log`. Регрессия legit проверяет 10 000 normal/silent случаев; probability — все pellets и mode 1 для non-R8 на fixture providers. `git diff --check`: exit 0.

Хеши библиотек:

```text
06637f4dbe1c7a4dec13eea1682f4b490fd399dcea4d1ad2b17a7abc5ae170f0  debug/libluajit-5.1.so.2
05b8792b55c404afb2b6a8009ef81449b5915ae6daa4e40c0e6afabd3c8c55a6  debug/libvelocity.so
06637f4dbe1c7a4dec13eea1682f4b490fd399dcea4d1ad2b17a7abc5ae170f0  libluajit-5.1.so.2
4d4f47ddd2e5c79f170f8f57ad8b3fbb8850f4d80afa887ef65bf55facf6d0c2  libvelocity.so
```

## Что ещё требуется проверить в игре

Серверный hide-shot, правильность native offsets/ABI на живом процессе, native input после повторных callbacks, spread/punch tick, высокопинговые выстрелы, R8 primary/secondary, scope и moving-to-stop, реальные wall traces и стоимость dense scans не измерены. Historical/predicted wallbang остаётся закрыт прежним gate до проверенного native rebuild/rewind.

Для проверки hide нужен лог `[shot-pose]` и соответствующий момент на удалённом наблюдателе/демо: requested/hidden/committed и отдельные base/history углы различают отсутствие позы, отменённую команду и принятую пару. Для промахов сопоставлять command, fire, impact и hurt. До этих наблюдений поставка означает исправленный и проверенный в fixtures код, а не обещание, что hide работает у наблюдателя или все промахи исчезли.
