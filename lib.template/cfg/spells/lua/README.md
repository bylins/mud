# Ручные обработчики заклинаний на Lua

Каждый файл `*.lua` определяет один ручной обработчик заклинания. Имя файла без
расширения должно совпадать с логическим именем `handler` в `spells.xml` и может
содержать только ASCII-буквы, цифры и символы подчёркивания. Имена должны быть
уникальны без учёта регистра.

Файл -- это тело обработчика. Контекст применения доступен в нем как `ctx`. Дошедшее до
конца тело -- успех, `return` в середине выходит раньше и тоже означает успех. Остановить
оставшиеся стадии действия -- `return "break"` (или `return false`):

```lua
if ctx.cvict == nil then
  return
end
ctx:runDamage()
```

Тело выполняется заново на каждом применении, поэтому `local` на верхнем уровне файла между
применениями не живет. Глобальная переменная (без `local`) живет: у каждого файла свое окружение.

Старый вид, файл с `return function(ctx) ... end`, тоже работает: если тело вернуло функцию,
она вызывается с `ctx` и считается обработчиком (так же устроены Lua-триггеры). Ничего угадывать
по тексту файла движок не пытается.

Отступ в файлах обработчиков -- два пробела, без табов: `luaspelledit` при сохранении
прогоняет текст через форматтер, а таб из игрового клиента не набрать.

## Обработчики и заклинания

Какое заклинание вызывает какой обработчик, задает `<manual_cast handler="..."/>` в
`spells.xml`. Lua-версия есть у следующих обработчиков:

| Обработчик | Заклинания |
|---|---|
| `SpellAnimateDead` | `kAnimateDead` |
| `SpellCharm` | `kCharm` |
| `SpellControlWeather` | `kControlWeather` |
| `SpellCreateWater` | `kCreateWater` |
| `SpellEnergydrain` | `kEnergyDrain` |
| `SpellFear` | `kFear`, `kMassFear` |
| `SpellFullIdentify` | `kFullIdentify` |
| `SpellHolystrike` | `kHolystrike` |
| `SpellIdentify` | `kIdentify` |
| `SpellLocateObject` | `kLocateObject` |
| `SpellMentalShadow` | `kMentalShadow` |
| `SpellPortal` | `kPortal` |
| `SpellRecall` | `kWorldOfRecall`, `kGroupRecall` |
| `SpellRelocate` | `kRelocate` |
| `SpellResurrection` | `kResurrection` |
| `SpellSummon` | `kSummon` |
| `SpellTeleport` | `kTeleport` |
| `SummonTutelar` | `kSumonAngel` |
| `HandleThunderstormTick` | не заклинание: тик комнатного аффекта грозы |

У каждого из них есть одноименная C++-версия. Она работает, когда Lua-файла нет, когда он
выключен (`.lua.off`) и в сборке без Lua.

Текущий список на сервере показывает `luaspells`.

## Что берется из spells.xml

Lua-обработчик -- только ручная стадия действия. Остальное описание заклинания в `spells.xml`
применяет движок, и его правка действует при Lua-обработчике так же, как при C++:

- мана, цели, флаги, компоненты, блокировки, требования к кастеру -- проверяются до вызова
  обработчика;
- `<damage>`, `<affects>`, `<unaffect>`, `<points>` действия -- выполняются обычными стадиями;
  обработчик может запустить их и сам через `ctx:runDamage`/`runAffects`/`runUnaffects`/`runPoints`;
- уровень и сила каста (`<potency_roll>` и т. п.) -- приходят в обработчик готовыми в
  `ctx.level`, `ctx.potency`, `ctx.areaCoefficient`;
- тип магии (`element`) -- учитывается при расчете урона и сопротивлений.

Урон и аффекты, которые наносит `ctx:runHolystrikeHit`, задаются в `spells.xml` блоками
`<damage>`, `<unaffect>` и `<affects>` святого удара.

Формулы и правила, написанные в самом `.lua` (длительность очарования, шанс провала поднятия
мертвых, какие цели подходят, куда переносит телепорт), от `spells.xml` не зависят -- их меняют
правкой обработчика. Тексты для `ctx:sendSpellMessage` и `ctx:spellAct` берутся из
`cfg/messages/ru/spell_msg.xml`.

## Команды управления

