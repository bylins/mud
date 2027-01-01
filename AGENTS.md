# AGENTS.md

Этот файл -- инструкция для ассистентов (Claude Code, Codex и других), которые работают с кодом
этого репозитория, и для людей, которые с ними работают. Claude подключает его через `CLAUDE.md`,
Codex читает `AGENTS.md` сам. Текст один, правьте его здесь.

Прочитайте вместе с ним [CONTRIBUTING.md](CONTRIBUTING.md): там правила кода, и они обязательны.
Инструкции под отдельные задачи лежат в `.claude/skills/*/SKILL.md` -- это обычный markdown,
читайте нужный, даже если ваш ассистент не Claude:

| skill | когда |
|---|---|
| `bylins-world-convert` | билдер прислал зону в старом формате, перевести в YAML |
| `bylins-zone-edit` | правка зон на живом сервере через веб-панель |
| `bylins-patch-coverage` | правка в `src/**` готова -- замерить покрытие измененных строк тестами |
| `bylins-readable-comments` | пишете или правите комментарии в коде |

## Project Overview

This is **Bylins MUD** - a Russian-language Multi-User Dungeon game server based on CircleMUD/DikuMUD. The codebase is ~272K lines of C++20 code with extensive Russian comments and variable names. It implements a complete multiplayer text-based RPG with combat, magic, crafting, quests, and scripting systems.

## Versioning Policy

The engine is named **BRusMUD** and carries an explicit four-part version **`major.minor.patch.release`** (e.g. `0.2.27.13260`), shown by the in-game `version` command and in the boot log.

- **major.minor.patch** are declared explicitly in the repo-root **`VERSION.txt`** file — the single source of truth.
- **release** (the 4th number) is generated automatically at build time from the git commit count (`git rev-list --count HEAD`, via `tools/meson/generate_version.py`). It is never stored in the tree and never edited by hand — it advances on its own with every commit.

### Who changes `VERSION.txt`

**An assistant (Claude, Codex or any other) never edits `VERSION.txt`.** The version is changed by hand, by whoever needs it, in a dedicated branch — never as part of a fix, feature, or merge. Bumping it in ordinary branches made the file conflict in nearly every PR. Only the `VERSION.txt` file changes for a bump; `release` and the build-date stamp update themselves on the next build.

## Build Commands

### Initial Setup (Ubuntu/WSL)
```bash
sudo apt update && sudo apt upgrade
sudo apt install build-essential meson ninja-build libssl-dev libcurl4-gnutls-dev libexpat1-dev gettext unzip gdb libgtest-dev zlib1g-dev
git clone --recurse-submodules https://github.com/bylins/mud
cd mud
cp -n -r lib.template/* lib
```

### Если репозиторий уже склонирован без submodules

```bash
git submodule update --init --recurse-submodules
```

### Standard Build (without tests)
```bash
meson setup build -Dbuild_tests=false -Dbuild_profile=release
ninja -C build -j$(($(nproc)/2))
./build/circle 4000  # Start server on port 4000
```

### Build with Tests
```bash
meson setup build -Dbuild_profile=release -Dbuild_tests=true
ninja -C build -j$(($(nproc)/2))
./build/tests/tests  # Run all tests
```

**Important:** Always use `-j$(($(nproc)/2))` for parallel builds to avoid overloading the system.

**Important:** Always use `-Dbuild_profile=release` for development builds. The `dev` and `fasttest` profiles are legacy — do not use them. Never build without tests first and then rebuild with tests — pass `-Dbuild_tests=true` to `meson setup` from the start to avoid double compilation.

**Important:** YAML is the **default world format** now (`yaml=builtin`), so a plain build expects a YAML world (`worlddata/world/world_config.yaml` + `zones/`). To boot a legacy-format world, configure with `-Dyaml=disabled` (and `-Dsqlite=disabled`). See "World Data Formats and Testing" below.

### Build Profiles (`-Dbuild_profile=`)
- **release** - Optimized production build (-Og with debug symbols, ggdb3, -Wall)
- **debug** - Debug build (-O0, ggdb3); add `-Dwith_asan=true` for AddressSanitizer
- **dev** - Test build with optimizations (-O3, -DTEST_BUILD)
- **fasttest** - Fast test build (-Ofast, -DTEST_BUILD)
- **custom** - No specific flags, fully user-controlled

