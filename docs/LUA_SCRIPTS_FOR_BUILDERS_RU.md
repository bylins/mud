# Lua-скрипты для билдеров зон

Этот документ описывает Lua-триггеры, которые можно использовать вместо DG Script в world-файлах триггеров.

Lua-поддержка сейчас является прототипом. Реализация выбирается опцией `lua_backend` (`luajit` по умолчанию, `lua51`, `lua52`, `lua53`, `lua54`), а способ её получения — опцией `lua` (`auto`, `system`, `builtin` или `disabled`), например `-Dlua_backend=luajit -Dlua=builtin`. При `-Dlua=disabled` Lua-триггеры не исполняются, а DG-триггеры читаются как раньше.

**Безопасность:** глобалы `os`, `io`, `debug`, `package` и `require` намеренно отключены. Для реального календарного времени используйте `mud.date("%j")`, `mud.date("*t")`, `mud.date("exact")` и т.п. (не os.date).

## Формат триггера в legacy world-файлах

Lua-триггер отличается от DG-триггера пятым словом `lua` в строке параметров:

```text
#4022
lua greet wait test~
0 q 100 0 lua
~
-- Lua-код
return true
~
```

## Формат триггера в YAML world-файлах

В YAML-триггере укажите `language: lua`. Поле `script` содержит Lua-код тем же literal block, что и DG-скрипт:

```yaml
name: lua greet wait test
attach_type: mob
language: lua
narg: 100
trigger_types:
  - greet
script: |
  -- Lua-код
  return true
```

Если `language` не указано, триггер считается обычным DG-триггером. Для совместимости загрузчик также понимает `script_language: lua`.

Lua-триггер можно писать как обычное тело функции: движок выполняет такой chunk с доступным `ctx` - контекстом владельца триггера, актера, объекта и других данных события. Старый явный формат `return function(ctx) ... end` продолжает работать.

В OLC-меню Lua-триггера доступен пункт `Проверить синтаксис и отформатировать Lua`. Он форматирует текущий текст встроенной библиотекой EmmyLuaCodeStyle с отступом в 2 пробела. При выходе из OLC с сохранением Lua-код проверяется и форматируется автоматически. Если проверка или форматирование завершается ошибкой, OLC показывает сообщение об ошибке, сохраняет исходную версию кода без форматирования и закрывает редактор. Форматтер работает в отдельном рабочем потоке, поэтому игровой цикл не останавливается; запросы от разных редакторов выполняются последовательно в порядке очереди. Во время автоматического форматирования команда `Q` отменяет форматирование, сохраняет исходный код и закрывает редактор. При разрыве соединения после подтверждения сохранения исходный код также сохраняется. При ручном запуске форматирования из меню ожидание можно отменить командой `Q` без сохранения. При `-Dlua=disabled` пункт не показывается; встроенный форматтер можно отключить опцией Meson `-Dlua_formatter=false`.

Номер строки в ошибке Lua соответствует номеру в `tstat -n <vnum>` и в нумерованном выводе `/n` текстового редактора OLC. Пустые строки учитываются. Пока изменения в OLC не сохранены, runtime-сообщения относятся к предыдущей сохраненной версии триггера.

Номер строки в диагностике DG и Lua имеет разный смысл. Для DG строки команд нумерует сам движок. Для Lua номер сообщает интерпретатор Lua: это строка, на которой парсер или выполняемый код обнаружил ошибку. Первопричина синтаксической ошибки может находиться раньше. Например, если на строке 7 написано незаконченное выражение `asdasd`, а на строке 8 начинается `mud.wait(1)`, Lua может сообщить об ошибке на строке 8: только встретив `mud`, парсер понял, что после `asdasd` ожидался оператор присваивания. Поэтому при синтаксической ошибке проверяйте не только указанную строку, но и несколько строк перед ней, включая незакрытые скобки, строки и блоки.

Поля контекста также доступны как короткие глобальные имена с префиксом `tg`: `tgOwner`, `tgActor`, `tgVictim`, `tgObject`, `tgRoom` и т.п. Это те же live-view значения, что и в `ctx`, поэтому после `mud.wait(...)` они смотрят на обновленный контекст.

Возвращаемое значение:

- `true`, `1` или отсутствие явного результата - триггер считается сработавшим.
- `false` или `0` - триггер возвращает отрицательный результат, аналогично DG-логике для проверок.

Финальный `return true` можно не писать: если Lua-код дошел до конца без явного `return`, результат будет успешным. `return false` нельзя опускать в ветках, где нужно отменить или не подтвердить событие.

## Кодировка

World-файлы в проекте исторически лежат в KOI8-R. Если Lua-код содержит русский текст, команды или алиасы предметов, сохраняйте файл в той же кодировке, что и остальные world-файлы.

Для команд через `force` безопаснее использовать ASCII-команды:

```lua
mud.force(ctx.owner, "give all " .. ctx.actor.name)
```

Русский вариант тоже может работать, но он зависит от кодировки строки:

```lua
mud.force(ctx.owner, "дать все " .. ctx.actor.name)
```

Не используйте `всё` с буквой `ё`: команда `give all` распознает `all`, а русский разбор `all` в коде ожидает старый вариант `все`.

Не используйте символ `~` внутри Lua-кода. В world-файлах `~` завершает текстовый блок триггера, поэтому Lua-оператор `~=` может оборвать скрипт при загрузке. Для проверки "не равно" пишите так:

```lua
if not (value == nil) then
  -- ok
end
```

## Базовый шаблон

```lua
if ctx.owner == nil or not ctx.owner:isValid() then
  return false
end

if ctx.actor == nil or not ctx.actor:isValid() then
  return false
end

-- полезная работа
```

Старый явный вариант остается допустимым:

```lua
return function(ctx)
  -- Lua-код
end
```

Через короткие глобальные имена тот же шаблон можно писать так:

```lua
if tgOwner == nil or not tgOwner:isValid() then
  return false
end

if tgActor == nil or not tgActor:isValid() then
  return false
end

-- полезная работа
```

После `mud.wait(...)` всегда заново проверяйте персонажей и объекты через `:isValid()`: за время ожидания игрок мог уйти, моб мог умереть, объект могли удалить.

## Примеры

### Реплики с задержками

Пример моб-триггера с несколькими репликами и паузами:

```lua
if ctx.owner == nil or not ctx.owner:isValid() then
  return false
end

mud.wait(10)
ctx.owner:force("say привет")

mud.wait(2, "s")
ctx.owner:force("say пока")
```

`mud.wait(10)` ждет 10 игровых pulses. `mud.wait(2, "s")` ждет 2 реальных секунды.

### Загрузить предмет мобу и заставить его отдать игроку

Этот вариант нужен, когда важно сохранить обычное поведение команды `give`: сообщения игроку и комнате, проверки переносимого веса, `give_otrigger` и `receive_mtrigger`.

```lua
return function(ctx)
  if ctx.owner == nil or not ctx.owner:isValid() then
    return false
  end

  if ctx.actor == nil or not ctx.actor:isValid() then
    return false
  end

  local obj = mud.loadObjToChar(2210, ctx.owner)
  if obj then
    mud.force(ctx.owner, "give all " .. ctx.actor.name)
  end

  return true
end
```

Если у моба могут быть другие предметы, вместо `all` используйте alias конкретного предмета:

```lua
mud.force(ctx.owner, "give bow " .. ctx.actor.name)
```

Для русских alias строка должна быть в KOI8-R.

### Загрузить моба или предмет в комнату

```lua
return function(ctx)
  local room = ctx.room
  if room == nil then
    return false
  end

  local obj = mud.loadObj(2210, room)
  local mob = mud.loadMob(4020, room)

  if obj then
    room:echo("Что-то появляется на полу.")
  end

  return not (mob == nil)
end
```