| Команда | Уровень | Что делает |
|---|---|---|
| `luaspells` | 33+ | список загруженных обработчиков: файл, есть ли C++-версия, какие заклинания его используют |
| `luaspells off <Имя>` | 34 | выключить: `<Имя>.lua` переименовывается в `<Имя>.lua.off`, заклинание работает на C++ |
| `luaspells on <Имя>` | 34 | включить обратно |
| `luaspells drop <Имя>` | 34 | удалить лишнюю выключенную копию `<Имя>.lua.off` |
| `luaspelledit <Имя>` | 34 | редактировать обработчик |
| `luaspelledit <Имя> off` | 34 | редактировать выключенную копию `<Имя>.lua.off` |
| `luaspelledit new <Имя>` | 34 | создать новый обработчик |
| `luaspelledit` | 34 | вернуться в незавершенную сессию правки |
| `reload spells` | 34 | перечитать `spells.xml` и все `*.lua` |

Вместо `off`, `on` и `drop` можно писать `выкл`/`выключить`, `вкл`/`включить` и `удалить`;
вместо `luaspelledit <Имя> off` -- `luaspelledit <Имя> выкл`.

### luaspells off / on / drop

`luaspells off <Имя>` убирает обработчик из реестра, и заклинание работает на C++-обработчике
с тем же именем. Выключение переживает перезагрузку сервера. `luaspells on <Имя>` возвращает
файл и включает его; если код не собирается, обработчик остается выключенным.

Если на диске лежат обе версии, `<Имя>.lua` и `<Имя>.lua.off`, команды `on` и `off` отказываются.
Выключенную копию можно посмотреть и поправить через `luaspelledit <Имя> off`, а удалить --
`luaspells drop <Имя>`. Удаляется только копия `.lua.off`, и только когда рядом есть
включенный `.lua`: единственную версию обработчика эта команда не тронет.

### luaspelledit

Имя обработчика -- латинские буквы, цифры и `_`. Новый файл создается с короткой
заготовкой-комментарием. Команда открывает меню:

- `1` -- показать текущий текст;
- `2` -- проверить синтаксис и отформатировать;
- `3` -- редактировать текст во встроенном редакторе;
- `Q` -- выйти. Если есть несохраненные изменения, редактор спросит: `y` -- проверить,
  отформатировать и сохранить, `n` -- выйти без сохранения, `a` -- вернуться в меню.

Сохраненный включенный обработчик применяется сразу, без перезагрузки. Сохранение выключенного
файла (или `luaspelledit <Имя> off`) его не включает -- для этого `luaspells on <Имя>`.

Если сохранить не удалось (синтаксическая ошибка, реестр не принял новую версию), файл на диске
остается прежним, а текст -- в буфере правки: его можно поправить и выйти еще раз.

### reload spells

`reload spells` собирает все `*.lua` разом во временный реестр. Ошибка в `spells.xml` отменяет
перезагрузку целиком. Ошибка в Lua-файле XML не держит: XML перезагружается, а Lua-обработчики
остаются прежние, и иммам приходит «Lua-обработчики заклинаний не перезагружены, работают
прежние: <причина>».

### Ошибки во время каста

Если обработчик упал во время каста, кастер получает «Что-то пошло не так, заклинание не
сработало.», а иммы с включенным `syslog` -- строку с именем обработчика, заклинанием, кастером
и текстом ошибки (не чаще раза в минуту на обработчик). В syslog-файл ошибка пишется на каждый
каст. C++-версия в этом случае не запускается: Lua мог уже успеть что-то сделать.

## API обработчика

Контекст содержит следующие поля только для чтения:

- `caster`, `cvict`, `ovict`, `rvict` -- безопасные live-view участников, объекта
  и комнаты; отсутствующая сущность представлена как `nil`;
- `spellId`, `level`, `baseLevel`, `argument`, `potency`, `areaCoefficient` и
  `isEntryAction` -- параметры текущего применения;
- `event` -- read-only описание события с полями `valid`, `trigger`, `amount`,
  `weapon`, `skill`, `actor` и `pointsCategory`.

Поля `tickDuration` и `triggerReturn` доступны для чтения и записи. В
`tickDuration` допускаются целые значения от `-1`, а в `triggerReturn` -- целое
число или `nil`. Остальные поля контекста изменять нельзя.

Entity-view предоставляют только операции чтения. У персонажа дополнительно
доступны методы `send`, `isPc()`, `isImmortal()`, `isGod()`, `level()`,
`intellect()` и `hasAffect(name)`, а у комнаты -- `echo`. Методы изменения
игрового состояния из trigger-Lua в этих view недоступны.

Общие операции заклинания вызываются как методы контекста:

- `ctx:sendSpellMessage(key, recipient)` отправляет непустое сообщение из
  `spell_msg.xml`; неизвестный или отсутствующий ключ вызывает ошибку обработчика;
