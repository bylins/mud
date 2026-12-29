# Значения предметов: именованные ключи

Раньше у предмета было четыре безымянных числа `val0`..`val3`, и что значит каждое — зависело от
типа: у оружия `val1` — число бросков кубика, у контейнера — флаги, у руны в `val0` были упакованы
сразу задержка и уровень. Теперь каждое значение — отдельный ключ с именем (issue #4489).

Ключей у предмета ровно столько, сколько задано: незаданный ключ читается как `0`. Ключи, чуждые
типу предмета, не хранятся — при смене типа в OLC значения старого типа стираются, а на загрузке
мира выбрасываются с записью в лог («means nothing for its type and is dropped»).

## Ключи по типам

Имена ключей регистр не различают: `dice_count` и `DICE_COUNT` — одно и то же.

| Тип | Ключи |
| --- | --- |
| свет (1) | `BURN_HOURS` — часов горения: 0 — погас, -1 — вечный |
| свиток, жезл, посох (2, 3, 4) | `SPELL1_NUM`, `SPELL2_NUM`, `SPELL3_NUM` — заклинания; `MAKER_SKILL`, `MAKER_STAT` — умение и характеристика создателя; `MAX_CHARGES`, `CUR_CHARGES` — заряды |
| оружие (5) | `DICE_COUNT`, `DICE_SIDES` — кубики урона; `ATTACK_TYPE` — тип удара |
| доспех (9, 29, 30, 31) | `ARMOR_CLASS` — изменяет АС; `ARMOUR` — изменяет броню |
| зелье (10) | см. «Питьё» ниже |
| контейнер (15) | `CARRY_WEIGHT` — вместимый вес; `CONTAINER_FLAGS` — флаги (1 закрываем, 2 нельзя взломать, 4 закрыт, 8 заперт, 16 замок сломан); `KEY_VNUM` — ключ, -1 — без ключа; `LOCK_DIFFICULTY` — сложность замка 0..1000. Сам движок ставит `CORPSE`, `CORPSE_MOB_VNUM` (трупы) и `PURSE_OWNER` (кошельки) |
| записка (16), ловушка (14) | ключей нет |
| сосуд (17), фонтан (23) | `LIQUID_CAPACITY`, `LIQUID_CURRENT`, `LIQUID_TYPE` и остальное из «Питья» |
| пища (19) | `FOOD_FULLNESS` — насыщает, часов; `LIQUID_TIMER`, `LIQUID_POISON` — порча и яд |
| деньги (20) | `MONEY_AMOUNT` — сумма; `CURRENCY` — внум валюты из `cfg/economics/currencies.xml` |
| книга (24) | `BOOK_KIND` — тип (0 заклинание, 1 умение, 2 улучшение умения, 3 рецепт, 4 способность); `BOOK_CONTENT` — что изучается; `BOOK_LEVEL` — уровень изучения (у улучшения — прибавка); `BOOK_SKILL_CAP` — предел умения |
| колчан (35), стрела (34) | `SPELL1_NUM` — заклинание; `ARROW_CAPACITY`, `ARROW_COUNT`, `ARROW_CHARGES` |
| бинт (28) | `BANDAGE_HEAL` — хитов в секунду |
| улучшение (32) | `ENCHANT_WEIGHT` — изменяет вес |
| руна и прочие магингредиенты (25) | `INGREDIENT_DELAY` — лаг применения, сек; `INGREDIENT_LEVEL` — уровень + морт; `INGREDIENT_PROTO` — прототип, за который идёт в рецептах; `INGREDIENT_USES` — число использований. Движок ставит `INGREDIENT_LAST_USE` |
| ингредиент im (26) | `COMPONENT_CLASS` — класс (0 росль, 1 живь, 2 твердь). Экземпляру движок ставит `COMPONENT_POWER`, `COMPONENT_TYPE`, `COMPONENT_MOB_VNUM` |
| материал для крафта (27) | `CRAFT_LEVEL` — уровень игрока + морт×2; `INGREDIENT_PROTO`; `CRAFT_STRENGTH` — сила 0..1000; `CRAFT_GRADE` — условный уровень 0..100 |

Питьё (зелье, сосуд, фонтан): `SPELL1_NUM`..`SPELL3_NUM` и `POTION_SPELL1_LVL`..`POTION_SPELL3_LVL`,
`POTION_PROTO_VNUM`, `POTION_POTENCY`, `POTION_BREW_ROLL`, `MAKER_SKILL`, `MAKER_STAT`,
`LIQUID_TIMER`, `LIQUID_POISON`, `LIQUID_CAPACITY`, `LIQUID_CURRENT`, `LIQUID_TYPE`.

У остальных типов ключей пока нет.

## В триггерах DG

```
%obj.value(DICE_COUNT)%          * значение; 0, если не задано
%obj.setvalue(DICE_COUNT 4)%     * поставить; 0 -- убрать
```

Чтение ключа, которого у типа нет, даёт пустую строку, а запись в него — ошибку в логе. Прежние
`%obj.val0%`..`%obj.val3%`, `%obj.valN(x)%` и команда `osetval` убраны.

Свои данные в значениях предмета не храните: для этого есть `savevar`/`loadvar`
(см. [DG_SAVED_VARS_RU.md](DG_SAVED_VARS_RU.md)).

## В Lua

```lua
local dice = obj:value("DICE_COUNT")   -- число или nil, если у типа нет такого ключа
obj:setValue("DICE_COUNT", 4)          -- true; false -- неизвестный ключ или чужой типу
```

## В OLC

Пункт `O` редактора предметов показывает ключи типа предмета; `0` убирает значение. У зелий,
сосудов и фонтанов, у свитков, жезлов и посохов — свои меню, как прежде.

## В админ-API

`get_object` отдаёт `values` — заданные ключи, `{"DICE_COUNT": 4}`, — и `value_keys` — все ключи
типа. `update_object` принимает `values` в том же виде; `0` или `null` убирает ключ. Подробнее — в
[ADMIN_API_RU.md](ADMIN_API_RU.md).