То же самое можно писать через методы комнаты:

```lua
local obj = ctx.room:loadObj(2210)
local mob = ctx.room:loadMob(4020)
```

### Счетчик на владельце

`context` хранит значения в DG-переменных владельца триггера. Имена переменных нечувствительны к регистру, значения хранятся как строки.

```lua
return function(ctx)
  local count = tonumber(ctx.owner.context.visits or "0") or 0
  count = count + 1
  ctx.owner.context.visits = count

  if count == 1 then
    ctx.owner:force("say Вижу тебя впервые.")
  else
    ctx.owner:force("say Мы уже встречались.")
  end

  return true
end
```

Удаление переменной:

```lua
ctx.owner.context:delete("visits")
```

### Проверка случайности

```lua
return function(ctx)
  if mud.percent(25) then
    mud.echo("В комнате что-то шуршит.")
  end

  return true
end
```

## Контекст `ctx`

`ctx` передается в каждый Lua-триггер.

| Поле | Тип | Описание |
| --- | --- | --- |
| `ctx.trigger` | table | Данные текущего триггера. |
| `ctx.trigger.vnum` | number | VNUM триггера. |
| `ctx.trigger.rnum` | number | RNUM триггера. |
| `ctx.trigger.name` | string | Название триггера. |
| `ctx.trigger.attachType` | number | Тип привязки: mob/object/room в числовом виде. |
| `ctx.trigger.triggerType` | number | Битовая маска типа события. |
| `ctx.owner` | Char, Obj, Room или nil | Владелец триггера. |
| `ctx.actor` | Char или nil | Персонаж, вызвавший событие. |
| `ctx.victim` | Char или nil | Жертва события, если есть. |
| `ctx.object` | Obj или nil | Объект события, если есть. |
| `ctx.target` | Obj или nil | Второй предмет события act (DG `%target%`). |
| `ctx.room` | Room или nil | Комната владельца/события. |
| `ctx.command` | string | Команда для command-триггеров. |
| `ctx.argument` | string | Аргументы команды. |
| `ctx.speech` | string | Текст речи для speech-триггеров. |
| `ctx.direction` | string | Направление для move/door-событий. |
| `ctx.damageAmount` | number | Величина урона для damage-событий. |
| `ctx.damageType` | string | Тип урона строкой. |
| `ctx.amount` | number | Сумма взятки для bribe. |
| `ctx.spellId` | number | Номер заклинания для cast. |
| `ctx.spellName` | string | Название заклинания для cast. |
| `ctx.violent` | boolean | Для cast: заклинание враждебно владельцу триггера. |
| `ctx.round` | number | Номер раунда боя для fight и round_num моба, fight предмета и удара оружием. |
| `ctx.mode` | number | Для open и close: `1` — отпирание или запирание, `0` — открытие или закрытие. |
| `ctx.damageKind` | number | Для damage: вид урона — `0` магический, `1` физический, `2` яд, `3` чистый, `4` неопределённый. Те же числа, что в DG `%is_skill%`. |
| `ctx.hand` | string | Для удара оружием: `правая`, `левая` или `двуручное`. |
| `ctx.killList` | массив Char | Для kill: кого убил моб; только те, кто ещё в игре. |
| `ctx.where` | number | Дополнительное числовое поле события. |
| `ctx.time` | number | Дополнительное поле времени. |
| `ctx.timeDay` | number | Дополнительное поле времени суток. |

Не все поля заполнены во всех типах триггеров. Всегда проверяйте `nil`.

### Поля по событиям моба

Для событий, которые раньше работали только в DG:

| Событие | Поля `ctx` | DG-переменные | Результат |
| --- | --- | --- | --- |
| bribe (взятка) | `actor`, `amount` | `%actor%`, `%amount%` | не влияет |
| income, income_pc (моб пришёл в комнату) | `actor` — игрок в комнате или `nil`, `direction` — откуда пришёл | `%actor%`, `%direction%` | не влияет |
| act | `actor`, `victim`, `object`, `target`, `argument` | `%actor%`, `%victim%`, `%object%`, `%target%`, `%arg%` | не влияет |
| hitprcnt (здоровье ниже `narg` %) | `actor` — противник моба | `%actor%` | не влияет |
| start_fight (начало боя) | `actor` | `%actor%` | `false` или `0` — бой не начинается |
| round_num (раунд боя номер `narg`) | `actor` | `%actor%` | не влияет |
| cast (каст в моба) | `actor`, `spellId`, `spellName`, `violent` | `%actor%`, `%castnum%`, `%castname%`, `%violent%` | `false` или `0` — заклинание отменяется |
| timechange (смена часа) | `time`, `timeDay` | `%time%`, `%timeday%` | не влияет |

Событие hitprcnt приходит на каждый удар. Пока триггер выполняется или ждёт в `mud.wait`, повторно он не запускается.

`ctx.target`, как и `ctx.object`, после `mud.wait` указывает на тот же предмет, а если предмет за это время исчез — равен `nil`.

### Дополнительные поля остальных событий

| Событие | Поле `ctx` | DG-переменная |
| --- | --- | --- |
| fight и round_num моба, fight предмета, удар оружием | `round` | `%round%` (у round_num в DG нет) |
| open, close у предмета и комнаты | `mode` | `%mode%` |
| damage моба | `damageKind` | `%is_skill%` |
| удар оружием | `hand` | `%hand%` |
| kill моба | `killList` | `%list%` |

Один триггер может висеть сразу на «открыть» и «отпереть» (или «закрыть» и «запереть»); `ctx.mode` говорит, что именно произошло.

`ctx.killList` после `mud.wait` собирается заново: в нём остаются только те, кто ещё в игре.

Те же поля можно читать через короткие глобальные имена:

| Имя | Эквивалент |
| --- | --- |
| `tgTrigger` | `ctx.trigger` |
| `tgOwner` | `ctx.owner` |
| `tgActor` | `ctx.actor` |
| `tgVictim` | `ctx.victim` |
| `tgObject` | `ctx.object` |
| `tgTarget` | `ctx.target` |
| `tgRoom` | `ctx.room` |
| `tgCommand` | `ctx.command` |
| `tgArgument` | `ctx.argument` |
| `tgSpeech` | `ctx.speech` |
| `tgDirection` | `ctx.direction` |
| `tgDamageAmount` | `ctx.damageAmount` |
| `tgDamageType` | `ctx.damageType` |
| `tgAmount` | `ctx.amount` |
| `tgSpellId` | `ctx.spellId` |
| `tgSpellName` | `ctx.spellName` |
| `tgViolent` | `ctx.violent` |
| `tgRound` | `ctx.round` |
| `tgMode` | `ctx.mode` |
| `tgDamageKind` | `ctx.damageKind` |
| `tgHand` | `ctx.hand` |
| `tgKillList` | `ctx.killList` |
| `tgWhere` | `ctx.where` |
| `tgTime` | `ctx.time` |
| `tgTimeDay` | `ctx.timeDay` |

## Глобальный объект `mud`

### Логирование и случайность

| Вызов | Возврат | Описание |
| --- | --- | --- |
| `mud.log(message)` | bool | Пишет сообщение в script log с данными Lua-триггера. |
| `mud.syslog(message)` | bool | Пишет сообщение в общий системный лог, аналог DG `syslog`. Удобно для отладки того, что затрагивает не только скрипты, например создания подземелий. |
| `mud.random(limit)` | number | Случайное число от 1 до `limit`; при ошибке возвращает 0. Аналог DG `%random.N%`. |
| `mud.random(m, n)` | number | Случайное число от `m` до `n` включительно; при ошибке возвращает 0. Аналог DG `%number.range(m,n)%`. |
| `mud.roll(count, sides)` | number | Бросок `count` кубиков по `sides` граней. Ограничения: до 1000 кубиков и до 1000000 граней. |
| `mud.percent(chance)` | bool | Проверка процента от 1 до 100. |