- `ctx:spellAct(key, actor, target, object, hide, arenaListen)` выполняет `act`
  для ключей, оканчивающихся на `ToChar`, `ToVict` или `ToRoom`; `hide` (по
  умолчанию `false`) соответствует `hide_invisible` в C++ `act()`, а
  `arenaListen` (по умолчанию `false`) добавляет `kToArenaListen` только для
  `ToRoom`-сообщений -- оба флага нужно задавать явно, если C++-оригинал
  конкретного заклинания их использовал;
- `ctx:runDamage(target)`, `ctx:runUnaffects(target)`,
  `ctx:runAffects(target)` и `ctx:runPoints(target)` запускают стандартные стадии
  текущего action и возвращают `"success"`, `"break"`, `"continue"` или `"fail"`;
- `ctx:saving(target, saving, modifier)` выполняет saving roll: `true` означает,
  что цель спаслась, а `false` -- что saving провален или не выполнялся;
- `ctx:pkActionType(target)` возвращает `"none"`, `"fight"`, `"revenge"` или
  `"kill"`;
- `ctx:pkAgroAction(target)` выполняет штатную проверку и учёт агрессивного
  PK-действия и сообщает, разрешено ли продолжать обработчик;
- `ctx:antiSavingModifier(target)` вычисляет полный anti-saving modifier текущего
  заклинания с учётом self-cast, уровня и режима бодрствования caster;
- `ctx:isFearImmune(target)` проверяет флаг невосприимчивости к страху, а
  `ctx:flee(target)` запускает штатную процедуру бегства;
- `ctx:forgetSpells(target)` атомарно очищает память заклинаний и caster level;
- `ctx:identifyObject(object, power)` и `ctx:identifyCharacter(target, power)`
  используют штатное форматирование identify с явно заданной полнотой;
- `ctx:testerIdentifyCharacter(target)` выводит расширенную статистику и
  возвращает `true` только в разрешённом tester-режиме подземелья;
- `ctx:drinkContainer(object)` возвращает `nil` для объекта другого типа либо
  таблицу с полями `capacity`, `amount`, `liquid` и `isWater`;
- `ctx:fillDrinkContainer(object, "water", amount[, announce])` атомарно добавляет воду,
  обновляя тип содержимого, имя объекта и его вес; переполнение и смешивание с
  другой жидкостью запрещены. При `announce=true` заклинатель видит сообщение о наполнении до добавления названия жидкости к имени предмета;
- `ctx:setThirst(target, value)` устанавливает жажду обычного игрового
  персонажа в диапазоне от `0` до `48`; NPC и бессмертные не изменяются;
- `ctx:enterRoomAllowed(actor, roomVnum)` запускает enter-триггер целевой
  комнаты от имени `actor` и сообщает, разрешён ли вход; вызывать перед
  перемещением ровно один раз, отдельно от `moveCharacter`, чтобы сообщение об
  исчезновении можно было отправить, пока персонаж ещё в старой комнате;
- `ctx:moveCharacter(target, roomVnum[, dismount])` атомарно перемещает персонажа
  (`RemoveCharFromRoom` + `PlaceCharToRoom` + спешивание по умолчанию), не проверяя триггер
  входа повторно. При призыве спешивание выполняет `finishSummonArrival` после сообщения о появлении;
- `ctx:lookAtRoom(target)` и `ctx:runGreetTriggers(target)` выполняют штатный
  осмотр новой комнаты и greet-триггеры моба/предметов; перед триггерами `runGreetTriggers`
  даёт мобам, повисшим на товарищах сверх хватки, сразу выбрать новую цель (`mob_ai::OnGroupEnter`);
- `ctx:randomZoneRoom(target, roomVnum)` возвращает vnum случайной подходящей
  комнаты зоны `roomVnum` (с учётом secret/deathtrap/tunnel/no-teleport-in/
  gods-room и доступа к дому клана) либо `nil`;
- `ctx:closeRentRoom(roomVnum)` возвращает vnum ближайшей комнаты выхода из
  дома клана;
- `ctx:recallLoadRoom(target)` возвращает vnum точки возрождения персонажа
  (loadroom с учётом заморозки/бессмертия) либо `nil`;
- `ctx:relocateTargetRoom(target)` целиком повторяет проверки relocate
  (доступ в дом клана, ловушки, godsroom, эскалация для богов) и возвращает
  vnum разрешённой комнаты либо `nil`;
- `ctx:sameGroup(a, b)` и `ctx:isAutonomousNpc(target)` проверяют членство в
  группе и то, что персонаж -- моб без хозяина-игрока;