### Reconfiguring an existing build directory
```bash
meson configure build_yaml -Dyaml=builtin   # turn yaml on
meson configure build_yaml                  # list current options
```

### Running the Server

**CRITICAL**: ALL binaries (circle, tests, converters, etc.) must ALWAYS be run from their build directory, NEVER from the source directory. Running binaries from the source directory creates runtime files (data/, misc/, etc.) in the wrong location and pollutes the source tree.

**CRITICAL**: Build directories must ALWAYS be out-of-source (outside the source tree). Never run `meson setup`/`ninja` or binaries from within the src/ directory or repository root.

**Мир для запуска даёт автор.** Не изобретайте тестовый мирок и не считайте его частью уклада:
если для задачи нужен запущенный сервер, скажите об этом — вам положат рядом настоящий мир и
скажут, каким каталогом его звать. (Опция `-Dsmall_world=true` в проекте есть, но она существует
ради `tools/run_load_tests.sh`, а не ради ручных запусков.)

**Correct usage**:
```bash
cd build             # именно из каталога сборки
./circle [-W] -d <world_directory> <port>
```

**Parameters**:
- `-W` - Enable world checksum calculation (optional)
- `-d <world_directory>` - каталог мира внутри каталога сборки
- `<port>` - Port number to listen on (e.g., `4000`)

**Устройство каталога мира** (то же, что в `lib/`): `cfg/` — конфиги, включая
`cfg/configuration.xml`; `help/` — справка; `state/` — служебные списки; `worlddata/world/` —
сам мир; `userdata/` сервер заводит сам при старте. Все пути в `configuration.xml`
отсчитываются от корня этого каталога.

### Running Tests
Тесты используют относительные пути к данным (`data/boards/...`, `misc/grouping`, `data/mob_classes/...`), которые meson копирует в `meson.project_build_root()`. Поэтому запускать тесты надо из самой `build_dir`, иначе `Boards_Changelog`, `FightPenalties` и `MobClassesLoaderTest` упадут с «file not found».

```bash
# Способ 1 — через meson (workdir выставляется автоматически)
meson test -C build

# Способ 2 — напрямую (cd в build, иначе пути к данным не найдутся)
cd build && ./tests/tests
```

Фильтр по подмножеству:
```bash
cd build && ./tests/tests --gtest_filter="Boards_Changelog.*:FightPenalties.*"
```

## Code Architecture

### High-Level Organization

The codebase is organized into three major sections:

**`src/engine/`** - Core MUD infrastructure (network, database, scripting VM, entities)
- `boot/` - Initialization and data file loading
- `core/` - Game loop (25Hz heartbeat), communication layer, command processing
- `db/` - World persistence, player save/load, InfluxDB stats integration
- `entities/` - Core entity classes: `CharData`, `ObjData`, `RoomData`, `Zone`
- `network/` - Socket handling, telnet protocol, MSDP, MCCP compression
- `olc/` - Online creation editors (Oedit, Redit, Medit, Zedit, Trigedit)
- `scripting/` - DG Scripts trigger system (20+ trigger types for mobs/objects/rooms)
- `structs/` - Data structures (compact trie, radix trie, blocking queue, flags)
- `ui/` - User interface and command system
  - `cmd/` - 100+ player commands (do_*.cpp/h)
  - `cmd_god/` - Admin/immortal commands

**`src/gameplay/`** - Game-specific mechanics (17 subsystems)
- `abilities/` - Feats and talents system
- `affects/` - Temporary status effects (buffs/debuffs)
- `ai/` - Mobile AI, pathfinding, spec_procs
- `clans/` - Guild/house system
- `classes/` - Character and mob classes with progression
- `communication/` - Boards, mail, messaging, social
- `core/` - Base stats, character generation, constants
- `crafting/` - Item creation, jewelry, mining, frying
- `economics/` - Shops, auction, exchange, currencies
- `fight/` - Combat system with hit calculation, penalties, assists
- `magic/` - 108+ spells, spell effects, magic items/rooms
- `mechanics/` - Core gameplay (corpses, equipment, doors, mounts, etc.)
- `quests/` - Daily quests, quest tracking
- `skills/` - Skill system (backstab, bash, kick, morph, townportal, etc.)
- `statistics/` - DPS tracking, money drops, zone stats, spell usage