### Поиск и счетчики

| Вызов | Возврат | Описание |
| --- | --- | --- |
| `mud.charByUid(uid)` | Char или nil | Находит персонажа по UID. |
| `mud.objById(id)` | Obj или nil | Находит объект по runtime id. |
| `mud.getUid(entity)` | string или nil | Возвращает типизированный UID персонажа, предмета или комнаты. Пригоден для передачи через `ctx.args` и `ctx.out`. |
| `mud.whatIs(uid)` | string или nil | Тип по UID: `char`, `obj` или `room`. Не проверяет, существует ли ещё сущность. |
| `mud.resolveUid(uid)` | Char, Obj, Room или nil | Восстанавливает представление сущности по UID; `nil`, если сущность уже удалена или UID неверный. |
| `mud.isChar(entity)` | bool | `true`, если `entity` — представление персонажа (моба или игрока). |
| `mud.isObj(entity)` | bool | `true`, если `entity` — представление предмета. |
| `mud.isRoom(entity)` | bool | `true`, если `entity` — представление комнаты. |
| `mud.findMob(vnum)` | Char или nil | Находит первого live-моба по VNUM. Lua-замена `calcuid ... mob`. |
| `mud.findObj(vnum)` | Obj или nil | Находит первый live-объект по VNUM. Lua-замена `calcuid ... obj`. |
| `mud.mobCount(vnum)` | number | Сколько мобов данного VNUM сейчас в мире. |
| `mud.objCount(vnum)` | number | Сколько объектов данного VNUM сейчас в мире. |
| `mud.world.curobjCount(vnum)` | number | DG-семантика `%world.curobjs%`: текущий count объекта, но для stable/unlimited timer объектов возвращает 0. |
| `mud.world.gameobjCount(vnum)` | number | DG-семантика `%world.gameobs%`/`%world.gameobjs%`: считает игровые экземпляры, для обычных takeable не-quest предметов учитывает parent-прототип. |
| `mud.world.maxobjCount(vnum)` | number | DG-семантика `%world.maxobj%`: MIW объекта, для unlimited возвращает `9999999`. |
| `mud.world.set(context, name, value)` | bool | Lua-only world-переменная в явном целочисленном context. Значения: string, number, boolean; string-значения приводятся к нижнему регистру. |
| `mud.world.get(context, name [, default])` | string или default/nil | Читает Lua-only world-переменную. При невалидном context/name возвращает nil. |
| `mud.world.delete(context, name)` | bool | Удаляет Lua-only world-переменную. |
| `mud.world.clearContext(context)` | bool | Удаляет все Lua-only world-переменные указанного ненулевого context. Context `0` отклоняется. |

`mud.getUid` возвращает строку с типизированным UID в формате DG: служебный символ типа плюс номер. Для комнат используется VNUM, а не RNUM. Не собирайте такой UID вручную — получайте его через `mud.getUid`. `mud.whatIs` определяет тип только по префиксу и не ищет сущность, поэтому тип сохраняется и после её удаления; `mud.resolveUid` ищет живую сущность и возвращает `nil`, если её уже нет. Это удобно для передачи сущностей через `ctx.args` и `ctx.out` в `mud.exec` и `mud.run`.

Для готового представления тип можно проверить без разбора UID: `mud.isChar(entity)`, `mud.isObj(entity)`, `mud.isRoom(entity)`. Эти проверки принимают только таблицы-представления; для UID-строки используйте `mud.whatIs`.

Lua-only world-переменные не используют DG `worlds_vars` и не видны из DG-триггеров. Context передается явно, `Trigger::context` не меняется:

```lua
local CTX = 2005

mud.world.set(CTX, "maze_ready", 1)

if mud.world.get(CTX, "maze_ready") == "1" then
  -- ...
end

mud.world.delete(CTX, "maze_ready")
```

DG-переменные Lua читает отдельной функцией:

| Функция | Возвращает | Описание |
|---|---|---|
| `mud.dg.get(context, name [, owner])` | string или nil | Без `owner` -- мировая DG-переменная (`worlds`). С `owner` (Char, Obj или Room) -- его DG-переменная (`global`, `remote`). Поиск строгий по паре имя:контекст, как в DG: к контексту `0` при промахе не откатывается. Имя без учета регистра. |

```lua
local CTX = 2005

-- мировая: в DG "context 2005", "worlds имя"
local value = mud.dg.get(CTX, "имя")

-- переменная комнаты триггера: в DG "context 2005", "global имя"
local owned = mud.dg.get(CTX, "имя", ctx.room)
```

### Комнаты, зоны, время и погода

| Вызов | Возврат | Описание |
| --- | --- | --- |
| `mud.room(vnum)` | Room или nil | Комната по VNUM. |
| `mud.zone(vnum)` | table или nil | Зона по VNUM. |
| `mud.createDungeon(vnum)` | number или nil | Создаёт копию зоны-подземелья, как DG `%world.createdungeon(vnum)%`. Возвращает VNUM копии; `nil`, если копию создать не удалось. |
| `mud.createDungeon({vnum1, vnum2, ...})` | table или nil | Комплекс из нескольких подземелий, как DG `%world.createdungeon(z1 z2 ...)%`: таблица VNUM копий в том же порядке или `nil`. |
| `mud.canLoadObj(vnum)` | bool | Можно ли загрузить предмет с учётом лимита в мире (MIW), как DG `%world.CanBeLoaded(vnum)%`. Предмет без лимита — `true`. Служебный прототип и несуществующий VNUM — `false` и строка в лог скрипта. |
| `mud.time()` | table | `{ hour, day, month, year }` (игровое время). |
| `mud.date(fmt [, ts])` | string или table | Реальное календарное время (безопасный аналог os.date). `mud.date("%j")` — день года строкой, `mud.date("*t")` — таблица {year,month,day,...,yday}, `mud.date("exact")` — DG-аналог `%date.exact%`, миллисекунды Unix epoch строкой. |
| `mud.weather()` | table | Данные погоды. |

Поля `mud.zone(vnum)`: `vnum`, `name`, `top`, `age`, `lifespan`, `resetMode`, `used`, `locked`, `underConstruction`,
`copyFrom`, `entrance`.

Подземелья и персонажи зоны:

| Поле или метод | Возврат | Описание |
| --- | --- | --- |
| `zone.copyFrom` | number | VNUM зоны-оригинала, если зона — копия-подземелье; `0` — обычная зона. DG `%world.isdungeon(z)%`. |
| `zone.entrance` | number | VNUM комнаты-входа в зону. DG `%world.zoneentrance(z)%`. |
| `zone:chars()` | table | Массив Char: игроки и чармисы в комнатах зоны. Мобы и бессмертные в инвизе не попадают. DG `%world.zonechar(z)%`. |
| `zone:recalc(remort, level, difficulty)` | bool | Пересчитывает мобов подземелья под группу, очищает комнаты зоны (игроки уходят в свою комнату постоя) и делает репоп. DG `%world.recalczone(z, remort, level, difficulty)%`. Только для созданного подземелья: у зоны с VNUM от 30000 без копии (`copyFrom == 0`) — `false`. |
| `zone:deleteDungeon()` | bool | Удаляет подземелье: зона снова свободна для новой копии. DG `%world.deletedungeon(z)%`. `false` для обычной зоны. |

`zone.copyFrom` и `zone.entrance` читаются при каждом обращении: после `zone:deleteDungeon()` то же
представление зоны покажет `copyFrom == 0`.