- `ctx:recallEnemyAgroAllowed(target)` выполняет учёт агрессивного PK-действия
  против текущего противника цели (если он есть) и сообщает, можно ли
  продолжать recall;
- `ctx:isAtLeastImmortalLevel(target)` и `ctx:setBattleLag(target, pulses)`
  проверяют уровень бессмертных и выставляют боевую задержку;
- `ctx:roll(min, max)` возвращает штатный игровой бросок `number(min, max)`;
- `ctx:currentMonth()` и `ctx:currentTemperature()` возвращают текущий месяц
  (1..12) и температуру погодной модели;
- `ctx:resolveSkyArgument(argument)` разбирает аргумент `control weather`,
  синхронизирует общее состояние неба (используемое и programmatic-вызовом
  thunderstorm) и возвращает получившийся тип неба либо `nil` для
  нераспознанного аргумента;
- `ctx:rollPrecipitation("kWeatherLightrain" | "kWeatherLightsnow", c1, c2, c3)`
  разыгрывает штатные осадки и возвращает итоговый битовый флаг погоды;
- `ctx:applyZoneWeather(skyType, weatherType, duration, message)` атомарно
  применяет погоду ко всем открытым комнатам текущей зоны и оповещает занятые
  комнаты;
- `ctx:castSelfSpell(spellName, level)` запускает полный вложенный
  `CallMagic(caster, nil, nil, nil, spellId, level)` без цели (например,
  программный каст `kControlWeather` из `HandleThunderstormTick`) и
  возвращает `false`, если каст не состоялся (`ECastResult::kNotCast`);
- `ctx:castAreaInRoom(spellName, level)` запускает полный вложенный
  `CastAreaInRoom(caster, spellId, level)` (заклинание по всем врагам в
  комнате) и так же возвращает `false` при `kNotCast`;
  оба примитива разрешают заклинание по строковому имени и защищены той же
  цепочкой кастов, что и обычный `<side_spell>`: `ActionContext::casting`
  текущего ручного обработчика (она уже содержит его собственный `spellId` --
  `BuildActionContext` кладёт его туда для любого каста) проверяется перед
  вложенным вызовом, а затем передаётся внутрь как унаследованная цепочка.
  Поэтому обработчик, вызывающий сам себя, отклоняется немедленно, а цепочка
  A -> B -> A отклоняется, когда B (унаследовавший цепочку A) пытается снова
  войти в A -- ровно то же поведение, что `ctx.casting` даёт `CastSideSpell`;
- `ctx:sendRoomAffectMessage(spellName, key)` -- то же самое, что дал бы
  `sendSpellMessage`, но для room-affect обработчиков (`ctx.spellId` там
  всегда `kUndefined`, так как room-affect -- не заклинание): явно принимает
  имя заклинания, чей `spell_msg.xml`-лист использовать, и рассылает
  сообщение сразу и касту, и комнате (`kToRoom|kToChar|kToArenaListen`), как
  старый файловый хелпер `EmitThunderstormMsg`;
- `ctx:setSky(value)` пишет глобальное состояние неба (`what_sky`, те же
  значения, что возвращает `resolveSkyArgument`: `0` = ясно, `1` = облачно,
  `2` = дождь, `3` = гроза), ограничивая его диапазоном `kSkyCloudless`..`kSkyLightning`;
- `ctx:sendRawText(text, recipient)` отправляет уже готовую строку получателю
  (для сообщений, которые формируются по месту, а не берутся из каталога);
- `ctx:isSummonable(target)`, `ctx:isGodscursed(target)`,
  `ctx:isCharmice(target)` и `ctx:remort(target)` -- точечные аксессоры
  summon/portal (флаг `KSummonable`, `EGf::kGodscurse`, `IsCharmice`,
  `GetRealRemort`);
- `ctx:portalTargetRoom(target)` проверяет ловушки/секретный
  сектор/godsroom для комнаты цели портала (без доступа в дом клана -- в
  отличие от `relocateTargetRoom`) и возвращает vnum либо `nil`;
- `ctx:pkActionTypeSummon(target)` -- вариант `pkActionType` для
  summon/portal, тот же набор строк;
- `ctx:incrementPkRevenge(target)` учитывает месть при агрессивном
  portal/summon;
- `ctx:isArenaMasterHere(actor)` проверяет флаг арена-мастера и то, что
  комната отмечена как арена;
- `ctx:openPortal(target, pkPortal)` атомарно открывает/переоткрывает
  портальные врата (снятие старых, простановка обеих сторон,
  пентаграм-сообщения, `CheckAutoNosummon`) -- решение открывать портал и
  выбор `pkPortal` остаются за вызывающим Lua-кодом;