**`src/administration/`** - User management
- Account system, password handling, name validation
- Ban lists, proxy detection, punishments (karma), privileges

### Key Architectural Concepts

**Pulse-Based Game Loop**
- Runs at 25Hz (40ms per tick, defined as kOptUsec = 0.1s)
- Central `Heartbeat` class manages all periodic actions
- Actions registered as `PulseStep` objects with modulo (frequency) and offset
- Common pulses: `kPulseZone` (1 sec), `PULSE_DG_SCRIPT` (13 sec), mob activity (10 pulses)
- All timing is pulse-relative, not wall-clock time

**Entity Model**
- `CharData` - Base class for both PCs and NPCs (HP, stats, skills, affects, inventory)
- `CharPlayer` - PC-specific data (title, time played, kill lists)
- `ObjData` - Items with type-specific values, affects, and triggers
- `RoomData` - Locations with exits, sector type, inhabitants, and triggers
- `Zone` - Collections of rooms with reset rules

**Global Registry Pattern**
Access world state via `MUD::` namespace functions:
- `MUD::heartbeat()` - Main game clock
- `MUD::world_objects()`, `MUD::characters()` - Entity collections
- `MUD::Skills()`, `MUD::Spells()`, `MUD::Classes()` - Game data
- `MUD::trigger_list()` - Script system access

**DG Scripts Trigger System**
- Event-driven scripting for mobs (MTRIG), objects (OTRIG), and rooms (WTRIG)
- 20+ trigger types (GREET, COMMAND, SPEECH, FIGHT, RANDOM, etc.)
- Scripts execute as linked list of commands with wait/pause support
- Variable scoping (global vs trigger context), 512-depth recursion limit
- Commands: `act`, `send`, `if/else`, `wait`, `force`, target checks

**Vnum vs Rnum**
- **Vnum** (Virtual Number) - Persistent database ID
- **Rnum** (Real Number) - In-memory array index for fast lookup
- Used for rooms, objects, mobs, zones, triggers

**Network Architecture**
- Multiplexing via epoll (Linux) or select (fallback)
- One `DescriptorData` per connection with state machine (18 states)
- Telnet protocol with MSDP (Mud Server Data Protocol) and MCCP compression
- Multiple codepage support (Alt, Win, UTF-8, KOI8-R)

## Development Guidelines

**Правила разработки живут в [CONTRIBUTING.md](CONTRIBUTING.md) — читай его перед тем, как
править код, и следуй ему.** Здесь их копии нет намеренно: две копии расходятся, и потом
непонятно, какая верна.

Там про стиль (отступы табами, скобки, по одному объявлению в строке), добавление новых файлов
в `meson.build`, работу с памятью, unit-тесты и требование к сборке без предупреждений.

## Common Development Patterns

### Adding a New Command
1. Create `src/engine/ui/cmd/do_mycommand.h` and `.cpp`
2. Add function signature: `void do_mycommand(CharData *ch, char *argument, int cmd, int subcmd)`
3. Register in `src/engine/ui/interpreter.cpp` command table
4. Add the `.cpp` to the appropriate sources list in `meson.build`

### Adding a New Skill
1. Define skill in `src/gameplay/skills/skills_info.cpp`
2. Create handler in `src/gameplay/skills/myskill.h` and `.cpp`
3. Hook into skill system via `SkillRollCheck()` or direct calls
4. Add the `.cpp` to the appropriate sources list in `meson.build`

### Vedun help (`cfg/messages/ru/vedun_help.xml`)
The Vedun editor explains what things mean (`?` in its menus and prompts) from
`lib/cfg/messages/ru/vedun_help.xml`:
- values of its pick-lists: `<list id="EAffFlag">` → `<item id="kAfBattledec" val="…"/>`;
- tags and attributes of the editable configs: `<scheme id="spells">` →
  `<tag id="action" val="…">` → `<attr id="target" val="…"/>` (`parent=` when the scheme defines
  the tag for one parent only; `<scheme id="*">` holds texts shared by every scheme).