`zone:recalc` и `zone:deleteDungeon` отказывают (`false` и строка в лог скрипта), если владелец
триггера относится к этой зоне: стоит в ней (предмет — лежит в ней, у персонажа в ней или в
контейнере там) или носит номер этой зоны, где бы ни находился. Удаление подземелья забирает и
таких мобов и предметы, а вместе с ними исчез бы и выполняющийся триггер. Вызывайте эти методы из
триггера вне подземелья — например, из комнаты-распорядителя, как в зоне 2.

```lua
local copy = mud.createDungeon(207)
if copy then
  local zone = mud.zone(copy)
  zone:recalc(ctx.actor.remort, ctx.actor:level(), 1)
  ctx.room:wteleport(ctx.actor, zone.entrance)
end
```

Метод `zone:echo(message)` — сообщение всем бодрствующим игрокам в комнатах зоны, аналог DG `zoneecho`/`wzoneecho`/`mzoneecho`/`ozoneecho`. Возвращает `false` для пустого сообщения:

```lua
local zone = mud.zone(207)
if zone then
  zone:echo("Поторопитесь, подземелье вот-вот закроется!")
end
```

Для арифметики времени преобразуйте `mud.date("exact")` в число:

```lua
local t1 = tonumber(mud.date("exact"))
-- код
local elapsed = tonumber(mud.date("exact")) - t1
mud.log("время выполнения " .. elapsed .. " миллисекунд")
```

Поля `mud.weather()`: `temperature`, `pressure`, `change`, `sky`, `sunlight`, `moonDay`, `season`, `weatherType`, `rainlevel`, `snowlevel`, `icelevel`.

### Загрузка сущностей

| Вызов | Возврат | Описание |
| --- | --- | --- |
| `mud.loadObj(vnum, room)` | Obj или nil | Создает предмет и кладет его в комнату. `room` может быть VNUM комнаты или Room-объектом. |
| `mud.loadObjToChar(vnum, char)` | Obj или nil | Создает предмет и кладет его в инвентарь персонажа. Запускает load object trigger. |
| `mud.loadMob(vnum, room)` | Char или nil | Создает моба в комнате. `room` может быть VNUM комнаты или Room-объектом. |

### Действия

| Вызов | Возврат | Описание |
| --- | --- | --- |
| `mud.purge(entity)` | bool | Удаляет сущность через ее метод `purge`. PC удалить нельзя. Самопурж владельца триггера (mob/object) разрешён (аналогично DG). |
| `mud.damage(victim, amount, type)` | bool | Наносит урон. `type`: `nil`, `"physic"`, `"magic"`, `"poisonous"`. |
| `mud.castSpell(spell_name, target)` | bool | Скриптовый каст заклинания от имени владельца триггера; ближайший DG-аналог - `dgcast`. `target`: `nil`, строка поиска, Char, Obj или Room. |
| `mud.transfer(entity, room)` | bool | Перемещает Char или Obj в комнату. |
| `mud.force(char, command)` | bool | Заставляет персонажа выполнить команду. Цель должна быть в комнате владельца триггера. |
| `mud.echo(message)` | bool | Сообщение в комнату владельца триггера. |
| `mud.echoaround(actor, message)` | bool | Lua-аналог DG `echoaround`/`mechoaround`/`oechoaround`/`wechoaround`: сообщение всем SENDOK в комнате `actor` (по текущему местоположению актора), без отправки самому `actor` и без запуска ACT-триггеров. |
| `mud.exec(vnum, target [, args])` | started, out | Вызывает прикреплённый Lua-триггер и продолжает родителя. |
| `mud.run(vnum, target [, args])` | started, out при продолжении | Вызывает Lua-триггер. Ненулевой код дочернего завершает родителя с тем же кодом. |
| `mud.wait(...)` | yield | Приостанавливает Lua-триггер. |

`mud.force` запрещает внутренние mob script команды (`mload`, `mecho` и т.п.) и пропускает строку через обычный игровой command interpreter.

`mud.damage(victim, amount, nil)` работает как DG `mdamage` без третьего аргумента: просто снимает HP, показывает damage-сообщение и не начинает бой. Если указать тип урона (`"physic"`, `"magic"`, `"poisonous"`), Lua использует боевой `Damage::Process`, как DG `mdamage ... physic/magic/poisonous`; такой урон может запустить бой.

```lua
mud.damage(ctx.actor, mud.random(50), nil)       -- без боя, DG-style mdamage
mud.damage(ctx.actor, 20, "magic")              -- typed damage через Damage::Process
```

`mud.castSpell(spell_name, target)` возвращает `true`, если игровая `CallMagic`-логика дала эффект. Ближайший DG-аналог - `dgcast`, но это самостоятельный Lua API, а не точная обертка: строковая цель ищется как в обычном cast-поиске, а direct-цели Char/Obj/Room проверяются по target-флагам заклинания и расположению цели. Direct Obj-цель должна быть в инвентаре, экипировке или комнате кастера; для `locate object` передавайте строковую цель. Для room/object-триггеров без персонажа-кастера Lua создает временного системного кастера в комнате владельца.

`mud.echoaround(actor, message)` подходит для переноса DG `echoaround`/`mechoaround`/`oechoaround`/`wechoaround`, когда нужно показать текст вокруг персонажа без отдельного сообщения самому `actor`. Это простая рассылка сообщения, а не игровой `act`, поэтому `$n`/`$N` act-подстановки не раскрываются; для имени и окончаний собирайте строку явно через `actor.names.*`:

```lua
mud.echoaround(ctx.actor, ctx.actor.names.iname .. " вздрагивает" .. ctx.actor.names.g .. " и осматривается.")
```

Если нужен полный игровой `act` с victim/to-режимами, используйте `actor:act(..., { to = "room" })`.

Если DG-скрипт выбирал имя и окончание через лидера, в Lua берите лидера явно:

```lua
local actor = ctx.actor
local who = actor and (actor.leader or actor)
if who then
  mud.echoaround(actor, who.names.iname .. " осматривается" .. who.names.u .. ".")
end
```

## Привязка Lua-триггеров

Методы `target:attachTrigger(vnum)` и `target:detachTrigger(vnum)` работают с Lua-триггерами на NPC, предметах и комнатах. Тип прототипа должен соответствовать владельцу. Методы возвращают `true`, если изменили привязку. Повторное прикрепление, снятие отсутствующей привязки и попытка изменить DG-триггер возвращают `false`.

Снятие действует сразу для следующих событий и вызовов `exec` и `run`. Уже запущенный экземпляр дорабатывает, в том числе после `mud.wait`. После самоснятия можно явно завершить текущий вызов:

```lua
ctx.owner:detachTrigger(217)
return
```

Если повторно прикрепить тот же VNUM и вызвать `mud.run`, новый вызов начнётся независимо от старого. Оба могут завершиться со своими параметрами и результатами.

## Вызовы Lua-процедур через `mud.exec` и `mud.run`

Обе функции запускают отдельный экземпляр Lua-триггера, прикреплённого к указанному персонажу, предмету или комнате. В дочернем триггере `ctx.owner` обозначает цель вызова, `ctx.trigger` описывает сам дочерний триггер, а поля события (например, `actor` и `command`) наследуются от родителя.

`mud.exec` продолжает родителя при любом коде дочернего триггера. Первое возвращённое значение сообщает об успешном запуске. Второе даёт доступ к именованным результатам этого вызова. Ошибка поиска цели, языка триггера или параметров возвращает `false, nil`.

~~~lua
-- Родитель
local started, out = mud.exec(205, mud.room(203), {quest = 206, delta = 1})
if started then
  mud.log("Счётчик: " .. tostring(out.completed))
end

-- В отдельном триггере 205 на комнате 203
ctx.out.completed = tonumber(ctx.actor:getQuest(ctx.args.quest)) or 0
ctx.out.completed = ctx.out.completed + ctx.args.delta
ctx.actor:setQuest(ctx.args.quest, tostring(ctx.out.completed))
~~~