- `ctx:hasDescriptor(target)`, `ctx:masterUid(target)`,
  `ctx:isNoRentable(target)`, `ctx:hasEnemy(target)`, `ctx:getWait(target)` и
  `ctx:hasValidRoom(target)` -- точечные аксессоры для summon (наличие
  дескриптора, uid хозяина чармиса или `nil`, `NORENTABLE`, наличие врага,
  тайм-аут действия, `in_room ~= kNowhere`);
- `ctx:summonRoomsCheck(caster, target)` повторяет двусторонние проверки
  room-flags и доступа в дом клана для summon и возвращает `"ok"`,
  `"blocked"` (kSummonFail) или `"notice"` (kCustomMsgOne для
  NPC-заклинателя) -- сам выбор сообщения остаётся в Lua;
- `ctx:prepareSummonArrival(target)` выполняет `CheckAutoNosummon` и ставит
  цель на ноги перед появлением; `ctx:finishSummonArrival(target,
  oldRoomVnum)` деманчивает, осматривает новую комнату и подтягивает
  зачарованных последователей цели из `oldRoomVnum`;
- `ctx:locateObjectCandidates(name, chance, budget)` ищет по имени во всём мире,
  включая клановые сундуки, почту и персональные хранилища. C++-обработчик
  использует тот же обход. Шанс проверяется после проверки имени и доступности.
  В результате `candidates` содержит записи с полями `message`, `isCorpse` и
  `bloody`, `matched` считает доступные совпадения до броска шанса,
  а `remainingBudget` хранит число оставшихся мест. Для поиска достаточно
  строки запроса в `ctx.argument`.
- `ctx:locateClanChest(name, chance, budget)` выполняет отдельный поиск
  по клановым сундукам и возвращает `{candidates = {message, ...}, remainingBudget}`.
- `ctx:isCorpse(object)` и `ctx:corpseMobVnum(object)` проверяют, что
  объект -- труп, и читают его сохранённый vnum моба;
- `ctx:mobPrototypeStats(vnum)` заглядывает в прототип моба без его
  создания и возвращает `{level, con}` либо `nil`;
- `ctx:castSuccess(target)` и `ctx:hasFeat(target, name)` читают
  `GET_CAST_SUCCESS` и `CanUseFeat`;
- `ctx:createNecroMob(vnum)` создаёт моба через `ReadMobile` (моб сразу
  попадает в `character_list` и получает обычный `uid`) и возвращает
  временный числовой handle -- он не заменяет uid, а служит удобной
  ссылкой на этого же моба для всех последующих вызовов этой группы в
  рамках одного каста, не заставляя Lua каждый раз заново искать моба по
  контексту каста;
- `ctx:extractCorpseObject(object)` удаляет труп при провале, который
  "держится" ещё до создания моба;
- `ctx:renameAsUndead(handle)` (только resurrection) переименовывает моба по
  всем шести падежам, снимает long_descr, ставит нейтральный пол и флаги
  `kResurrected`/`kUndead` -- при наличии способности `kFuryOfDarkness` применяет её бонус;
  `ctx:checkSummonProtection(handle)`, `ctx:checkCharmiceLimit(handle)`,
  `ctx:abortNecroMob(handle, object)` (очистка при провале
  charmice-лимита), `ctx:finalizeSummonedMob(handle)` (возвращает
  duration) и `ctx:finishNecroMob(handle, object)` (флаг
  `kNoSkillTrain`, высыпание содержимого трупа, копирование alignment) --
  обёртки над штатной механикой создания/защиты/финализации моба; шанс провала рассчитывается в Lua;
- `ctx:pickUndeadTier(corpseLevel)` и `ctx:fitUndeadTier(vnum)` выбирают вид нежити
  по конфигурации и оставшемуся бюджету контроля. Нулевой результат подбора по бюджету означает отказ.
  `ctx:setupUndeadStats(handle)` масштабирует характеристики по компетенции каста,
  а `ctx:applyUndeadGrants(handle, duration)` выдаёт временные характеристики и аффекты
  и пересчитывает подать костяной свиты;
- `ctx:charmPointBudget(caster)` и `ctx:reformedCharmiceHp(handle)` вызывают
  `CalcCharmPoint` и `GetReformedCharmiceHp`;
- `ctx:sendRoomText(actor, text[, awakeOnly])` отправляет текст подключённым игрокам
  в комнате. При `awakeOnly=true` сообщение получают только бодрствующие;