The texts say what the engine *does*, so they are part of the code:
- changing what a listed token, a config tag or an attribute does (an affect flag, an action
  trigger, a handler, how a value is read or what its default is…) — update its text in the same
  change;
- adding a token, a tag or an attribute the file describes — add its text;
- renaming or removing one — rename or remove its entry. The test
  `VedunHelp.ShippedHelpMatchesTheEditorLists` (and the boot-time scheme lint) fails on entries that
  name a list, a value, a scheme, a tag or an attribute that no longer exists.

The lists themselves are registered in `src/engine/olc/vedun/enum_registry.cpp`. Texts are Russian;
another language gets its own copy of the file in `messages/<lang>/`.

### Vedun estimate (`e) estimate`)
The editor estimates what a spell's or an affect's actions do for the casters listed in
`cfg/vedun_editor.xml` (`src/gameplay/magic/action_estimate.cpp`). It has no formulas of its own: it
calls the same functions the cast stages call — `DamageAmount`, `PointsAmount`, `MaxExtraHits`,
`ComputeApplyModifier` (`magic_utils.h`), `CalcDurationForSkill` (`affect_data.h`),
`DispelThreshold` (`magic.h`), `Area::DiceCount`/`TargetsForDice`, `affects::ParseAffectApply`.
When you change how a cast computes an amount, change it **inside** these functions, not around
their call in the stage — otherwise the estimate silently shows the old numbers. A new kind of
action gets its rows in `action_estimate.cpp`; until then the estimate says it has nothing to show.

### Adding a DG Script Trigger Type
1. Define trigger constant in `src/engine/scripting/dg_scripts.h`
2. Add trigger handling in appropriate file (`dg_mobcmd.cpp`, `dg_objcmd.cpp`, `dg_wldcmd.cpp`)
3. Update OLC editor to support new trigger type

### Reading Player Data
```cpp
CharData *ch = /* get character */;
int hp = ch->get_hit();  // Current HP
int max_hp = ch->get_max_hit();  // Max HP
ch->send_to_char("Message to player\r\n");
```

### Sending Messages
```cpp
SendMsgToChar(ch, "Formatted %s message %d\r\n", str, num);
act("$n does something.", false, ch, 0, 0, kToRoom);  // To room
act("You do something.", false, ch, 0, 0, kToChar);   // To char
```

### Working with Objects
```cpp
ObjData::shared_ptr obj = /* get object */;
obj->get_carried_by();  // Character carrying it
obj->get_in_room();     // Room it's in
obj->get_in_obj();      // Container it's in
PlaceObjToInventory(obj, ch);  // Give to character
PlaceObjToRoom(obj, room);     // Place in room
```

### Accessing World Data
```cpp
RoomData *room = world[ch->in_room];  // Get room by rnum
room->people;  // List of characters in room
room->contents;  // List of objects in room
```

## Important File Locations

- **Main entry**: `src/main.cpp` → calls `main_function()` in `src/engine/core/comm.cpp`
- **Game loop**: `src/engine/core/comm.cpp:game_loop()`
- **Heartbeat**: `src/engine/core/heartbeat.cpp`
- **Command interpreter**: `src/engine/ui/interpreter.cpp`
- **Character data**: `src/engine/entities/char_data.h`
- **Object data**: `src/engine/entities/obj_data.h`
- **Room data**: `src/engine/entities/room_data.h`
- **DG Scripts**: `src/engine/scripting/dg_*.cpp`
- **Configuration**: `lib/cfg/configuration.xml` (в шаблоне и для тестов -- `lib.template/cfg/`)

## Game Data Files

Game content is stored in `lib/`:
```
lib/
├── cfg/           # Конфиги, включая configuration.xml
├── help/          # Справка
├── state/         # Служебные списки (баны, прокси, globaluid)
├── worlddata/     # stuff.lst и сам мир в worlddata/world
└── userdata/      # Сейвы игроков, аккаунты, доски -- сервер заводит сам
```