`ctx.args` содержит именованные параметры текущего запуска. В `mud.exec` и `mud.run` третий аргумент задаёт все параметры дочернего вызова. Если его опустить, дочерний получит пустой `ctx.args`. Чтобы передать поле дальше, укажите его явно, например `{quest = ctx.args.quest}`. Изменения в дочернем `ctx.args` локальны. Для передачи результата родителю пишите в `ctx.out`. Имена чувствительны к регистру, значения поддерживают строки, числа и boolean, присваивание `nil` удаляет поле. Для дополнительных сущностей используйте `mud.getUid(entity)` и восстанавливайте их через `mud.resolveUid(ctx.args.owner)`; тип можно проверить через `mud.whatIs`. Например:

```lua
-- Родитель
mud.exec(205, mud.room(203), { owner = mud.getUid(ctx.owner) })

-- Дочерний триггер
local owner = mud.resolveUid(ctx.args.owner)
if owner and mud.whatIs(ctx.args.owner) == "char" then
  -- owner -- представление персонажа
end
```

Обычные Lua-переменные `local` остаются локальными.

`mud.run` учитывает код дочернего. При `return false` или `return 0` родитель продолжает со следующей строки и получает `true, out`. При ненулевом коде (включая `true`, то есть 1) родитель немедленно завершается с этим кодом, в том числе внутри вложенной Lua-функции. Исходный код завершения триггера равен 1. После успешного `run` он равен коду дочернего до следующего `run` или явного `return`. Если запуск не удался, применяется текущий код родителя: при нуле `run` возвращает `false, nil`, при ненулевом коде завершает родителя.

Вызов выполняется синхронно до завершения дочернего или до его первого `mud.wait`. При ожидании `exec` сразу продолжает родителя, а `run` применяет текущий код дочернего. Дочерний продолжит работу самостоятельно. Родитель, сохранивший `out`, может прочитать новые значения после собственного ожидания. У каждого вызова отдельный `out`.

## `mud.wait`

Поддерживаемые формы:

```lua
mud.wait(10)          -- 10 pulses
mud.wait(2, "s")      -- 2 секунды
mud.wait(1, "t")      -- 1 mud-hour/tick
mud.wait("10 s")      -- 10 секунд
mud.wait("3 t")       -- 3 mud-hour/tick
mud.wait("until 7:30")
mud.wait("until 0730")
```

Ограничения:

- Нельзя использовать в death-триггерах мобов.
- Нельзя использовать в purge-триггерах объектов.
- Если владелец, объект или сам триггер удалены во время ожидания, продолжение отменяется.
- После ожидания поля `ctx` обновляются по текущему состоянию мира. `ctx.actor`/`ctx.victim` остаются live-view персонажей из события; если персонаж вышел из комнаты события, действия с ним вернут `false`/пустые значения без ошибки. `room:people()` и `room:objects()` возвращают live-view комнаты, без копирования списка в Lua.

## Char

Char - это Lua-view персонажа или моба. Все поля read-only.

### Поля

| Поле | Тип | Описание |
| --- | --- | --- |
| `ch.name` | string | Имя персонажа. |
| `ch.uid` | number | UID персонажа. |
| `ch.vnum` | number | VNUM моба; для PC возвращает 0. |
| `ch.hp` | number | Текущие хиты. |
| `ch.maxHp` | number | Максимальные хиты. |
| `ch.mana` | number | Текущее значение mana/mem queue. |
| `ch.move` | number | Очки движения. |
| `ch.room` | Room или nil | Текущая комната. |
| `ch.roomVnum` | number | VNUM текущей комнаты или 0. |
| `ch.leader` | Char или nil | Lua-аналог DG `%actor.leader%`: текущий лидер/master, если персонаж за кем-то следует. |
| `ch.names` | table | Read-only таблица имен, местоимений и окончаний для текстов. |
| `ch.isNpc` | bool | `true` для NPC. Это поле, не функция. |
| `ch.class` | number | Числовой ID класса, как DG `%actor.class%`. |
| `ch.roles` | table | Массив ролей моба (`{"kBoss", "kHealer"}`); у игрока и моба без ролей пустой. DG `%mob.role%`. |
| `ch.sex` | number | Пол персонажа как в DG `%actor.sex%`: `0` - нейтральный, `1` - мужской, `2` - женский. |
| `ch.context` | Context или nil | Переменные скрипта этого персонажа (любого, не только владельца триггера) в контексте текущего триггера. Аналог DG `remote <var> <uid>` и `%uid.var%`. `nil`, если у персонажа нет скрипта. |
| `ch.str`, `ch.dex`, `ch.int`, `ch.wis`, `ch.con`, `ch.cha` | number | Базовые характеристики, DG `%actor.str%` и т. д. |
| `ch.strAdd` … `ch.chaAdd` | number | Прибавки к характеристикам, DG `%actor.stradd%` и т. д. |
| `ch.realStr` … `ch.realCha` | number | Итоговые характеристики с прибавками, DG `%actor.realstr%` и т. д. |
| `ch.remort` | number | Число перевоплощений, DG `%actor.remort%`. |
| `ch.clan` | string или nil | Аббревиатура клана строчными буквами. Без клана (и у мобов) — `nil`, а не `0`, как в DG `%actor.clan%`: проверяйте `if ch.clan then`, а не сравнением с `"0"`. |
| `ch.clanRank` | number | Ранг в клане, 0 без клана. DG `%actor.clanrank%`. |
| `ch.religion` | number | 0 — язычник, 1 — христианин. DG `%actor.religion%`. |
| `ch.race` | number | Номер расы, DG `%actor.race%`. |
| `ch.align` | number | Склонность, DG `%actor.align%`. |
| `ch.rentable` | bool | `false`, если игроку сейчас нельзя на постой (после боя с игроком). У мобов всегда `true`. DG `%actor.rentable%`. |
| `ch.agressor` | number | VNUM комнаты, где игрок напал на другого игрока, или 0. DG `%actor.agressor%`. |
| `ch.isCharmice` | bool | Зачарованный последователь, DG `%actor.ischarmice%`. |
| `ch.isKiller`, `ch.isThief` | bool | Флаги игрока «убийца» и «вор», DG `%actor.iskiller%`, `%actor.isthief%`. |
| `ch.linkdrop` | bool | Игрок без соединения, DG `%actor.linkdrop%`. |
| `ch.hpAdd` | number | Прибавка к максимуму хитов, DG `%actor.hitpadd%`. |
| `ch.maxRemortSkill` | number | Предел умений по числу перевоплощений, DG `%actor.maxremortskill%`. |
| `ch.size` | number | Размер, DG `%actor.size%`. |

Поля `ch.names`: `name`, `iname`, `rname`, `dname`, `vname`, `tname`, `pname`, `UPname`, `UPiname`, `UPrname`, `UPdname`, `UPvname`, `UPtname`, `UPpname`, `m`, `s`, `e`, `g`, `u`, `w`, `q`, `y`, `a`, `r`, `x`, `h`. Они соответствуют одноименным DG-подстановкам персонажа, например `%actor.iname%` -> `actor.names.iname`, `%actor.UPiname%` -> `actor.names.UPiname`, `%actor.u%` -> `actor.names.u`.

DG `%actor.fighting%` в Lua — `actor:enemy()`, `%actor.uniq%` — `actor.uid` (у игрока).

Методы с именем умения, заклинания, апплая или флага при неизвестном имени возвращают `nil`
(`spellTemp` — `false`) и пишут причину в лог скрипта.

### Методы