- `ctx:sendToTesters(text)` отправляет диагностику через штатный канал `SendToTC`.
- `ctx:floorScaled(base, coefficient, stat[, bonus])` округляет вниз сумму
  `base + coefficient * stat + bonus` с точностью C++ `float`. Применяется для
  характеристик призванных существ и шанса призыва ангела;
- `ctx:effectiveInt(target)`, `ctx:effectiveCha(target)` и `ctx:effectiveWis(target)`
  возвращают level-масштабированные `get_effective_int`/`get_effective_cha`/
  `CalcEffectiveWis` (по умолчанию цель -- caster); `effectiveWis` зависит от
  `ctx.spellId` текущего каста, как и сама `CalcEffectiveWis` (ненулевой
  результат только для `kResurrection`/`kAnimateDead`) -- AnimateDead.lua
  использует её для порога IceShield (раньше -- внутри `enhanceAnimateDead`);
- `ctx:realInt(target)` и `ctx:realCha(target)` возвращают "сырые"
  `GetRealInt`/`GetRealCha` без масштабирования по уровню (по умолчанию цель --
  caster);
- `ctx:isFemale(target)` читает пол персонажа (по умолчанию цель -- caster);
- `ctx:hasMobFlag(target, name)` -- read-only проверка произвольного
  `EMobFlag` по имени; принимает любой живой uid (например, участника комнаты
  из `roomCharacters`), не только caster/cvict, поскольку не имеет побочных
  эффектов; `ctx:unsetMobFlag(target, name)` снимает флаг и, в отличие от
  `hasMobFlag`, ограничен caster/cvict, так как это мутация;
- `ctx:npcRace(target)` возвращает имя `ENpcRace` (например, `"kZombie"`);
  как и `hasMobFlag`, принимает любой живой uid;
- `ctx:hasFeat(target, name)` (общий, использовался и раньше для
  AnimateDead) также принимает любой живой uid -- SpellHolystrike проверяет
  `kZombieDrover` у случайного PC из комнаты;
- `ctx:isHorse(target)` проверяет `mount::IsHorse` (по умолчанию цель -- cvict);
- `ctx:circleFollow(victim, leader)` повторяет проверку `follow::CircleFollow`
  (по умолчанию `victim` -- cvict, `leader` -- caster);
- `ctx:charmiceLimitOk(target)` проверяет лимит/состав чармисов caster'а для
  текущего заклинания (`CheckCharmices`) относительно уже существующей цели (в
  отличие от `checkCharmiceLimit(handle)`, который работает с только что
  созданным мобом);
- `ctx:stopFollowersWithFlag(caster, flagName, mode)` останавливает всех
  последователей caster'а с данным `EMobFlag` (`mode` -- один из `"none"`
  (по умолчанию), `"charmlost"`, `"masterdie"`, `"silence"`, `"empty"`,
  соответствующих битам `follow::EStopFollow`);
- `ctx:calcDuration(target, base)` -- обёртка над `CalcDuration(target, target,
  kUndefined, base, 0, 0, 0)` (по умолчанию цель -- cvict);

SpellCharm: один атомарный примитив на каждый механический шаг успешного пути;
последовательность и все проверки (лимит чармисов, снятие хозяина, сравнение
int, isNpc) остаются в Lua (`SpellCharm.lua`):

- `ctx:releasePreviousMaster(target)` снимает предыдущего хозяина
  (`follow::StopFollower` с `kSfMasterdie`) и возвращает `false`, если жертва
  была экстрагирована -- в этом случае каст должен немедленно завершиться;
- `ctx:rememberCasterIfVisible(target, caster)` вызывает `mob_ai::mobRemember`,
  если цель видит caster'а;
- `ctx:removeCharmBond(target)` снимает предыдущую чарм-связь;
- `ctx:clearSummonHelpers(target)` очищает `summon_helpers`;
- `ctx:markAsCompanion(target)` выставляет стандартный набор флагов нового
  компаньона (`kCompanion`, снятие `kAgressive`/`kSpec`/`kPunctual`,
  `kNoSkillTrain`);
- `ctx:setupCharmeeEquipment(target)` снимает снаряжение с новго чармиса либо,
  если это маг-зверь (`get_type_charmice() != 0`), снимает флаги
  `kWielding`/`kArmoring` вместо снятия предметов;
- `ctx:recordCharmeeAndSave(caster, target)` -- сохранение персонажа только
  через контролируемый API: обновляет список чармисов (`updateCharmee`) и
  вызывает `Crash_crashsave`/`save_char`;
- `ctx:addCharmedAffect(target, duration)` накладывает стандартный affect
  `kCharmed` с `kAfCharmBond`;