Copy template data: `cp -n -r lib.template/* lib`

Настоящий `lib/` -- это рабочая копия закрытого репозитория мира `bylins/world`: в нем и сам мир
(`worlddata/world`), и боевые конфиги (`cfg/`). Уклад работы с миром -- в `AGENTS.md` в корне того
репозитория. Тесты и шаблон берут конфиги из `lib.template/cfg`, а не из `lib/cfg`.

## Testing Strategy

**Unit Tests** - GoogleTest framework in `tests/`
- Test individual components (tries, queues, parsers, character affects)
- Example: `tests/compact.trie.cpp`, `tests/char.affects.cpp`

**Integration Tests** - Test build with `-DTEST_BUILD -DNOCRYPT`
- Disables encryption for testing
- Enables auto-flush logging (`-DLOG_AUTOFLUSH`)

## Performance Measurement

The heartbeat system includes built-in profiling:
- Every pulse step is measured (min/max/avg time)
- Access via `Heartbeat::measurements()`
- Rolling window of 1000 measurements per step
- Use for identifying slow operations

## Russian Language Support

- Codebase is heavily Russified (comments, variable names)
- Grammar system handles Russian cases/declensions (`src/utils/grammar/cases.cpp`)
- Multiple character name forms (nominative, genitive, dative, etc.)
- Cyrillic codepage support (Alt, Win, UTF-8, KOI8-R)
- Russian holidays/celebrations system in `src/gameplay/mechanics/celebrates.cpp`

## Debugging Tips

- Use `log()` function for logging to syslog
- Debug builds include ASAN (AddressSanitizer) for memory issues
- GDB-friendly: builds include `-ggdb3 -rdynamic` flags
- Crash logs go to `syslog.CRASH`
- Set breakpoints in command handlers (e.g., `do_look`, `do_kill`)

## Critical Notes

- **File Encoding**: Everything we edit is UTF-8 on disk — sources, `tests/`, `lib.template/`, the working `lib/` (configs `lib/cfg/**`, help, boards) and the world in `lib/worlddata/world` (its own `.gitattributes` declares UTF-8 both in git and in the working copy). Edit any of it directly; **no iconv, and never decode a project file as KOI8-R.** Old files in KOI8-R the engine still reads (`from_disk_text` recognises either), so a stale file here and there is not a reason to bring the conversion dance back — we write UTF-8.
- **Thread Safety**: Main game loop is single-threaded; use `BlockingQueue` for cross-thread communication
- **Shared Pointers**: Always use `CharData::shared_ptr` and `ObjData::shared_ptr` to prevent use-after-free
- **Pulse Timing**: Never use wall-clock delays; register actions with heartbeat system
- **Script Depth**: DG Scripts limited to 512 recursion depth to prevent stack overflow
- **Runtime Encoding**: The engine holds text in UTF-8 and works on it per character (`utils/native_text.*`). Client codepages (Alt, Win, KOI8-R, UTF-8) are converted at the network boundary only. On disk the engine writes UTF-8; `from_disk_text` still accepts KOI8-R on read, so files written by older builds keep loading.

## Git, PR и CI

- **Только через PR.** В master не пушить, даже мелочь: опечатку владелец поправит сам на сайте.
  Сливает PR человек; агент не нажимает merge никогда и не предлагает «могу слить сам».
- **Перед задачей -- свежий master**: `git checkout master && git pull --ff-only`, потом ветка.
  Каждая правка -- своя ветка от master. Стековых PR (базой на свою же ветку) не делать: PR
  вливают быстро, база исчезает, а поздние коммиты в уже слитую ветку остаются сиротами. Перед
  доработкой ветки проверить, не слита ли она (`gh pr view N --json state`).
- **Заголовок коммита и PR -- на английском, ASCII**: веб-интерфейс ломает кириллицу в заголовке.
  Тело коммита и текст PR -- по-русски, в UTF-8.