| Метод | Возврат | Описание |
| --- | --- | --- |
| `ch:isValid()` | bool | Проверяет, что персонаж еще существует и не purged. |
| `ch:isPc()` | bool | `true` для игрока. |
| `ch:isImmortal()` | bool | `true` для имма. |
| `ch:level()` | number | Реальный уровень. |
| `ch:position([pos])` | number | Без аргумента — текущая позиция числом. С аргументом — ставит позицию, как DG `%actor.position(N)%`: значение ограничивается допустимым диапазоном, всадника спешивают, бессмертным позицию не меняют. Возвращает итоговую позицию. |
| `ch:setHp(value)` | bool | Ставит текущие хиты, не ниже 1. DG `%actor.hitp(N)%`; для `+N`/`-N` пишите `ch:setHp(ch.hp + N)`. |
| `ch:setMove(value)` | bool | Ставит очки движения, не ниже 0. DG `%actor.move(N)%`. |
| `ch:exp([delta])` | number | Без аргумента — текущий опыт. С ненулевой `delta` начисляет или снимает опыт, как DG `%actor.exp(+N)%`/`%actor.exp(-N)%`, и пишет изменение в лог. Возвращает итоговый опыт. |
| `ch:hasAffect(name)` | bool | Стоит ли у персонажа флаг аффекта `name` (например, `kBlind`). Смотрит флаг, а не список аффектов, поэтому видит и флаги от предметов; аналог DG `affectedby` — `ch:affectedBy`. Неизвестное имя — `false`. |
| `ch:addAffect{...}` | bool | Накладывает аффект, аналог DG `dgaffect` (см. «Аффекты» ниже). |
| `ch:removeAffect(name)` | bool | Снимает аффект типа `name`; `true`, если он был. DG `dgaffect <цель> <аффект> 0 0`. |
| `ch:removeApply(name)` | bool | Снимает прибавку из триггера к апплаю `name` (например, `kStr`), другие прибавки не трогает; `true`, если она была. DG `dgaffect <цель> <апплай> 0 0`. |
| `ch:affectedBy(name)` | bool или nil | Есть ли у персонажа аффект типа `name`. DG `%actor.affectedby(name)%`. Неизвестное имя — `nil`. |
| `ch:affectModifier(affect, apply)` | number или nil | Прибавка к апплаю `apply` у аффекта `affect`, 0 без аффекта. DG `%actor.affectedby(affect,apply)%`. Неизвестное имя — `nil`. |
| `ch:applyValue(apply)` | number или nil | Сумма прибавок к апплаю `apply` (например, `kStr` или `сила`) по всем аффектам. DG `%actor.applyvalue(...)%`. |
| `ch:statistic(n)` | number или nil | Счётчик статистики номер `n` (смерти, победы на арене и т. п.), DG `%actor.getstat(n)%`. |
| `ch:hasMobFlag(name)` | bool или nil | Есть ли у моба флаг `name` (например, `kAgressive`); у игрока `false`. DG `%actor.mobflag(...)%`. |
| `ch:hasRole(name)` | bool или nil | Есть ли у моба роль `name` (`kBoss`, `kTrash`, `kTank`, `kMeleeDmg`, `kArcher`, `kRogue`, `kMageDmg`, `kMageBuff`, `kHealer`, `kFighterMage`, `kMageFighter`); у игрока `false`. Неизвестное имя — `nil` и строка в лог скрипта. DG `%mob.role%`. |
| `ch:group()` | table | Список Char группы: лидер первым, затем члены группы. Не в группе — пустой список. DG `%actor.group%`. |
| `ch:inventory()` | table | Список Obj в инвентаре, DG `%actor.objs%`. Это снимок: предметы можно отдавать и удалять прямо в цикле обхода. |
| `ch:dispel()` | bool | Снимает всё, что снимает магия; аффекты от надетых вещей и привязка призванного остаются. `true`, если что-то снялось. DG `%actor.dispel%`, но без сообщения «Вы словно заново родились!» — текст выводите сами. |
| `ch:canSee(target)` | bool | Видит ли `ch` другого персонажа. |
| `ch:enemy()` | Char или nil | Текущий противник. |
| `ch:gold()` | number | Возвращает наличные деньги персонажа. |
| `ch:gold(delta)` | number | Изменяет наличные на `delta` и возвращает итоговое значение. Положительное значение добавляет, отрицательное снимает. Заменяет DG `mgold` и `%actor.gold(+amount)%`. |
| `ch:currency(id [, delta])` | number или nil | Сколько валюты `id` на руках (`id` — текстовый идентификатор валюты, например `kKuna`, регистр не важен). С ненулевой `delta` начисляет или снимает валюту, как DG `%actor.AddCurrency(id, N)%`, и пишет изменение игрока в денежный лог. Для неизвестной валюты возвращает `nil`. Аналог DG `%actor.Currency(id)%`. |
| `ch:teleport(room)` | bool | Перемещает персонажа в комнату. |
| `ch:equipment(pos)` | Obj или nil | Предмет в слоте экипировки `pos`, как DG `%actor.eq(pos)%`. |
| `ch:eq(pos)` | Obj или nil | Короткий алиас для `ch:equipment(pos)`. |
| `ch:haveObj(vnum_or_name)` / `ch:haveobj(...)` | Obj или nil | Lua-аналог DG `%self.haveobj(...)%`: ищет предмет только в инвентаре. Число ищется как VNUM, строка - как видимое имя. |
| `ch:lag(value)` | bool | Ставит battle lag, как DG `%actor.lag(value)%`. |
| `ch:lag(10, "p")` | bool | Ставит wait state в пульсах, эквивалент DG `%actor.lag(10p)%`. |
| `ch:skill(skill_id)` | number | Возвращает значение skill. |
| `ch:skill(skill_id, value)` | number | Устанавливает skill и возвращает значение. |
| `ch:skillTurn(skill_id_or_name, true/false)` | bool | Включает или снимает умение по аналогии с DG `skillturn`: при включении ставит 5, при снятии ставит 0. Также принимает `"set"`/`"clear"`. |
| `ch:spellTurn(spell_id_or_name, true/false)` | bool | Включает или снимает знание заклинания по аналогии с DG `spellturn`. Также принимает `"set"`/`"clear"`. |
| `ch:skillAdd(skill, delta)` | number или nil | Прибавляет к умению `delta` (может быть отрицательной), результат не ниже 1 и не выше общего потолка умения (одинаков для всех, например 1000), а не `ch:maxSkill(...)` персонажа. Возвращает новое значение. DG `mskilladd`. Чтобы не пустить выше предела персонажа, ограничьте сами: `math.min(ch:maxSkill(s) - ch:skill(s), delta)`. |
| `ch:maxSkill(skill)` | number или nil | Предел умения для персонажа, DG `%actor.maxskill(...)%`. |
| `ch:spellTemp(spell, seconds)` | bool | Даёт заклинание на `seconds` секунд, если оно доступно персонажу. DG `mspellturntemp`. |
| `ch:spellType(spell)` | number или nil | Битовая маска знания заклинания, как DG `%actor.spelltype(...)%`; 0 — не знает. |
| `ch:spellCount(spell)` | number или nil | Сколько заклинаний заучено, DG `%actor.spellcount(...)%`. |
| `ch:canGetSkill(skill_id_or_name)` | bool | Проверяет, может ли персонаж получить skill с учетом класса, уровня и ремортов. |
| `ch:canGetSpell(spell_id_or_name)` | bool | Проверяет, может ли персонаж получить spell с учетом класса, уровня и ремортов. |
| `ch:feat(feat_id)` | bool | Проверяет feat. |
| `ch:feat(feat_id, true/false)` | bool | Устанавливает или снимает feat. |
| `ch:attachTrigger(vnum)` | bool | Прикрепляет mob trigger; работает только для NPC. |
| `ch:detachTrigger(vnum)` | bool | Снимает trigger; работает только для NPC. |
| `ch:send(message)` | bool | Отправляет сообщение персонажу с descriptor. |
| `ch:force(command)` | bool | Заставляет персонажа выполнить команду. |
| `ch:rewardDailyQuest(id)` | bool | Запускает выдачу награды daily quest по id; Lua-аналог DG `%actor.questbodrich(id)%`. Если `ch` - charmice, награда оформляется на его мастера. |
| `ch:hasQuest(id)` | bool | Lua-аналог DG `%actor.quested(id)%`: проверяет наличие quested-записи. |
| `ch:getQuest(id)` | string | Lua-аналог DG `%actor.getquest(id)%`: возвращает текст quested-записи или пустую строку. |
| `ch:setQuest(id, text)` | bool | Lua-аналог DG `%actor.setquest(id text)%`: сохраняет quested-запись. Работает по тем же правилам, что DG: только для игроков, не для иммов. |
| `ch:unsetQuest(id)` | bool | Lua-аналог DG `%actor.unsetquest(id)%`: удаляет quested-запись. |
| `ch:act(message, options)` | bool | Вызывает игровой `act`. |
| `ch:purge()` | bool | Удаляет NPC. PC удалить нельзя. Самопурж владельца триггера (текущий `ctx.owner`, если это NPC) разрешён — работает как в DG-триггерах (скрипт останавливается). |