- `ctx:addFollower(leader, follower)` -- безопасное добавление в follow-граф
  (`follow::AddFollower`);
- `ctx:applyAnimalMasterIfEligible(caster, target, duration)` запускает
  существующую механику `ApplyAnimalMaster`, если каster умеет `kAnimalMaster`
  и цель -- `ENpcRace::kAnimal`, и возвращает `{applied, skillName, percent}`
  (`skillName = "kUndefined"`, `percent = 0`, если не применилось) -- сама
  трансформация -- готовая, не Lua-настраиваемая механика, а не формула;
- `ctx:refreshCharmiceStuff(target, skillName, percent)` повторяет
  `create_charmice_stuff`, если у цели `get_type_charmice() != 0`; аргументы
  `skillName`/`percent` необязательны и по умолчанию равны `"kUndefined"`/`0`
  -- именно так вызывают его ветки-отказы SpellCharm, которые не образуют
  новую связь чарма в этом касте.

SpellHolystrike: перечисление комнаты + один атомарный примитив на удар по
цели; правило отбора целей и сам цикл остаются в Lua (`SpellHolystrike.lua`):

- `ctx:roomCharacters(actor)` возвращает массив restricted char-view (те же
  поля, что у `ctx.caster`/`ctx.cvict`) для каждого персонажа в комнате
  `actor`а (по умолчанию -- caster), включая caster'а самого;
- `ctx:runHolystrikeHit(caster, target)` запускает стандартную
  Damage -> Unaffect -> Affect последовательность для одной цели в свежем
  `ActionContext` на реальном уровне caster'а; независимо перепроверяет, что
  `target` сейчас в одной комнате с `caster`, поэтому даже переданный из Lua
  произвольный uid не может задеть персонажа в другой комнате;
- `ctx:extractCorpsesInRoom(actor)` удаляет первый найденный труп из комнаты `actor`а (по
  умолчанию -- caster).

SpellMentalShadow / SummonTutelar: универсальные, диспетчеризуемые по имени
примитивы настройки призванного моба, созданного через `createSummonedMob`.
Каждый -- одна атомарная запись; формулы и выбор ветки (ранг
`kRemoveSilence`, флаги `shadowCloak`/`brokenChains` для MentalShadow;
статы/скиллы/пол для Tutelar) остаются в Lua (`SpellMentalShadow.lua`,
`SummonTutelar.lua`):

- `ctx:createSummonedMob(vnum)` создаёт моба через `ReadMobile` (в отличие от
  `createNecroMob`, без отрицания vnum -- триггеры мобу назначаются как
  обычно) и возвращает временный handle по той же схеме, что и
  `createNecroMob`;