- **`VERSION.txt` не трогать** (см. Versioning Policy).
- **В PR только заявленное.** Замеченную рядом косметику (регистр, формулировки) назвать в
  описании и сделать отдельно, если попросят. Настоящий баг рядом -- чинить в том же PR.
- **Отчет о находках** -- в тело PR или issue, а не отдельным файлом в репозитории.
- **CI смотреть один раз** после пуша: `gh run list --branch <ветка>` или `gh pr checks <N>`, и
  доложить, что видно. Не висеть в цикле ожидания. Локальная сборка -- не отчет о CI, говорить о
  них раздельно. Лог упавшей работы: `gh api repos/bylins/mud/actions/jobs/<id>/logs`. Правки
  только `*.md`, `docs/**`, `lib/cfg/**` сборку в CI не поднимают.
- **В CI есть Windows (Clang, MSVC, MinGW), macOS и clang на Linux.** POSIX-расширения
  (`localtime_r` и прочие `*_r`) проходят локально и падают там; clang ругается на то, что GCC
  пропускает (например, `-Wrange-loop-construct` на копии `std::pair` в range-for).
- **`gh pr edit` и `gh issue view` в этом репозитории не работают** (ошибка про Projects classic,
  правка не применяется). Обход -- REST: `gh api -X PATCH repos/bylins/mud/pulls/<N> -f title=...
  -F body=@file.md`, `gh api repos/bylins/mud/issues/<N>`.

## Что публично, а что нет

Репозиторий `bylins/mud` открытый и индексируется поиском. В issue, PR, коммиты и комментарии
не попадают: пароли и токены, личные данные игроков (почты, IP, кто за каким ником), имена
игроков и их персонажей, пути и доступы к боевому серверу. Цитируя лог, оставлять строки игры и
обрезать подписи, адреса, номера дискрипторов; писать «игрок 34 уровня», а не кто именно. Модели
железа в обсуждении производительности -- можно. Внутреннее устройство боевого и стенда -- в
закрытом `bylins/world`.

## Уже решено -- не чинить

Разобрано и оставлено так намеренно. Принесут как жалобу -- объяснять механику.

- **Освящение и призма взаимно снимаются** (`<unaffect>` в `spells.xml`): иногда нужно остаться
  без обоих щитов.
- **Реморт обрезает умения до потолка** `80+5×реморт` (`SetSkillAfterRemort`) -- это фича.
- **Боевой аффект вне боя сгорает быстрее**, чем в бою (`kAfBattledec` + `kAfPulsedec`): чтобы после
  боя не жать команды впустую, пока висит оглушение.
- **Спайки шага «Crash frac save»** -- время системного вызова записи на диск, а не сериализации.
  Буферизацию и вынос записи в поток заново не предлагать. Сейв игрока ждет завершения записи.
- **«Сила заклинаний» вместо «бонус магических повреждений»** -- не переименовывать обратно.
- **Переменные Lua и DG не видят друг друга** -- так задумано: DG заменяется на Lua, мостов не
  строим. Крупное новое в скриптинге -- на Lua.

Куда движемся: **мультиклассы** (начало 2027) -- не закладывать новых жестких допущений «класс у
персонажа один» в формулах через `GetClass()`.

## Правила работы агента

### Build Directory Convention
Use separate build directories for different meson configurations to avoid lengthy rebuilds:
```
build/        - default build (without optional features)
build_sqlite/ - build with -Dsqlite=builtin
build_yaml/   - build with -Dyaml=builtin
build_debug/  - debug build with -Dbuild_profile=debug
build_otel/   - build with -Dotel=builtin (requires vcpkg)
build_test/   - test data and converted worlds (not for compilation)
```
Reconfigure an existing dir with `meson configure build_dir -Dyaml=builtin` instead of recreating it from scratch when only options change.

**Always warn the user when changing build directories or running `meson setup`/`meson configure`/`ninja` in a different directory.**

### OpenTelemetry Build (`-Dotel=builtin`)
opentelemetry-cpp is installed via vcpkg at `~/vcpkg`. The dependency is resolved via pkg-config only
(no cmake), so it's enough to point meson at the vcpkg pkg-config dir:
```bash
PKG_CONFIG_PATH=~/vcpkg/installed/x64-linux/lib/pkgconfig \
meson setup build_otel \
  -Dbuild_profile=release \
  -Dotel=system
ninja -C build_otel -j$(($(nproc)/2))
```

