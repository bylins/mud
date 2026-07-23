# Ручные обработчики заклинаний на Lua

Каждый файл `*.lua` определяет один ручной обработчик заклинания. Имя файла без
расширения должно совпадать с логическим именем `handler` в `spells.xml` и может
содержать только ASCII-буквы, цифры и символы подчёркивания. Имена должны быть
уникальны без учёта регистра.

Файл обработчика должен возвращать одну синхронную функцию:

```lua
return function(ctx)
	return true
end
```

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
- `ctx:fillDrinkContainer(object, "water", amount)` атомарно добавляет воду,
  обновляя тип содержимого, имя объекта и его вес; переполнение и смешивание с
  другой жидкостью запрещены;
- `ctx:setThirst(target, value)` устанавливает жажду обычного игрового
  персонажа в диапазоне от `0` до `48`; NPC и бессмертные не изменяются;
- `ctx:enterRoomAllowed(actor, roomVnum)` запускает enter-триггер целевой
  комнаты от имени `actor` и сообщает, разрешён ли вход; вызывать перед
  перемещением ровно один раз, отдельно от `moveCharacter`, чтобы сообщение об
  исчезновении можно было отправить, пока персонаж ещё в старой комнате;
- `ctx:moveCharacter(target, roomVnum)` атомарно перемещает персонажа
  (`RemoveCharFromRoom` + `PlaceCharToRoom` + спешивание), не проверяя триггер
  входа повторно;
- `ctx:lookAtRoom(target)` и `ctx:runGreetTriggers(target)` выполняют штатный
  осмотр новой комнаты и greet-триггеры моба/предметов;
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
- `ctx:setStageResult("success" | "break")` задаёт итог ручной стадии.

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
или `return "success"`; рекомендуется проще возвращать `"break"` напрямую.
Ошибка во время выполнения останавливает ручной этап и никогда не запускает
резервный C++-обработчик.

API пространства имён `mud`, включая функцию ожидания `mud.wait`, ручным
обработчикам недоступно. Обработчик всегда выполняется синхронно.

Lua overrides реализованы для `SpellCreateWater`, `SpellIdentify`,
`SpellFullIdentify`, `SpellFear`, `SpellEnergydrain`, `SpellTeleport`,
`SpellRecall`, `SpellRelocate` и `SpellControlWeather`. Их C++-версии
сохраняются и используются в сборке без Lua либо при отсутствии
соответствующего Lua-файла.

Строковые литералы, используемые игрой, должны храниться в кодировке KOI8-R, как
и остальные файлы игровых данных. Исходный код Lua читается побайтово, без
преобразования кодировки.