`ch:skillTurn(...)`, `ch:spellTurn(...)`, `ch:skillAdd(...)` и `ch:spellTemp(...)` не отправляют персонажу сообщения, но каждое изменение пишут в системный лог (имя персонажа, vnum триггера, было и стало), как `ch:exp` и `ch:currency`. Если нужно видимое сообщение, делайте его явно через `ch:send(...)` или `ch:act(...)`.

Пример `act`:

```lua
ctx.owner:act("$n смотрит на $N3.", {
  victim = ctx.actor,
  to = "room",
  hideInvisible = true
})
```

`options.to`: `"room"`, `"char"`, `"victim"`, `"notvictim"`.

### Аффекты

```lua
ch:addAffect{ apply = "kStr", value = 2, duration = 5 }   -- dgaffect %actor% сила 2 5
ch:addAffect{ affect = "kBlind", duration = 3 }           -- dgaffect %actor% слепота 0 3
ch:addAffect{ apply = "kExpBonus", value = 3, duration = 20, flags = {} }   -- dgaffect ... *множитель 3 20 0
ch:removeApply("kStr")                                    -- dgaffect %actor% сила 0 0
ch:removeAffect("kBlind")                                 -- dgaffect %actor% слепота 0 0
```

Поля `addAffect`:

- `affect` или `apply` — ровно одно из двух. `affect` — именной аффект; `apply` — прибавка к
  параметру, она вешается аффектом «чары» (`kWitchery`), как у `dgaffect`.
- `value` — прибавка, целое; обязательно для `apply`.
- `duration` — целое больше нуля, в тех же единицах, что у `dgaffect`: у аффекта, тикающего
  пульсами в бою (`kAfPulsedec` и `kAfBattledec`), — раунды; только пульсами — пульсы; у
  остальных — как обычная длительность `dgaffect`.
- `flags` — необязательный список флагов. Без него все флаги берутся из `affects.xml`. Со
  списком из `affects.xml` берутся все флаги, кроме тех, что триггер задаёт сам: `kAfBattledec`,
  `kAfPulsedec`, `kAfSameTime`, `kAfDeadkeep` (как тикает), `kAfDispellable`, `kAfCurable`
  (чем снимается), `kAfBuff`, `kAfDebuff` (природа). Пустой список `{}` — «без этих флагов»,
  как явный `0` у `dgaffect`: так награду нельзя снять магией. Числовые флаги DG (`2`, `4`)
  в Lua не пишутся — только имена.

Имена аффектов, апплаев и флагов — id (`kBlind`, `kStr`, `kAfBuff`). Аффекты и апплаи можно
писать и по-русски, как в DG: `слепота`, `мантия.теней`, `сила`, `макс.жизнь`.

При неизвестном имени, недопустимом флаге или неверных полях метод ничего не делает,
возвращает `false` (`nil` у `affectedBy` и `affectModifier`) и пишет причину в лог скрипта.

## Obj

Obj - Lua-view объекта. Все поля read-only.

### Поля

| Поле | Тип | Описание |
| --- | --- | --- |
| `obj.name` | string | Short description объекта. |
| `obj.names` | table | Read-only таблица имен объекта: `name` - aliases как DG `%object.name%`; `iname`, `rname`, `dname`, `vname`, `tname`, `pname` - падежные имена. |
| `obj.iname`, `obj.rname`, `obj.dname`, `obj.vname`, `obj.tname`, `obj.pname` | string | Прямые алиасы к `obj.names.*`, например Lua-аналог DG `%object.iname%` - `object.iname`. |
| `obj.id` | number | Runtime id объекта. |
| `obj.vnum` | number | VNUM объекта. |
| `obj.roomVnum` | number | VNUM комнаты, если объект лежит в комнате; иначе 0. |
| `obj.room` | Room или nil | Комната объекта, если он лежит в комнате. |
| `obj.carriedBy` | Char или nil | Кто несет объект. |
| `obj.wornBy` | Char или nil | На ком надет объект. |
| `obj.container` | Obj или nil | Контейнер, в котором лежит объект. |
| `obj.timer` | number | Таймер объекта. |
| `obj.type` | number | Тип предмета числом (`EObjType`), как DG `%obj.type%`. |
| `obj.context` | Context или nil | Переменные скрипта этого объекта в контексте текущего триггера. Те же DG global-переменные, что доступны объектным триггерам. |

### Методы

| Метод | Возврат | Описание |
| --- | --- | --- |
| `obj:isValid()` | bool | Проверяет, что объект еще существует и не extracted. |
| `obj:purge()` | bool | Удаляет объект из мира. Самопурж владельца триггера (если `ctx.owner` — объект) разрешён. |
| `obj:value(KEY)` | number или nil | Значение предмета по имени ключа, как DG `%obj.value(KEY)%`. Незаданный ключ — `0`; `nil`, если ключ неизвестен или у типа предмета его нет. Ключи по типам — в [OBJ_VALUES_RU.md](OBJ_VALUES_RU.md). |
| `obj:setValue(KEY, value)` | bool | Ставит значение, `0` убирает ключ. `false`, если ключ неизвестен или у типа предмета его нет. |
| `obj:movetoRoom(room)` | bool | Перемещает объект в комнату. |
| `obj:giveTo(char)` | bool | Тихо кладет объект в инвентарь персонажа. Не показывает `give`-сообщения. |
| `obj:putInto(container)` | bool | Перекладывает предмет в контейнер, как DG `%obj.put(контейнер)%`. Возвращает `false`, если `container` не контейнер, если это сам предмет или контейнер лежит внутри предмета. |
| `obj:transform(vnum)` | bool | Предмет принимает форму прототипа `vnum`, как DG `otransform`. Предмет остаётся тем же: его id, место, содержимое и прикреплённые триггеры сохраняются, поэтому триггер, вызвавший `transform`, продолжает работу. Надетый предмет переодевается, чтобы применились свойства новой формы. Возвращает `false` для несуществующего или служебного прототипа. |
| `obj:owner([owner])` | number | Без аргумента — uid владельца, `0` — владельца нет. С аргументом ставит владельца: персонажа или uid, `0` снимает. Аналог DG `%obj.owner%`/`%obj.owner(uid)%`. |
| `obj:contains(vnum_or_name)` | Obj или nil | Ищет предмет только в непосредственном содержимом объекта. Число ищется как VNUM, строка - по aliases. |
| `obj:attachTrigger(vnum)` | bool | Прикрепляет object trigger. |
| `obj:detachTrigger(vnum)` | bool | Снимает object trigger. |

Важно: `obj:giveTo(char)` не равен игровой команде `give`. Если нужны обычные сообщения и give/receive-триггеры, загрузите объект в инвентарь моба и используйте `mud.force(mob, "give ...")`.