Переменная окружения действует только на этот `meson setup`. Когда `ninja` сам перезапускает meson
(после правки `meson.build`), её уже нет, и поиск падает. Чтобы путь жил в каталоге сборки, его
задают опцией:

```bash
meson configure build_otel -Dpkg_config_path=~/vcpkg/installed/x64-linux/lib/pkgconfig
```

Нужна opentelemetry-cpp **≥ 1.25**: `.pc`-файлы для экспортёров появились только в ней, и с 1.24
`meson setup` падает на `opentelemetry_exporter_otlp_http not found`. Наличие `.a`-библиотек
экспортёров при этом ни о чём не говорит — ищем мы именно `.pc`.

### File Encoding
**Всё в проекте — UTF-8.** Исходники, `tests/`, `lib.template/`, рабочий `lib/` (включая
`lib/cfg/**`, справку и доски) и мир в `lib/worlddata/world`. Правьте любой из них напрямую
Edit'ом. Никакого iconv, и **не читайте файлы проекта как KOI8-R** — ни глазами, ни скриптом:
koi8-декодер на UTF-8-файле выдаёт мусор, который легко принять за порчу данных.

Исторические файлы в KOI8-R движок по-прежнему читает (`from_disk_text` распознаёт и нативный
текст, и кои-восьмой), поэтому отдельный невыконвертированный файл в боевом `lib/` — не повод
возвращать пляску с перекодировкой. Пишем мы UTF-8.

**Переключились на ветку с флипом в уже существующем дереве — перевыкачайте исходники:**

```bash
rm -rf src tests && git checkout -- src tests
```

То же и с `lib.template` при переходе через ветку, где он ещё в KOI8-R:

```bash
rm -rf lib.template && git checkout -- lib.template
```

`working-tree-encoding` применяется во время checkout'а, а содержимое блоба при флипе не менялось,
поэтому git оставляет ранее выкаченные файлы в KOI8-R и считает дерево чистым — `git status` молчит.
Собранный из такого дерева бинарь получает кои-восьмые строковые литералы при движке, который
считает весь текст UTF-8: расходятся сравнения имён, доски, кодировка лога, а запись на диск гонит
такие литералы через словарь транслита. `meson setup` теперь это проверяет и отказывается собирать.

`lib.template/` и `lib/cfg/**` тоже в UTF-8: в git их блобы всегда были UTF-8, а
`working-tree-encoding=KOI8-R` лишь выворачивал их при выкладке — атрибут снят, содержимое
файлов не менялось. Правьте напрямую.

Мир (`lib/worlddata/world`) — отдельный репозиторий, и у него свой `.gitattributes`: YAML в UTF-8
и в git, и в рабочей копии. Так что и зоны читаются/правятся как обычный UTF-8.

Хук pre-commit проверяет кодировку по `.gitattributes`: исходники и мир должны разбираться как
UTF-8.

**NEVER use sed for editing source files.** Sed has tendency to:
- Modify files in unexpected places (matching wrong lines)
- Lead to file corruption detection and accidental `git checkout` (losing all uncommitted work)
- Cause cumulative errors from multiple sed operations

**Alternative: unified diff patches** - for small targeted changes:
```bash
cat > /tmp/fix.patch << 'PATCH'
--- a/src/file.cpp
+++ b/src/file.cpp
@@ -10,3 +10,4 @@
 existing line
-old line
+new line
PATCH
patch -p1 < /tmp/fix.patch
```
Patches preserve encoding and fail cleanly if context doesn't match.

### _GLIBCXX_DEBUG Disabled in Debug Build
**Important:** `_GLIBCXX_DEBUG` is intentionally **disabled** for Debug builds due to ABI incompatibility with external libraries (yaml-cpp, SQLite).

**Why:**
- External libraries (yaml-cpp) are compiled without `_GLIBCXX_DEBUG`
- They return STL objects (`std::string`) to our code
- If our code uses `_GLIBCXX_DEBUG`, ABI mismatch causes heap-buffer-overflow
- Solution: disable the flag for all Debug builds