- `ctx:clearMinionTalents(handle)` вызывает штатный `ClearMinionTalents`;
- `ctx:zeroSummonedMobResources(handle)` обнуляет exp/переносимый вес/золото
  (общий с `summon.h::FinalizeSummonedMob` кусок пайплайна -- "максимально
  использовать общий summon pipeline");
- `ctx:setMobStat(handle, name, value)` пишет одну характеристику по имени:
  `hp` (одновременно max/current), `ac`, `dr`, `armour`, `hr`, `str`, `dex`,
  `con`, `intel`, `wis`, `cha`, `weight`, `height`, `size`, `likes`, `level`,
  `exp`, `damnodice`; неизвестное имя -- ошибка, а не тихий no-op;
- `ctx:getMobStat(handle, name)` -- обратное чтение, те же имена, что и
  `setMobStat`; нужен там, где формула масштабирует уже установленное
  значение (например, AnimateDead/Resurrection дают моба, а не читают его
  прототип заново) вместо того, чтобы Lua дублировал константу;
- `ctx:addMobAffect(handle, affectName, duration, charmBonded)` накладывает
  affect со стандартными `modifier=0`/`location=kNone`; `charmBonded=true`
  ставит `battleflag=kAfCharmBond` (все обычные summon-affects), `false` --
  `battleflag=0`;
- `ctx:setMobFlag(handle, flagName)` выставляет произвольный `EMobFlag`;
- `ctx:setMobSkill(handle, skillName, value)` вызывает штатный `SetSkill`;
- `ctx:setMobSpellMemory(handle, spellName, value)` пишет `SET_SPELL_MEM`;
- `ctx:setMobHaveSpell(handle)` выставляет `mob_specials.have_spell` (отдельно
  от `setMobSpellMemory`, потому что оригинальный C++ выставляет его не при
  каждой записи памяти заклинаний);
- `ctx:syncAwakePreference(handle)` повторяет идиому
  `if (GetSkill(kAwake)) SetFlag(kAwake)`;
- `ctx:setMobDamageDice(handle, numDice, sizeDice, extraAttacks)` пишет
  `mob_specials.damnodice`/`damsizedice`/`extra_attack`;
- `ctx:setMobStandingPosition(handle)` ставит моба в `kStand` (текущую и
  дефолтную позицию);
- `ctx:setMobIdentity(handle, {sex, aliases, nom, gen, dat, acc, ins, pre,
  npcName, longDescr, description})` пишет пол/имена/описания моба; операция
  отклоняет вызов, если `sex` не `"male"`/`"female"` либо любое обязательное
  поле пусто -- опечатка в имени поля видна сразу, а не тихо создаёт
  недо-настроенного моба;
- `ctx:setMobProtecting(handle, caster)` вызывает `set_protecting`;
- `ctx:placeSummonedMob(handle, caster[, followNow])` размещает моба в комнате caster'а и
  добавляет его в follow-граф (`PlaceCharToRoom` + `follow::AddFollower`), не
  освобождая handle. При `followNow=false` связь откладывается. Для ангела-хранителя связь с хозяином устанавливает `finishSummonedMob` после сообщения о появлении;
- `ctx:mobSpellAct(handle, key, hideInvisible, arenaListen)` вызывает `act`
  для комнаты (`kToRoom`), где актёром выступает сам призванный моб -- нужно
  для наративов вида "Небесный защитник появился...", где $n должен
  ссылаться на моба, а не на caster'а;
- `ctx:finishSummonedMob(handle[, followNow])` освобождает handle после того, как моб
  размещён и настроен -- без этого вызова аварийная защита в
  `LuaManualDispatcher::Run` принудительно извлечёт моба из мира;
- `ctx:calcMobDuration(handle, base)` -- обёртка над `CalcDuration(mob, mob,
  kUndefined, base, 0, 0, 0)` для только что созданного (ещё не caster/cvict)
  моба.

- `ctx:setStageResult("success" | "break")` задаёт итог ручной стадии.

`HandleThunderstormTick`: единственный ручной обработчик не заклинания, а
room-affect тика (`room_affects.xml`, `kThunderstorm`). Диспетчер и
`RunSpellHandler` для него те же самые -- `CastManual` вызывается из
`RunRoomCycledAction` точно так же, как из per-target пайплайна заклинания --
но `ctx.spellId` здесь всегда `kUndefined` (room-affect -- не каст), поэтому
файл использует `sendRoomAffectMessage` вместо `sendSpellMessage`/`spellAct`,
и вложенные заклинания (программный `kControlWeather`, ежетиковые
`kDeafness`/`kColdWind`/`kAcid`/`kLightingBolt`/`kCallLighting`/`kWhirlwind`)
идут через новые `castSelfSpell`/`castAreaInRoom` (`HandleThunderstormTick.lua`).

В качестве персонажа принимаются `ctx.caster`, `ctx.cvict` либо строки
`"caster"` и `"cvict"`. Аргументы stage-методов можно опустить: тогда используется
`ctx.cvict`. Для `spellAct` объектом может быть `ctx.ovict`, строка `"ovict"` или
`nil`. Все эти операции доступны только во время синхронного вызова обработчика.

Методы `runDamage`/`runUnaffects`/`runAffects`/`runPoints` повторно запускают
стадию текущего action. Если та же стадия уже включена флагом заклинания или
описана в XML до `manual_cast`, её нельзя повторно вызывать из Lua: иначе эффект
применится дважды. Для порядка, полностью управляемого Lua, пересекающиеся стадии
должны быть удалены из обычного pipeline этого action.

Отсутствие возвращаемого значения, `nil`, `true` и `"success"` означают успешное
выполнение. Значения `false` и `"break"` останавливают применение заклинания.
Вызов `ctx:setStageResult("break")` имеет приоритет над последующим `return true`
или `return "success"`; рекомендуется проще возвращать `"break"` напрямую. Писать
`return true` в конце тела не нужно: без него результат тот же.
Ошибка во время выполнения останавливает ручной этап и никогда не запускает
резервный C++-обработчик.

API пространства имён `mud`, включая функцию ожидания `mud.wait`, ручным
обработчикам недоступно. Обработчик всегда выполняется синхронно.

Список обработчиков с Lua-версией -- в разделе «Обработчики и заклинания» выше.

Файлы обработчиков, как и остальные игровые данные, хранятся в UTF-8; строковые
литералы попадают в игру как есть, без перекодирования.