DG-паттерн `%LoadedUid.setvalue(...)%` после `oload` переносится через объект, который вернул `loadObj`:

```lua
local book = ctx.room:loadObj(11026)
if book then
  book:setValue("BOOK_KIND", 1)
  book:setValue("BOOK_CONTENT", skill_id)
end
```

## Room

Room - Lua-view комнаты. Все поля read-only.

После `mud.wait` уже полученный Room продолжает указывать на ту же комнату, даже если за время ожидания прошла переиндексация комнат (например, при перезагрузке зоны). Если комнаты к этому моменту уже нет, обращения к view ведут себя как с несуществующей комнатой.

### Поля

| Поле | Тип | Описание |
| --- | --- | --- |
| `room.vnum` | number | VNUM комнаты. |
| `room.name` | string | Название комнаты. |
| `room.context` | Context или nil | Переменные скрипта этой комнаты в контексте текущего триггера. Те же DG global-переменные, что доступны комнатным триггерам. |

### Методы

| Метод | Возврат | Описание |
| --- | --- | --- |
| `room:echo(message)` | bool | Сообщение в комнату. Работает для любой комнаты, в том числе `mud.room(vnum)`. |
| `room:hasFlag(name)` | bool или nil | Есть ли у комнаты флаг `name`. Имена те же, что в OLC и DG `%room.flag(...)%`: `"мирная"`, `"нет магии"`, `"нельзя атаковать"`, `"темная"`. Имя пишется целиком, сокращения не принимаются. Неизвестное имя — `nil` и строка в лог скрипта. |
| `room:people()` | live-view | Текущий список Char в комнате, индексация с 1, поддерживает `ipairs`. |
| `room:objects()` | live-view | Текущий список Obj в комнате, индексация с 1, поддерживает `ipairs`. |
| `room:wteleport(target, room)` | bool | Lua-аналог DG `wteleport`: переносит `target` из этой комнаты в указанную комнату с DG-обвязкой для charmice/лошадей, look и greet-триггеров. `target`: Char, `"all"` или `"allchar"`. |
| `room:exit(direction)` | Room или nil | Комната по направлению. `direction` может быть числом или строкой. |
| `room:setExit(direction, options)` | bool | Создает или изменяет выход. `options`: `flags`, `toRoom`, `description`, `key`, `name`, `lock`. `flags` задаются как в DG `wdoor ... flags`. `toRoom` можно передать числом-VNUM или Lua-объектом `Room`; если целевая комната не существует, метод вернет `false`. |
| `room:purgeExit(direction)` | bool | Удаляет выход в направлении, как DG `wdoor ... purge`. |
| `room:loadObj(vnum)` | Obj или nil | Создает объект в комнате. |
| `room:loadMob(vnum)` | Char или nil | Создает моба в комнате. |
| `room:attachTrigger(vnum)` | bool | Прикрепляет room trigger. |
| `room:detachTrigger(vnum)` | bool | Снимает room trigger. |

## Context

`context` есть у Char, Obj и Room: `ctx.owner.context`, `ctx.actor.context`, `ctx.object.context`,
`mud.charByUid(uid).context`, `mud.objById(id).context`, `mud.room(vnum).context`.
Это переменные скрипта этой сущности в контексте текущего триггера — те же DG global-переменные,
которые видят DG-триггеры этой сущности. Через `ctx.actor.context` переносится и DG
`remote <var> <uid>` — запись переменной другому персонажу. Для объектного и комнатного
владельца триггера доступен тот же `ctx.owner.context`.

```lua
-- DG: remote quest_step %actor%
ctx.actor.context.quest_step = 2
```

```lua
ctx.owner.context.foo = "bar"
ctx.owner.context.count = 10
ctx.owner.context.enabled = true

local value = ctx.owner.context.foo
local fallback = ctx.owner.context:get("missing", "default")
ctx.owner.context:delete("foo")
```

Допустимые типы значений: string, number, boolean. Таблицы и функции сохранять нельзя.

## Практические замечания

- Проверяйте `nil` и `:isValid()` перед использованием `ctx.actor`, `ctx.victim`, `ctx.object`.
- После `mud.wait` проверки нужно повторить.
- Самопурж владельца триггера (`ctx.owner:purge()` или `mud.purge(ctx.owner)`) разрешён для NPC и объектов — триггер останавливается (как в DG). После пуржа не выполняйте код, который обращается к `ctx.owner`.
- Для команд через `force` предпочитайте ASCII-команды (`give`, `say`, `look`) и ASCII-служебные слова (`all`), если нет явной необходимости в русском alias.
- Lua `force` передает строку только в обычный игровой command interpreter и не исполняет DG-команды. Для бывших DG-команд используйте Lua API: например `mgold actor 2000` переносится как `ctx.actor:gold(2000)`.
- `mud.loadObjToChar` кладет объект в инвентарь без видимых сообщений. Чтобы игроки увидели передачу, используйте затем обычную команду через `force`.
- `mud.damage(victim, amount, nil)` повторяет DG `mdamage` без типа и не начинает бой.
- `mud.damage(victim, amount, "physic"|"magic"|"poisonous")` атакует от имени владельца триггера, если он валиден; иначе от имени самой жертвы. Атакующий и жертва должны быть в одной комнате; такой урон может начать бой.
- `mud.transfer` вызывает `teleport` для Char и `moveToRoom` для Obj.
- Lua-view read-only: нельзя писать `ctx.actor.hp = 10` или `obj.timer = 0`.

### Перенос некоторых DG-команд

`osend`/`wsend` в Lua обычно заменяются прямой отправкой известному персонажу:

```lua
ctx.actor:send("Текст сообщения.")
```

Lua не запускает DG `sub_write` для `$n`/`%actor.name%` внутри строки, поэтому подстановки собираются явно через Lua API:

```lua
local n = ctx.actor.names
ctx.actor:send(n.UPiname .. " кивает" .. n.g .. ".")
```

DG `at <комната> <команда>` (и `mat`, `wat`, `oat`, `%at%`) в Lua не нужен: комнату берут через
`mud.room(vnum)` и вызывают её метод или метод нужной сущности:

| DG | Lua |
| --- | --- |
| `at 3001 load mob 30010` | `mud.room(3001):loadMob(30010)` |
| `at 3001 load obj 30011` | `mud.room(3001):loadObj(30011)` |
| `at 3001 echo Гремит гром.` | `mud.room(3001):echo("Гремит гром.")` |
| `at 3001 echoaround %actor% ...` | `mud.echoaround(actor, "...")` — пишет в комнату, где актёр сейчас |
| `at 3001 purge %obj%` | `obj:purge()` / `ch:purge()` |
| `at 3001 send %actor% ...` | `actor:send("...")` |
| `at 3001 teleport ...` | `mud.room(3001):wteleport(target, room)` |
| `at 3001 door ...` | `mud.room(3001):setExit(...)` / `:purgeExit(...)` |

```lua
local room = mud.room(3001)
if room then
  room:echo("Где-то вдали гремит гром.")
  room:loadMob(30010)
end
```

`wteleport <target> <room>` покрывается методом комнаты:

```lua
ctx.room:wteleport(ctx.actor, 3001)
ctx.room:wteleport("all", 3001)
ctx.room:wteleport("allchar", 3001)
```

`room:wteleport` повторяет DG-обвязку `wteleport`: для одиночной цели переносит charmice владельца, учитывает лошадь, вызывает `look` и greet-триггеры; для `"all"` переносит всех из source-room; для `"allchar"` переносит игроков и charmice.

Если нужна простая техническая перестановка без DG-обвязки, используйте `ch:teleport(room)` или `mud.transfer(ch, room)`:

```lua
ctx.actor:teleport(3001)
```