**Trade-off:** We lose STL iterator/bounds checking in Debug mode, but gain ASAN (AddressSanitizer) which catches most memory errors.

### Directory Change Notifications
Always explicitly notify the user before:
- Running `meson setup`/`meson configure` in a different build directory
- Running `ninja` in a different build directory
- Changing the working directory for any build operation

Example: "Switching to build_sqlite/ directory for SQLite-enabled build."

### World Data Formats and Testing

The project supports three world data formats. The runtime picks one at
compile time by priority: **YAML > SQLite > Legacy** (`#ifdef HAVE_YAML` first,
see `src/engine/db/db.cpp`).
1. **YAML** - Human-readable YAML format. **This is the default build format** (`yaml=builtin`); it's what `lib.template/` ships.
2. **SQLite** - World data in SQLite database (requires `-Dsqlite=builtin` or `-Dsqlite=system`, plus `-Dyaml=disabled` so it wins the format pick)
3. **Legacy** - Original CircleMUD text format (full-world archives only; no longer shipped in `lib.template/`). Requires `-Dyaml=disabled -Dsqlite=disabled`.

**Мир в репозитории — YAML.** `lib.template/worlddata/world` содержит плоский YAML
(`zones/`, `dictionaries/`, `world_config.yaml`); легаси-файлы `mob/obj/wld/zon/trg/shp`
оттуда убраны. YAML — формат сборки по умолчанию, так что обычная сборка его читает, а
сборка с `-Dyaml=disabled` — уже нет. Лавки берутся из `cfg/economics/shops.xml`, а не из
`world/shp`.

**В репозитории мира нет.** Под git лежат только базовые конфиги (`lib/`) и шаблон
(`lib.template/`); сам `lib/` в `.gitignore`, и настоящий мир в него кладёт автор
отдельным репозиторием в `lib/worlddata/world`.

**Conversion Tool (full world only):**
The converter is kept for **full worlds**, which are distributed as legacy archives.
The small world no longer needs conversion (it already ships YAML). Convert a legacy
world dir in place:
```bash
# Convert legacy world to YAML
./tools/converter/convert_to_yaml.py --input <world_dir> --output <world_dir> --format yaml --type all

# Convert legacy world to a SQLite database
./tools/converter/convert_to_yaml.py --input <world_dir> --output <world_dir> --format sqlite --db <world_dir>/world.db --type all
```

**Automated Testing & Conversion:**
```bash
# Run world loading tests (builds the binaries and prepares the worlds)
./tools/run_load_tests.sh              # Full test suite
FULL_WORLD_DIR=<yaml_world> ./tools/run_load_tests.sh --world=full
./tools/run_load_tests.sh --quick      # Quick smoke (small YAML world)
./tools/run_load_tests.sh --help       # Show all options
```

The `run_load_tests.sh` script:
- Builds `build_yaml/` (YAML) and, when SQLite headers are present, `build_multi/` (YAML + SQLite composite loader)
- Small world is **YAML-only**: the checked-in `lib.template` YAML, booted directly, no conversion
- Full world is a YAML world given in `FULL_WORLD_DIR` (a world tree or a complete data dir); without it the full-world tests are skipped. No legacy archive, no conversion
- Runs boot tests with a configurable timeout (`BOOT_TIMEOUT`, default 15 minutes); ports via `TEST_PORT`/`AUX_PORT` (default 4000/4001)
- Calculates checksums (zones, rooms, mobs, objects, triggers) to verify correctness
- Compares the checksums of the YAML round-trip, flat round-trip and SQLite round-trip against the plain YAML boot, then runs the Admin API CRUD test
- Prints boot times and the checksum comparison; details are in `tools/TESTING.md`

**Important:**
- Schema/format changes should be tested with `run_load_tests.sh`
- Conversion script is in `tools/converter/convert_to_yaml.py`
- String enum values (like "kWorm") in YAML/SQLite are intentional for human readability - map them in loader
- When fixing loader issues, check if the problem is in converter or loader

