project('bylins', 'cpp',
    # issue.versioning: major.minor.patch from the explicit repo-root VERSION file (single
    # source of truth). The runtime string appends the commit count (see generate_version.py).
    version: run_command('cat', files('VERSION.txt'), check: false).stdout().strip(),
    default_options: ['cpp_std=c++20', 'buildtype=plain', 'warning_level=2', 'unity=on']
)

cpp = meson.get_compiler('cpp')
host_system = host_machine.system()
py3 = import('python').find_installation()
fs = import('fs')
project_args = []
dependencies = []

build_profile = get_option('build_profile')

# hunt: собираем ровно как release, но с -D_FORTIFY_SOURCE=3 -- ловец переполнений в
# sprintf/strcpy/memcpy и т.п., падает в момент записи за границу с бэктрейсом. Дальше
# ведём себя как release.
#
# Уровень 3 (нужен gcc 12+) отличается от 2 тем, что берёт размер цели не только когда он
# известен на этапе компиляции, но и через __builtin_dynamic_object_size -- то есть видит
# буферы, выделенные в рантайме, а не только char buf[N]. Замеры: на чистой строковой
# молотилке 2 даёт +21%, 3 даёт +30% к времени; на загрузке мира разница между ними тонет
# в шуме между прогонами.
fortify_source = false
if build_profile == 'hunt'
    build_profile = 'release'
    fortify_source = true
endif

buildtype = {'release': 'Release', 'debug': 'Debug', 'dev': 'Dev', 'fasttest': 'FastTest', 'custom': 'Custom'}[build_profile]
if fortify_source
    # hunt ведёт себя как release, но в версии/summary помечаем отдельно, чтобы было
    # видно, что бинарь собран с _FORTIFY_SOURCE (иначе писал бы "Release").
    buildtype = 'Hunt'
endif

if build_profile in ['dev', 'fasttest']
    project_args += ['-DTEST_BUILD']
endif
if build_profile == 'dev'
    project_args += ['-DLOG_AUTOFLUSH']
endif

profile_target_opts = {
    'release': ['optimization=g', 'debug=true'],
    'debug': ['optimization=0', 'debug=true'],
    'dev': ['optimization=3', 'debug=false'],
    'fasttest': ['debug=false'],
    'custom': [],
}[build_profile]

if cpp.get_argument_syntax() == 'gcc'
    if build_profile in ['release', 'debug']
        project_args += ['-ggdb3']
    elif build_profile == 'fasttest'
        project_args += ['-Ofast']
    endif
    project_args += ['-Wno-format-truncation']

    # Переполнение буфера строкой формата -- ошибка, а не предупреждение. Компилятор считает,
    # сколько байт запишет sprintf, и сравнивает с размером буфера; предупреждение об этом
    # входит в -Wall и лежало в логе сборки, пока по нему не начали падать боевые процессы
    # (#3751, #3752): русский текст в UTF-8 занимает вдвое больше, чем занимал в KOI8-R,
    # и фразы, укладывавшиеся впритык, перестали влезать. Числа в коде при этом нет -- растёт
    # сам литерал, поэтому глазами и грепом такое не ищется, а компилятором ищется даром.
    #
    # Уровень по умолчанию, не =2: тот цепляется к теоретической оценке ширины %f.
    if cpp.has_argument('-Werror=format-overflow')
        project_args += ['-Werror=format-overflow']
    endif
    if fortify_source
        # -U на случай, если тулчейн уже определил _FORTIFY_SOURCE (иначе redefine-варнинг)
        project_args += ['-U_FORTIFY_SOURCE', '-D_FORTIFY_SOURCE=3']
    endif
    if host_system != 'windows' and build_profile != 'fasttest'
        add_project_link_arguments('-rdynamic', language: 'cpp')
    endif
    
    if host_system == 'cygwin'
        add_global_arguments('-D_GNU_SOURCE', language: 'cpp')
        project_args += ['-Wa,-mbig-obj']
    endif
endif

if get_option('with_asan')
  profile_target_opts += ['b_sanitize=address']
endif

if cpp.get_argument_syntax() == 'msvc' and build_profile in ['debug', 'dev']
    add_project_link_arguments('/DEBUG', language: 'cpp')
endif

if host_system == 'windows'
    project_args += '-D_SCL_SECURE_NO_WARNINGS'
    dependencies += cpp.find_library('dbghelp')
    if cpp.get_id() != 'msvc'
        dependencies += cpp.find_library('ws2_32')
    endif
endif


cpu = host_machine.cpu_family()
# GNU-driver compilers only. clang-cl (get_id()=='clang-cl') takes its arch from the MSVC
# environment; handing it the GNU -m64 flag confused the target and stripped __vector_size__
# from clang's own intrinsic types (mmintrin.h). MSVC/clang-cl use get_argument_syntax()=='msvc'.
if cpp.get_argument_syntax() != 'msvc'
    if cpu == 'x86_64'
        project_args += '-m64'
    elif cpu == 'x86'
        project_args += '-m32'
    endif
endif

if host_system == 'windows'
    if cpp.get_argument_syntax() == 'msvc'   # MSVC and clang-cl
        project_args += ['/MP', '/bigobj', '-DFMT_UNICODE=0', '/external:anglebrackets', '/external:W0']
        if cpp.get_id() == 'msvc'
            project_args += ['/source-charset:utf-8', '/execution-charset:utf-8']
        endif
    elif cpp.get_id() == 'gcc' or cpp.get_id() == 'clang'
        project_args += ['-Wa,-mbig-obj', '-D__USE_MINGW_ANSI_STDIO=1']
    endif
endif

linker_choice = get_option('linker')
if linker_choice != ''
    add_project_link_arguments('-fuse-ld=' + linker_choice, language: 'cpp')
endif

zlib_opt = get_option('zlib')
if zlib_opt != 'disabled'
    if zlib_opt == 'builtin'
        zlib_sub = subproject('zlib', default_options: ['default_library=static', 'tests=disabled', 'unity=off', 'optimization=2'])
        zlib_dep = zlib_sub.get_variable('zlib_dep')
    elif zlib_opt == 'system'
        zlib_dep = dependency('zlib', required: true, allow_fallback: false)
    else
        zlib_dep = dependency('zlib', required: true, fallback: ['zlib', 'zlib_dep'], default_options: ['default_library=static', 'tests=disabled', 'unity=off', 'optimization=2'])
    endif
    project_args += '-DHAVE_ZLIB'
    dependencies += zlib_dep
endif

iconv_opt = get_option('iconv')
if iconv_opt != 'disabled'
    if iconv_opt == 'builtin'
        iconv_sub = subproject('iconv', default_options: ['default_library=static', 'tests=disabled', 'optimization=2'])
        iconv_dep = iconv_sub.get_variable('iconv_dep')
    elif iconv_opt == 'system'
        iconv_dep = dependency('iconv', required: true, allow_fallback: false)
    else
        iconv_dep = dependency('iconv', required: true, fallback: ['iconv', 'iconv_dep'], default_options: ['default_library=static', 'tests=disabled', 'optimization=2'])
    endif
    project_args += '-DHAVE_ICONV'
    dependencies += iconv_dep
endif

telegram_opt = get_option('telegram')
if telegram_opt != 'disabled'
    if telegram_opt == 'builtin'
        curl_sub = subproject('curl', default_options: ['default_library=static', 'tests=disabled', 'optimization=2'])
        curl_dep = curl_sub.get_variable('curl_dep')
        ssl_sub = subproject('openssl', default_options: ['default_library=static', 'tests=disabled', 'optimization=2'])
        ssl_dep = ssl_sub.get_variable('openssl_dep')
    elif telegram_opt == 'system'
        curl_dep = dependency('libcurl', required: true, allow_fallback: false)
        ssl_dep = dependency('openssl', required: true, allow_fallback: false)
    else
        curl_dep = dependency('libcurl', required: true, fallback: ['curl', 'curl_dep'], default_options: ['default_library=static', 'tests=disabled', 'optimization=2'])
        ssl_dep = dependency('openssl', required: true, fallback: ['openssl', 'openssl_dep'], default_options: ['default_library=static', 'tests=disabled', 'optimization=2'])
    endif
    project_args += '-DHAVE_TG'
    dependencies += [curl_dep, ssl_dep]
endif

boost_opt = get_option('boost')
if boost_opt != 'disabled'
    boost_modules = ['system', 'filesystem']
    if host_system == 'windows'
        boost_modules += 'locale'
    endif
    if get_option('scripting')
        python_dep = dependency('python3', version: '>=3.4')
        project_args += '-DWITH_SCRIPTING'
        dependencies += python_dep
        boost_modules += 'python3'
    endif
    if boost_opt == 'builtin'
        boost_sub = subproject('boost')
        boost_dep = boost_sub.get_variable('boost_dep')
    elif boost_opt == 'system'
        boost_dep = dependency('boost', modules: boost_modules, required: true, allow_fallback: false)
    else
        boost_dep = dependency('boost', modules: boost_modules, required: true, fallback: ['boost', 'boost_dep'])
    endif
    dependencies += boost_dep
    if host_system != 'cygwin'
        project_args += '-DBOOST_PYTHON_STATIC_LIB'
    endif
endif

has_crypt = false
if get_option('nocrypt') or build_profile in ['dev', 'fasttest']
    project_args += '-DNOCRYPT'
else
    libcrypt = cpp.find_library('crypt', required: false)
    if libcrypt.found()
        dependencies += libcrypt
        has_crypt = true
    elif cpp.has_function('crypt', prefix: '#include <unistd.h>')
        message('crypt() found in system library, no libcrypt needed')
        has_crypt = true
    else
        warning('crypt() not found, building without crypt support')
        project_args += '-DNOCRYPT'
    endif
endif

threads_dep = dependency('threads')
dependencies += threads_dep

luajit_opt = get_option('luajit')
lua_formatter_enabled = false
if luajit_opt != 'disabled'
    if luajit_opt == 'builtin'
        luajit_sub = subproject('luajit', default_options: ['default_library=static', 'luajit=false'])
        luajit_dep = dependency('luajit')
    elif luajit_opt == 'system'
        luajit_dep = dependency('luajit', required: true, allow_fallback: false)
    else
        luajit_dep = dependency('luajit', required: true, fallback: ['luajit'], default_options: ['default_library=static', 'luajit=false'])
    endif
    meson.override_dependency('lua', luajit_dep)
    sol2_root = get_option('sol2_root')
    if sol2_root != ''
        sol2_header = sol2_root / 'include' / 'sol' / 'sol.hpp'
        if not fs.exists(sol2_header)
            error('sol2 headers not found at @0@. Set -Dsol2_root=/path/to/sol2 or disable -Dluajit_prototype.'.format(sol2_root))
        endif
        sol2_base_dep = declare_dependency(include_directories: include_directories(sol2_root / 'include', is_system: true))
    else
        sol2_sub = subproject('sol2')
        sol2_base_dep = sol2_sub.get_variable('sol2_dep')
    endif
    sol2_dep = declare_dependency(
        dependencies: [sol2_base_dep, luajit_dep]
    )
    project_args += '-DWITH_LUAJIT_PROTOTYPE'
    dependencies += [luajit_dep, sol2_dep]
    if get_option('lua_formatter')
        emmy_dep = dependency(
            'emmyluacodestyle',
            fallback: ['emmyluacodestyle', 'emmyluacodestyle_dep'],
            # optimization выставляем явно: верхний уровень собирается с buildtype=plain,
            # и без этого подпроект получает вообще никакого -O (issue: см. tools/check_build_optimization.py)
            default_options: ['warning_level=0', 'optimization=2'],
        )
        dependencies += emmy_dep
        project_args += '-DWITH_LUA_FORMATTER'
        lua_formatter_enabled = true
    endif
endif

# Admin API
admin_api_opt = get_option('admin_api')
if admin_api_opt
    project_args += '-DENABLE_ADMIN_API'
endif

sqlite_opt = get_option('sqlite')
if sqlite_opt != 'disabled'
    if sqlite_opt == 'builtin'
        sqlite_sub = subproject('sqlite3', default_options: ['optimization=2'])
        sqlite_dep = sqlite_sub.get_variable('sqlite3_dep')
    elif sqlite_opt == 'system'
        sqlite_dep = dependency('sqlite3', required: true, allow_fallback: false)
    else
        sqlite_dep = dependency('sqlite3', required: true, fallback: ['sqlite3', 'sqlite3_dep'])
    endif
    project_args += '-DHAVE_SQLITE'
    dependencies += sqlite_dep
endif


yaml_opt = get_option('yaml')
if yaml_opt != 'disabled'
    if yaml_opt == 'builtin'
        yaml_sub = subproject('yaml-cpp', default_options: ['default_library=static', 'tests=disabled', 'optimization=2'])
        yaml_dep = yaml_sub.get_variable('yaml_cpp_dep')
    elif yaml_opt == 'system'
        yaml_dep = dependency('yaml-cpp', required: true, allow_fallback: false)
    else
        yaml_dep = dependency('yaml-cpp', required: true, fallback: ['yaml-cpp', 'yaml_cpp_dep'], default_options: ['default_library=static', 'tests=disabled', 'optimization=2'])
    endif
    project_args += '-DHAVE_YAML'
    dependencies += yaml_dep
endif

otel_opt = get_option('otel')
if otel_opt == 'builtin'
    error('-Dotel=builtin не поддерживается: subproject opentelemetry-cpp отсутствует, используйте -Dotel=system')
endif
if otel_opt != 'disabled'
    # opentelemetry-cpp ищется через pkg-config, а не через cmake-конфиги:
    # в них есть generator expressions ($<LINK_ONLY:...>, $<PLATFORM_ID:...>),
    # которые meson не умеет раскрывать и на которые ругается при setup.
    # У upstream .pc-файлов неполные Requires (нет protobuf и curl), а для
    # opentelemetry_proto и opentelemetry_http_client_curl .pc не ставится
    # вовсе -- эти зависимости добираем ниже вручную. Порядок важен для
    # статической линковки: сначала экспортёры, потом то, от чего они зависят.
    otel_pc_modules = [
        'opentelemetry_exporter_otlp_http',
        'opentelemetry_exporter_otlp_http_metric',
        'opentelemetry_exporter_otlp_http_log',
        'opentelemetry_otlp_recordable',
        'opentelemetry_trace',
        'opentelemetry_metrics',
        'opentelemetry_logs',
        'opentelemetry_resources',
        'opentelemetry_common',
        'opentelemetry_api',
    ]
    otel_deps = []
    foreach otel_module : otel_pc_modules
        otel_deps += dependency(otel_module, method: 'pkg-config', required: true)
    endforeach
    otel_libdir = otel_deps[-1].get_variable(pkgconfig: 'libdir')
    cxx = meson.get_compiler('cpp')
    otel_proto_dep = cxx.find_library('opentelemetry_proto', dirs: [otel_libdir], required: true)
    otel_curl_client_dep = cxx.find_library('opentelemetry_http_client_curl', dirs: [otel_libdir], required: true)
    protobuf_dep = dependency('protobuf', method: 'pkg-config', required: true)
    curl_dep = dependency('libcurl', required: true, allow_fallback: false)
    project_args += '-DWITH_OTEL'
    dependencies += otel_deps + [otel_proto_dep, otel_curl_client_dep, protobuf_dep, curl_dep]
endif

has_epoll_opt = get_option('has_epoll')
epoll_enabled = false
if has_epoll_opt
    if host_system == 'linux'
        epoll_enabled = true
    elif host_system == 'freebsd'
        epoll_shim_dep = dependency('epoll-shim-interpose', required: false)
        if epoll_shim_dep.found()
            epoll_enabled = true
            dependencies += epoll_shim_dep
            message('Using epoll via libepoll-shim')
        else
            warning('has_epoll enabled but libepoll-shim not found. Install it with: pkg install libepoll-shim')
        endif
    else
        epoll_enabled = false
    endif
endif
if epoll_enabled
    project_args += '-DHAS_EPOLL'
endif

fmt_opt = get_option('fmt')
if fmt_opt == 'builtin'
    fmt_sub = subproject('fmt', default_options: ['default_library=static', 'optimization=2'])
    fmt_dep = fmt_sub.get_variable('fmt_dep')
elif fmt_opt == 'system'
    fmt_dep = dependency('fmt', required: true, allow_fallback: false)
else
    fmt_dep = dependency('fmt', required: true, fallback: ['fmt', 'fmt_dep'], default_options: ['default_library=static', 'optimization=2'])
endif

subdir('src/third_party_libs/libfort')
dependencies += [fmt_dep, fort_dep]

# Исходники обязаны быть в UTF-8 (issue #3681). Дерево, выкаченное до флипа, при
# переключении ветки остаётся в KOI8-R -- git молчит, дерево числится чистым, а
# собранный отсюда бинарь получает кои-восьмые строковые литералы, и движок расходится
# сам с собой. Ловим это здесь, а не по кракозябрам в логе боевого сервера.
encoding_check = run_command(py3, files('tools/meson/check_sources_utf8.py'), meson.project_source_root(), check: false)
if encoding_check.returncode() != 0
    error(encoding_check.stdout().strip())
endif

git = find_program('git', required: false)
git_rev = 'unknown'
if git.found()
    git_rev = run_command(git, 'rev-parse', '--short', 'HEAD', check: false).stdout().strip()
endif

feature_flags = []
if admin_api_opt
    feature_flags += 'admin_api'
endif
if yaml_opt != 'disabled'
    feature_flags += 'yaml'
endif
if sqlite_opt != 'disabled'
    feature_flags += 'sqlite'
endif
if luajit_opt != 'disabled'
    feature_flags += 'luajit'
endif
# issue: флаг показывался только в сводке meson setup, а в строку версии не попадал --
# по выводу version нельзя было понять, собран ли форматтер.
if lua_formatter_enabled
    feature_flags += 'lua_formatter'
endif
if telegram_opt != 'disabled'
    feature_flags += 'telegram'
endif
if otel_opt != 'disabled'
    feature_flags += 'otel'
endif
if get_option('with_asan')
    feature_flags += 'asan'
endif
if get_option('b_coverage')
    feature_flags += 'gcov'
endif
if get_option('unity') != 'off'
    feature_flags += 'unity@' + get_option('unity_size').to_string()
endif

features = (feature_flags.length() > 0 ? ', '.join(feature_flags) : 'none')

compiler_id = '@0@ @1@ (@2@-@3@)'.format(
    cpp.get_id(),
    cpp.version(),
    host_machine.cpu_family(),
    host_machine.system(),
)

# Ревизия попадала в бинарь на одну сборку позже. version.cpp -- сгенерированный
# исходник, а meson включает такие в unity-блок и вешает их на объект ЗАВИСИМОСТЬЮ
# ПОРЯДКА (`|| version.cpp`): «сначала сгенерируй», но не «пересоберись, если
# изменилось». Дальше всё решал момент: ninja считает объект чистым на разборе
# графа, когда version.cpp ещё со старой ревизией, и только потом запускает
# генератор. Изменение уезжало в следующую сборку -- отсюда «ревизия старая, пока
# не сотрёшь бинарь». Лечится ниже отдельной целью с выключенным unity: там
# version.cpp -- настоящий вход компиляции, и порядок внутри одной сборки верный.
version_cpp = custom_target('version_gen',
  input: 'src/version.cpp.in',
  output: 'version.cpp',
  build_always_stale: true,
  command: [
    py3,
    files('tools/meson/generate_version.py'),
    '@INPUT@', '@OUTPUT@', git_rev, buildtype, features, compiler_id, meson.project_source_root()
  ]
)

if get_option('small_world')
    message('Setting up world data directories...')
    setup_cmd = run_command(py3, files('tools/meson/setup_world.py'), meson.project_build_root(), meson.project_source_root(), get_option('full_world_path'), check: true)
    message(setup_cmd.stdout().strip())
endif

main_sources = files(
  'src/engine/structs/blocking_queue.cpp', 
  'src/engine/core/heartbeat.cpp',
  'src/engine/core/heartbeat_commands.cpp',
  'src/gameplay/abilities/abilities_rollsystem.cpp',
  'src/gameplay/abilities/ability_chance.cpp',
  'src/administration/accounts.cpp',
  'src/engine/core/target_resolver.cpp',
  'src/engine/ui/cmd/do_sign.cpp',
  'src/engine/core/char_movement.cpp',
  'src/gameplay/communication/social.cpp',
  'src/gameplay/affects/affect_handler.cpp',
  'src/engine/ui/alias.cpp',
  'src/gameplay/economics/auction.cpp',
  'src/utils/backtrace.cpp',
  'src/administration/ban.cpp',
  'src/administration/privilege_db.cpp',
  'src/administration/dupe_check.cpp',
  'src/gameplay/communication/boards/boards_changelog_loaders.cpp',
  'src/gameplay/communication/boards/boards_constants.cpp',
  'src/gameplay/communication/boards/boards.cpp',
  'src/gameplay/communication/boards/boards_formatters.cpp',
  'src/gameplay/communication/boards/boards_types.cpp',
  'src/gameplay/mechanics/animate_dead.cpp',
  'src/gameplay/mechanics/bonus.cpp',
  'src/gameplay/mechanics/bonus_command_parser.cpp',
  'src/engine/boot/boot_constants.cpp',
  'src/engine/boot/boot_data_files.cpp',
  'src/engine/boot/boot_index.cpp',
  'src/engine/boot/legacy_files.cpp',
  'src/utils/cache.cpp',
  'src/gameplay/mechanics/celebrates.cpp',
  'src/engine/entities/char_data.cpp',
  'src/engine/entities/char_player.cpp',
  'src/gameplay/classes/pc_classes.cpp',
  'src/gameplay/classes/classes_spell_slots.cpp',
  'src/engine/ui/color.cpp',
  'src/engine/core/comm.cpp',
  'src/engine/ui/cmd_god/do_shutdown.cpp',
  'src/engine/ui/commands.cpp',
  'src/engine/core/config.cpp',
  'src/gameplay/core/constants.cpp',
  'src/gameplay/mechanics/corpse.cpp',
  'src/gameplay/quests/quest.cpp',
  'src/gameplay/quests/daily_quest.cpp',
  'src/engine/db/db.cpp',
  'src/gameplay/mechanics/deathtrap.cpp',
  'src/gameplay/mechanics/depot.cpp',
  'src/engine/db/description.cpp',
  'src/engine/scripting/dg_comm.cpp',
  'src/engine/scripting/dg_domination_helper.cpp',
  'src/engine/scripting/dg_db_scripts.cpp',
  'src/engine/scripting/dg_event.cpp',
  'src/engine/scripting/dg_handler.cpp',
  'src/engine/scripting/dg_affect_args.cpp',
  'src/engine/scripting/dg_misc.cpp',
  'src/engine/scripting/dg_mobcmd.cpp',
  'src/engine/scripting/dg_objcmd.cpp',
  'src/engine/scripting/dg_olc.cpp',
  'src/engine/scripting/dg_scripts.cpp',
  'src/engine/scripting/dg_triggers.cpp',
  'src/engine/scripting/dg_wldcmd.cpp',
  'src/engine/scripting/lua/lua_char_affects.cpp',
  'src/engine/scripting/lua/lua_char_fields.cpp',
  'src/engine/scripting/lua/lua_zones.cpp',
  'src/engine/scripting/lua/lua_entity_bindings.cpp',
  'src/engine/scripting/lua/lua_formatter.cpp',
  'src/engine/scripting/lua/lua_mud_api.cpp',
  'src/engine/scripting/lua/lua_script_engine.cpp',
  'src/engine/scripting/lua/lua_trigger_context.cpp',
  'src/engine/scripting/lua/lua_trigger_exec.cpp',
  'src/engine/scripting/lua/lua_utils.cpp',
  'src/engine/ui/cmd_god/do_luainfo.cpp',
  'src/gameplay/economics/dictionary.cpp',
  'src/utils/diskio.cpp',
  'src/gameplay/statistics/dps.cpp',
  'src/engine/entities/entities_constants.cpp',
  'src/engine/entities/mob_limits.cpp',
  'src/gameplay/economics/exchange.cpp',
  'src/gameplay/economics/trade_log.cpp',
  'src/engine/core/external_trigger.cpp',
  'src/gameplay/abilities/feats.cpp',
  'src/gameplay/abilities/feat_categories.cpp',
  'src/gameplay/abilities/feat_conditions.cpp',
  'src/gameplay/abilities/feat_timer.cpp',
  'src/gameplay/abilities/timed_abilities.cpp',
  'src/gameplay/fight/arena.cpp',
  'src/gameplay/mechanics/alignment.cpp',
  'src/gameplay/mechanics/condition.cpp',
  'src/gameplay/fight/fight.cpp',
  'src/gameplay/fight/fight_messages.cpp',
  'src/gameplay/fight/fight_hit.cpp',
  'src/gameplay/fight/fight_penalties.cpp',
  'src/gameplay/fight/fight_stuff.cpp',
  'src/utils/file_crc.cpp',
  'src/gameplay/core/genchar.cpp',
  'src/gameplay/mechanics/glory_const.cpp',
  'src/gameplay/mechanics/glory.cpp',
  'src/gameplay/mechanics/glory_misc.cpp',
  'src/gameplay/ai/graph.cpp',
  'src/engine/core/char_handler.cpp',
  'src/engine/core/obj_handler.cpp',
  'src/engine/db/help.cpp',
  'src/gameplay/clans/house.cpp',
  'src/gameplay/clans/house_exp.cpp',
  'src/gameplay/clans/ingr_chest_saver.cpp',
  'src/gameplay/clans/chest_saver.cpp',
  'src/gameplay/communication/ignores.cpp',
  'src/gameplay/communication/ignores_loader.cpp',
  'src/gameplay/crafting/im.cpp',
  'src/engine/ui/interpreter.cpp',
  'src/engine/ui/login.cpp',
  'src/gameplay/crafting/item_creation.cpp',
  'src/gameplay/core/game_limits.cpp',
  'src/gameplay/core/experience.cpp',
  'src/gameplay/core/obj_decay_manager.cpp',
  'src/utils/levenshtein.cpp',
  'src/gameplay/mechanics/liquid.cpp',
  'src/gameplay/mechanics/luck.cpp',
  'src/utils/logger.cpp',
  'src/gameplay/magic/magic.cpp',
  'src/gameplay/magic/material_components.cpp',
  'src/gameplay/magic/affect_wards.cpp',
  'src/gameplay/magic/action_damage.cpp',
  'src/gameplay/magic/action_affect.cpp',
  'src/gameplay/magic/action_unaffect.cpp',
  'src/gameplay/magic/action_points.cpp',
  'src/gameplay/magic/action_summon.cpp',
  'src/gameplay/magic/action_handlers.cpp',
  'src/gameplay/magic/action_context.cpp',
  'src/gameplay/magic/affect_triggers.cpp',
  'src/gameplay/magic/action_room_affect.cpp',
  'src/gameplay/magic/magic_items.cpp',
  'src/gameplay/affects/room_affects.cpp',
  'src/gameplay/magic/magic_utils.cpp',
  'src/gameplay/magic/spells.cpp',
  'src/gameplay/magic/spells_info.cpp',
  'src/gameplay/magic/spell_messages.cpp',
  'src/gameplay/magic/spell_trace.cpp',
  'src/gameplay/handlers/alter_bless.cpp',
  'src/gameplay/handlers/alter_curse.cpp',
  'src/gameplay/handlers/alter_invisible.cpp',
  'src/gameplay/handlers/alter_poison.cpp',
  'src/gameplay/handlers/alter_remove_curse.cpp',
  'src/gameplay/handlers/alter_enchant_weapon.cpp',
  'src/gameplay/handlers/alter_remove_poison.cpp',
  'src/gameplay/handlers/alter_fly.cpp',
  'src/gameplay/handlers/alter_acid.cpp',
  'src/gameplay/handlers/alter_repair.cpp',
  'src/gameplay/handlers/alter_timer_restore.cpp',
  'src/gameplay/handlers/alter_restoration.cpp',
  'src/gameplay/handlers/alter_light.cpp',
  'src/gameplay/handlers/alter_darkness.cpp',
  'src/gameplay/handlers/alter_weave_restore.cpp',
  'src/gameplay/handlers/create_weapon.cpp',
  'src/gameplay/handlers/create_armor.cpp',
  'src/gameplay/handlers/summon_tutelar.cpp',
  'src/gameplay/handlers/setup_keeper_stats.cpp',
  'src/gameplay/handlers/setup_firekeeper_stats.cpp',
  'src/gameplay/handlers/bone_commander.cpp',
  'src/gameplay/handlers/clone_cascade.cpp',
  'src/gameplay/handlers/handle_thunderstorm_tick.cpp',
  'src/gameplay/handlers/spell_create_water.cpp',
  'src/gameplay/handlers/spell_recall.cpp',
  'src/gameplay/handlers/spell_teleport.cpp',
  'src/gameplay/handlers/spell_relocate.cpp',
  'src/gameplay/handlers/spell_portal.cpp',
  'src/gameplay/handlers/spell_summon.cpp',
  'src/gameplay/handlers/spell_locate_object.cpp',
  'src/gameplay/handlers/spell_charm.cpp',
  'src/gameplay/handlers/spell_identify.cpp',
  'src/gameplay/handlers/spell_full_identify.cpp',
  'src/gameplay/handlers/spell_control_weather.cpp',
  'src/gameplay/handlers/spell_fear.cpp',
  'src/gameplay/handlers/spell_energydrain.cpp',
  'src/gameplay/handlers/spell_holystrike.cpp',
  'src/gameplay/handlers/spell_mental_shadow.cpp',
  'src/gameplay/core/remort.cpp',
  'src/gameplay/mechanics/summon.cpp',
  'src/gameplay/mechanics/portal.cpp',
  'src/gameplay/mechanics/identify.cpp',
  'src/gameplay/mechanics/magic_item.cpp',
  'src/gameplay/mechanics/resist.cpp',
  'src/gameplay/mechanics/saving.cpp',
  'src/gameplay/mechanics/antisaving.cpp',
  'src/gameplay/magic/points_intensity.cpp',
  'src/gameplay/magic/magic_temp_spells.cpp',
  'src/gameplay/communication/mail.cpp',
  'src/engine/ui/mapsystem.cpp',
  'src/gameplay/mechanics/meat_maker.cpp',
  'src/engine/olc/medit.cpp',
  'src/gameplay/ai/mobact.cpp',
  'src/gameplay/mechanics/mobmax.cpp',
  'src/gameplay/statistics/mob_stat.cpp',
  'src/engine/ui/modify.cpp',
  'src/administration/name_adviser.cpp',
  'src/gameplay/mechanics/named_stuff.cpp',
  'src/administration/names.cpp',
  'src/gameplay/mechanics/noob.cpp',
  'src/engine/entities/obj_data.cpp',
  'src/gameplay/mechanics/obj_enchant.cpp',
  'src/engine/db/obj_save.cpp',
  'src/gameplay/mechanics/obj_save_ext.cpp',
  'src/gameplay/mechanics/obj_sets.cpp',
  'src/gameplay/mechanics/inventory.cpp',
  'src/gameplay/mechanics/obj_sets_olc.cpp',
  'src/engine/olc/oedit.cpp',
  'src/engine/olc/vedun/vedun.cpp',
  'src/engine/olc/vedun/enum_registry.cpp',
  'src/engine/olc/vedun/scheme.cpp',
  'src/engine/olc/olc.cpp',
  'src/gameplay/communication/parcel.cpp',
  'src/utils/utils_parse.cpp',
  'src/administration/password.cpp',
  'src/gameplay/fight/pk.cpp',
  'src/gameplay/mechanics/player_races.cpp',
  'src/gameplay/mechanics/pc_race_messages.cpp',
  'src/administration/privilege.cpp',
  'src/third_party_libs/pugixml/pugixml.cpp',
  'src/gameplay/quests/quested.cpp',
  'src/utils/random.cpp',
  'src/engine/olc/redit.cpp',
  'src/gameplay/communication/remember.cpp',
  'src/gameplay/core/reset_stats.cpp',
  'src/engine/entities/room_data.cpp',
  'src/gameplay/mechanics/sets_drop.cpp',
  'src/gameplay/economics/shop_ext.cpp',
  'src/administration/shutdown_parameters.cpp',
  'src/gameplay/skills/skills.cpp',
  'src/gameplay/skills/character_skills.cpp',
  'src/gameplay/skills/skills_info.cpp',
  'src/gameplay/skills/skill_cap.cpp',
  'src/gameplay/skills/skill_messages.cpp',
  'src/gameplay/abilities/feat_messages.cpp',
  'src/gameplay/core/entity_names.cpp',
  'src/gameplay/communication/spam.cpp',
  'src/gameplay/ai/spec_assign.cpp',
  'src/gameplay/ai/spec_assign_reload.cpp',
  'src/gameplay/ai/spec_procs.cpp',
  'src/gameplay/ai/special_messages.cpp',
  'src/gameplay/ai/subcmd_resolver.cpp',
  'src/engine/network/descriptor_data.cpp',
  'src/gameplay/mechanics/stuff.cpp',
  'src/gameplay/mechanics/initiative.cpp',
  'src/utils/id_converter.cpp',
  'src/utils/utils_time.cpp',
  'src/utils/accum_profiler.cpp',
  'src/gameplay/mechanics/title.cpp',
  'src/gameplay/statistics/top.cpp',
  'src/utils/utils.cpp',
  'src/utils/utf8.cpp',
  'src/utils/native_text.cpp',
  'src/utils/utils_encoding.cpp',
  'src/utils/translit_koi8.cpp',
  'src/gameplay/mechanics/weather.cpp',
  'src/engine/olc/zedit.cpp',
  'src/utils/utils_string.cpp',
  'src/utils/run_script.cpp',
  'src/utils/mud_string.cpp',
  'src/engine/db/world_objects.cpp',
  'src/engine/db/obj_prototypes.cpp',
  'src/engine/db/id.cpp',
  'src/engine/db/utils_find_obj_id_by_vnum.cpp',
  'src/engine/db/global_objects.cpp',
  'src/engine/boot/state_manager.cpp',
  'src/gameplay/economics/shops_implementation.cpp',
  'src/engine/db/world_characters.cpp',
  'src/utils/utils_debug.cpp',
  'src/engine/structs/compact_trie.cpp',
  'src/engine/entities/zone.cpp',
  'src/engine/entities/zone_types.cpp',
  'src/gameplay/mechanics/strengthening.cpp',
  'src/gameplay/skills/backstab.cpp',
  'src/gameplay/skills/bash.cpp',
  'src/gameplay/skills/stun.cpp',
  'src/gameplay/skills/resque.cpp',
  'src/gameplay/skills/kick.cpp',
  'src/gameplay/skills/strangle.cpp',
  'src/gameplay/skills/chopoff.cpp',
  'src/gameplay/skills/disarm.cpp',
  'src/gameplay/skills/overhelm.cpp',
  'src/gameplay/skills/ironwind.cpp',
  'src/gameplay/skills/throw.cpp',
  'src/gameplay/skills/mighthit.cpp',
  'src/gameplay/skills/shield_block.cpp',
  'src/gameplay/skills/parry.cpp',
  'src/gameplay/skills/pick.cpp',
  'src/gameplay/mechanics/poison.cpp',
  'src/gameplay/skills/protect.cpp',
  'src/gameplay/skills/expendientcut.cpp',
  'src/gameplay/skills/turnundead.cpp',
  'src/gameplay/skills/townportal.cpp',
  'src/gameplay/mechanics/rune_stones.cpp',
	'src/gameplay/mechanics/service_zones.cpp',
  'src/gameplay/skills/manadrain.cpp',
  'src/gameplay/skills/warcry.cpp',
  'src/gameplay/skills/identify.cpp',
  'src/gameplay/skills/relocate.cpp',
  'src/gameplay/mechanics/follow.cpp',
  'src/gameplay/mechanics/mount.cpp',
  'src/gameplay/mechanics/room_capacity.cpp',
  'src/gameplay/fight/assist.cpp',
  'src/engine/ui/cmd/do_kill.cpp',
  'src/engine/ui/cmd/do_style.cpp',
  'src/gameplay/fight/common.cpp',
  'src/gameplay/fight/group_formation.cpp',
  'src/engine/ui/cmd/do_retreat.cpp',
  'src/engine/ui/cmd/do_order.cpp',
  'src/engine/ui/cmd/do_mercenary.cpp',
  'src/gameplay/affects/affect_data.cpp',
  'src/gameplay/affects/obj_affects.cpp',
  'src/gameplay/affects/mobile_affect_update_profiler.cpp',
  'src/gameplay/affects/player_affect_update_profiler.cpp',
  'src/gameplay/skills/track.cpp',
  'src/engine/ui/cmd/do_flee.cpp',
  'src/engine/ui/cmd/do_hire.cpp',
  'src/engine/ui/cmd/do_telegram.cpp',
  'src/engine/ui/cmd_god/do_stat.cpp',
  'src/engine/ui/cmd_god/do_godtest.cpp',
  'src/engine/ui/cmd/do_learn.cpp',
  'src/engine/ui/cmd/do_forget.cpp',
  'src/engine/ui/cmd/do_memorize.cpp',
  'src/engine/ui/cmd/do_create.cpp',
  'src/engine/ui/cmd/do_mixture.cpp',
  'src/engine/ui/cmd/do_cast.cpp',
  'src/engine/ui/cmd/do_employ.cpp',
  'src/engine/ui/cmd/do_follow.cpp',
  'src/engine/structs/flag_data.cpp',
  'src/engine/structs/bitset_flags.cpp',
  'src/gameplay/crafting/jewelry.cpp',
  'src/gameplay/crafting/mining.cpp',
  'src/gameplay/classes/classes_constants.cpp',
  'src/engine/structs/extra_description.cpp',
  'src/gameplay/communication/insult.cpp',
  'src/gameplay/abilities/abilities_info.cpp',
  'src/gameplay/abilities/abilities_constants.cpp',
  'src/gameplay/classes/pc_classes_info.cpp',
  'src/engine/ui/objects_filter.cpp',
  'src/engine/structs/info_container.cpp',
  'src/utils/parser_wrapper.cpp',
  'src/engine/boot/cfg_manager.cpp',
  'src/gameplay/affects/affect_contants.cpp',
  'src/gameplay/affects/equipment_affects.cpp',
  'src/engine/ui/cmd_god/do_users.cpp',
  'src/engine/ui/table_wrapper.cpp',
  'src/engine/ui/cmd/do_score.cpp',
  'src/gameplay/magic/spells_constants.cpp',
  'src/gameplay/mechanics/mem_queue.cpp',
  'src/engine/ui/cmd_god/do_show.cpp',
  'src/engine/ui/cmd/do_drop.cpp',
  'src/gameplay/skills/skinning.cpp',
  'src/gameplay/skills/repair.cpp',
  'src/gameplay/skills/poisoning.cpp',
  'src/engine/ui/cmd/do_give.cpp',
  'src/engine/ui/cmd/do_trample.cpp',
  'src/gameplay/skills/campfire.cpp',
  'src/gameplay/skills/firstaid.cpp',
  'src/gameplay/skills/sharpening.cpp',
  'src/gameplay/skills/armoring.cpp',
  'src/engine/ui/cmd/do_get.cpp',
  'src/engine/ui/cmd/do_equip.cpp',
  'src/engine/ui/cmd/do_put.cpp',
  'src/engine/ui/cmd/do_remove.cpp',
  'src/engine/ui/cmd/do_eat.cpp',
  'src/engine/ui/cmd_god/do_inspect.cpp',
  'src/engine/ui/cmd_god/do_crcsavecheck.cpp',
	'src/engine/ui/cmd_god/do_mark.cpp',
  'src/gameplay/crafting/fry.cpp',
  'src/engine/ui/cmd/do_refill.cpp',
  'src/gameplay/mechanics/guilds.cpp',
  'src/gameplay/mechanics/guild_messages.cpp',
  'src/gameplay/mechanics/rune_spells.cpp',
  'src/engine/ui/cmd/do_features.cpp',
  'src/engine/ui/cmd/do_spells.cpp',
  'src/engine/ui/cmd/do_skills.cpp',
  'src/gameplay/economics/currencies.cpp',
  'src/gameplay/skills/spell_capable.cpp',
  'src/gameplay/skills/lightwalk.cpp',
  'src/gameplay/skills/death_rage.cpp',
  'src/gameplay/skills/animal_master.cpp',
  'src/gameplay/skills/fit.cpp',
  'src/gameplay/abilities/talents_effects.cpp',
  'src/gameplay/abilities/feats_constants.cpp',
  'src/gameplay/abilities/abilities_items_set.cpp',
  'src/gameplay/abilities/talents_actions.cpp',
  'src/gameplay/skills/slay.cpp',
  'src/gameplay/skills/charge.cpp',
  'src/gameplay/skills/dazzle.cpp',
  'src/gameplay/communication/offtop.cpp',
  'src/gameplay/mechanics/dead_load.cpp',
  'src/gameplay/mechanics/city_guards.cpp',
  'src/engine/ui/cmd/do_remort.cpp',
  'src/gameplay/mechanics/dungeons.cpp',
  'src/engine/ui/cmd_god/do_tabulate.cpp',
  'src/engine/ui/cmd_god/do_reload.cpp',
  'src/gameplay/mechanics/mob_races.cpp',
  'src/engine/ui/cmd_god/do_set.cpp',
  'src/gameplay/mechanics/piety.cpp',
  'src/gameplay/mechanics/stable_objs.cpp',
  'src/gameplay/mechanics/treasure_cases.cpp',
  'src/gameplay/mechanics/cities.cpp',
  'src/gameplay/mechanics/regions.cpp',
  'src/gameplay/mechanics/region_messages.cpp',
  'src/engine/ui/system_messages.cpp',
  'src/gameplay/mechanics/cities_messages.cpp',
  'src/engine/ui/cmd/do_affects.cpp',
  'src/engine/ui/cmd/do_toggle.cpp',
  'src/engine/ui/cmd/do_mode.cpp',
  'src/engine/ui/cmd/do_levels.cpp',
  'src/engine/ui/cmd/do_where.cpp',
  'src/engine/ui/cmd/do_who.cpp',
  'src/engine/ui/cmd/do_enter.cpp',
  'src/engine/ui/cmd/do_sleep.cpp',
  'src/engine/ui/cmd/do_wake.cpp',
  'src/engine/ui/cmd/do_bandage.cpp',
  'src/engine/ui/cmd/do_consider.cpp',
  'src/engine/ui/cmd/do_exits.cpp',
  'src/gameplay/mechanics/sight.cpp',
  'src/engine/ui/cmd/do_look.cpp',
  'src/engine/ui/cmd/do_examine.cpp',
  'src/engine/ui/cmd/do_peer.cpp',
  'src/engine/ui/cmd/do_look_around.cpp',
  'src/engine/ui/cmd/do_inventory.cpp',
  'src/engine/ui/cmd/do_equipment.cpp',
  'src/engine/ui/cmd/do_listen.cpp',
  'src/engine/ui/cmd/do_zone.cpp',
  'src/gameplay/ai/mob_memory.cpp',
  'src/engine/network/logon.cpp',
  'src/engine/ui/cmd_god/do_ban.cpp',
  'src/engine/ui/cmd_god/do_proxy.cpp',
  'src/administration/proxy.cpp',
  'src/engine/ui/cmd_god/do_print_armor.cpp',
  'src/engine/ui/cmd_god/do_forcetime.cpp',
  'src/engine/ui/cmd_god/do_liblist.cpp',
  'src/engine/ui/cmd_god/do_wizutil.cpp',
  'src/administration/punishments.cpp',
  'src/engine/ui/cmd_god/do_wiznet.cpp',
  'src/engine/ui/cmd_god/do_force.cpp',
  'src/engine/ui/cmd_god/do_invisible.cpp',
  'src/engine/ui/cmd_god/do_set_all.cpp',
  'src/utils/grammar/cases.cpp',
  'src/utils/grammar/declensions.cpp',
  'src/utils/grammar/gender.cpp',
  'src/engine/core/iosystem.cpp',
  'src/gameplay/mechanics/groups.cpp',
  'src/gameplay/statistics/money_drop.cpp',
  'src/gameplay/statistics/zone_exp.cpp',
  'src/gameplay/communication/talk.cpp',
  'src/engine/ui/cmd_god/do_echo.cpp',
  'src/gameplay/core/base_stats.cpp',
  'src/gameplay/core/basic_values.cpp',
  'src/engine/ui/cmd/do_camouflage.cpp',
  'src/engine/ui/cmd/do_hide.cpp',
  'src/engine/ui/cmd/do_steal.cpp',
  'src/engine/ui/cmd/do_group.cpp',
  'src/engine/ui/cmd/do_ungroup.cpp',
  'src/engine/ui/cmd_god/do_beep.cpp',
  'src/engine/ui/cmd/do_pray.cpp',
  'src/engine/ui/cmd/do_recall.cpp',
  'src/engine/ui/cmd/do_display.cpp',
  'src/engine/ui/cmd/do_wimpy.cpp',
  'src/engine/ui/cmd/do_quit.cpp',
  'src/engine/ui/cmd/do_courage.cpp',
  'src/engine/ui/cmd/do_sneak.cpp',
  'src/engine/ui/cmd/do_visible.cpp',
  'src/engine/ui/cmd/do_save.cpp',
  'src/engine/ui/cmd/do_summon.cpp',
  'src/engine/ui/cmd/do_antigods.cpp',
  'src/gameplay/mechanics/illumination.cpp',
  'src/gameplay/mechanics/awake.cpp',
  'src/gameplay/statistics/char_stat.cpp',
  'src/engine/ui/cmd/do_mystat.cpp',
  'src/engine/ui/cmd/do_weather.cpp',
  'src/engine/ui/cmd/do_statistic.cpp',
  'src/engine/ui/cmd/do_time.cpp',
  'src/engine/ui/cmd/do_diagnose.cpp',
  'src/engine/ui/cmd/do_commands.cpp',
  'src/engine/ui/cmd/do_who_am_i.cpp',
  'src/engine/ui/cmd/do_generic_page.cpp',
  'src/engine/ui/cmd/do_gold.cpp',
  'src/engine/ui/cmd/do_money.cpp',
  'src/engine/ui/cmd/do_check_invoice.cpp',
  'src/gameplay/communication/check_invoice.cpp',
  'src/engine/ui/cmd/do_quest.cpp',
  'src/engine/ui/cmd/do_write.cpp',
  'src/engine/ui/cmd/do_group_say.cpp',
  'src/engine/ui/cmd/do_say.cpp',
  'src/engine/ui/cmd/do_ignore.cpp',
  'src/engine/ui/cmd/do_reply.cpp',
  'src/engine/ui/cmd/do_tell.cpp',
  'src/engine/ui/cmd/do_offtop.cpp',
  'src/engine/ui/cmd/do_pray_gods.cpp',
  'src/engine/ui/cmd/do_gen_comm.cpp',
  'src/engine/ui/cmd/do_spec_comm.cpp',
  'src/engine/ui/cmd/do_mobshout.cpp',
  'src/engine/ui/cmd/do_page.cpp',
  'src/engine/ui/cmd/do_rest.cpp',
  'src/engine/ui/cmd/do_sit.cpp',
  'src/engine/ui/cmd/do_stand.cpp',
  'src/gameplay/mechanics/doors.cpp',
  'src/engine/ui/cmd/do_gen_door.cpp',
  'src/gameplay/skills/throwout.cpp',
  'src/gameplay/skills/frenzy.cpp',
  'src/engine/ui/cmd_god/do_zreset.cpp',
  'src/engine/ui/cmd_god/do_dc.cpp',
  'src/engine/ui/cmd_god/do_advance.cpp',
  'src/engine/ui/cmd_god/do_debug_queues.cpp',
  'src/engine/ui/cmd_god/do_glory.cpp',
  'src/administration/karma.cpp',
  'src/engine/ui/cmd_god/do_arena_restore.cpp',
  'src/engine/ui/cmd_god/do_load.cpp',
  'src/engine/ui/cmd_god/do_overstuff.cpp',
  'src/engine/ui/cmd_god/do_zclear.cpp',
  'src/engine/ui/cmd_god/do_delete_obj.cpp',
  'src/engine/ui/cmd_god/do_rent_search.cpp',
  'src/engine/ui/cmd_god/do_show_zone_stat.cpp',
  'src/engine/ui/cmd_god/do_occupation.cpp',
  'src/engine/ui/cmd_god/do_send.cpp',
  'src/engine/ui/cmd_god/do_at_room.cpp',
  'src/engine/ui/cmd_god/do_unfreeze.cpp',
  'src/engine/ui/cmd_god/do_goto.cpp',
  'src/engine/ui/cmd_god/do_teleport.cpp',
  'src/engine/ui/cmd_god/do_snoop.cpp',
  'src/engine/ui/cmd_god/do_switch.cpp',
  'src/engine/ui/cmd_god/do_vstat.cpp',
  'src/engine/ui/cmd_god/do_purge.cpp',
  'src/engine/ui/cmd_god/do_syslog.cpp',
  'src/engine/ui/cmd_god/do_restore.cpp',
  'src/engine/ui/cmd_god/do_gecho.cpp',
  'src/engine/ui/cmd_god/do_poof_msg.cpp',
  'src/engine/ui/cmd_god/do_profile.cpp',
  'src/engine/ui/cmd_god/do_wizlock.cpp',
  'src/engine/ui/cmd_god/do_date.cpp',
  'src/engine/ui/cmd_god/do_last.cpp',
  'src/engine/ui/cmd_god/do_sdemigods.cpp',
  'src/engine/ui/cmd_god/do_spellstat.cpp',
  'src/gameplay/statistics/spell_usage.cpp',
  'src/engine/ui/cmd_god/do_loadstat.cpp',
  'src/engine/ui/cmd_god/do_sanitize.cpp',
  'src/engine/ui/cmd/do_alias.cpp',
  'src/engine/ui/cmd/do_drink.cpp',
  'src/engine/ui/cmd/do_drunkoff.cpp',
  'src/engine/ui/cmd/do_pour.cpp',
  'src/engine/ui/cmd/do_hidemove.cpp',
  'src/engine/ui/cmd/do_move.cpp',
  'src/gameplay/mechanics/hide.cpp',
  'src/gameplay/mechanics/boat.cpp',
  'src/gameplay/mechanics/minions.cpp',
  'src/gameplay/mechanics/armor.cpp',
  'src/gameplay/skills/leadership.cpp',
  'src/gameplay/skills/punctual_style.cpp',
  'src/gameplay/mechanics/equipment.cpp',
  'src/gameplay/skills/intercept.cpp',
  'src/gameplay/skills/deviate.cpp',
  'src/gameplay/skills/multyparry.cpp',
  'src/gameplay/mechanics/damage.cpp',
  'src/gameplay/mechanics/tutelar.cpp',
  'src/gameplay/skills/addshot.cpp',
  'src/engine/db/player_index.cpp',
  'src/gameplay/classes/mob_classes_info.cpp',
  'src/gameplay/classes/mob_autobalance.cpp',
  'src/gameplay/classes/mob_cleaning_rules.cpp',
  'src/gameplay/classes/recalc_mob_params_by_vnum.cpp',
  'src/engine/scripting/trigger_indenter.cpp',
  # Logging
  'src/utils/logging/file_log_sender.cpp',
  'src/utils/logging/log_manager.cpp',
  # Tracing & Observability
  'src/utils/tracing/trace_manager.cpp',
  'src/utils/thread_pool.cpp',
  'src/engine/observability/provider.cpp',
  'src/engine/observability/metrics.cpp',
  'src/engine/observability/helpers.cpp',
  # Event sink (issue #2967 balance simulator): in-process event fanout +
  # JSONL file writer. Always compiled -- damage.cpp / fight_hit.cpp call
  # observability::HasAnyEventSink() unconditionally (NoOp in prod).
  'src/engine/observability/event_sink.cpp',
  'src/engine/observability/file_event_sink.cpp',
  # World Data Sources
  'src/engine/db/world_checksum.cpp',
  'src/engine/db/world_revision.cpp',
  'src/engine/db/world_data_source_manager.cpp',
  'src/engine/db/zone_reload.cpp',
  'src/engine/db/legacy_world_data_source.cpp',
  'src/engine/db/world_data_source_base.cpp',
  'src/engine/network/naws.cpp',
  'src/engine/db/trigger_type_names.cpp',
  'src/engine/db/yaml_error_context.cpp',
  'src/engine/db/composite_world_data_source.cpp',
  # Crafting
  'src/gameplay/crafting/craft_commands.cpp',
  'src/gameplay/crafting/craft.cpp',
  'src/gameplay/crafting/craft_logger.cpp',
  'src/gameplay/crafting/craft_static.cpp'
)

msdp_sources = files(
    'src/engine/network/msdp/msdp.cpp',
    'src/engine/network/msdp/msdp_parser.cpp',
    'src/engine/network/msdp/msdp_constants.cpp',
    'src/engine/network/msdp/msdp_reporters.cpp',
    'src/engine/network/msdp/msdp_senders.cpp'
)

if get_option('scripting')
    main_sources += files('src/engine/scripting/scripting.cpp')
endif

if admin_api_opt
    main_sources += files(
        'src/engine/network/admin_api.cpp',
        'src/engine/network/admin_api/json_helpers.cpp',
        'src/engine/network/admin_api/serializers.cpp',
        'src/engine/network/admin_api/parsers.cpp',
        'src/engine/network/admin_api/crud_handlers.cpp',
    )
endif

if sqlite_opt != 'disabled'
    main_sources += files(
        'src/engine/db/sqlite_world_data_source.cpp',
        'src/engine/db/sqlite_world_data_source_freshness.cpp'
    )
endif

if yaml_opt != 'disabled'
    main_sources += files(
        'src/engine/db/yaml_world_data_source.cpp',
        'src/engine/db/yaml_world_data_source_freshness.cpp',
        'src/engine/db/dictionary_loader.cpp'
    )
endif

if otel_opt != 'disabled'
    main_sources += files(
        'src/engine/observability/trace_sender.cpp',
        'src/engine/observability/traces.cpp',
        'src/engine/observability/log_sender.cpp'
    )
endif

use_pch = get_option('use_pch')

pch_headers = []
if use_pch
    pch_headers = ['src/pch.h']
endif

# Отдельная цель ради unity=off: только так сгенерированный version.cpp становится
# прямым входом компиляции, а не зависимостью порядка (см. version_gen выше).
# link_whole вкладывает объект прямо в libcircle -- иначе две статические библиотеки
# ссылались бы друг на друга (version.cpp зовёт SendMsgToChar, а ShowBuildInfo зовут
# из команд), и порядок архивов при линковке стал бы важен.
version_lib = static_library('circle_version',
    version_cpp,
    include_directories: include_directories('src'),
    dependencies: dependencies,
    cpp_args: project_args,
    override_options: profile_target_opts + ['unity=off']
)

circle_lib = static_library('circle',
    [main_sources, msdp_sources],
    include_directories: include_directories('src'),
    dependencies: dependencies,
    cpp_args: project_args,
    override_options: profile_target_opts,
    link_whole: version_lib,
    cpp_pch: pch_headers
)

circle_dep = declare_dependency(
    link_with: circle_lib,
    include_directories: include_directories('src'),
    dependencies: dependencies,
    compile_args: project_args,
)

gtest_opt = get_option('gtest')
if get_option('build_tests')
    subdir('tests')
endif

circle_ex = executable('circle',
    'src/main.cpp',
    dependencies: [dependencies, circle_dep],
    install: true,
    export_dynamic: true,
    override_options: profile_target_opts
)

# Headless balance simulator (issue #2967). Reuses the engine via circle_dep
# without the network layer. See src/simulator/README for the design.
# Requires YAML: the simulator parses YAML scenarios, and the project is
# migrating toward YAML world data anyway.
if yaml_opt != 'disabled'
    mud_sim_ex = executable('mud-sim',
        files(
            'src/simulator/character_builder.cpp',
            'src/simulator/main.cpp',
            'src/simulator/scenario_loader.cpp',
            'src/simulator/scenario_runner.cpp',
        ),
        dependencies: [dependencies, circle_dep],
        export_dynamic: true,
        override_options: profile_target_opts
    )
endif

summary({
    'Build Type':      buildtype,
    'Git Revision':    git_rev,
}, section: 'Project')

summary({
    'Build Tests':     get_option('build_tests'),
    'Precompiled headers':     use_pch,
    'Unity build': get_option('unity'),
    'Coverage':        get_option('b_coverage'),
    'ASan':            get_option('with_asan'),
    'Scripting':       get_option('scripting'),
    'Crypt': has_crypt,
    'Admin API':       get_option('admin_api'),
    'Epoll':           epoll_enabled,
    'Linker':          linker_choice != '' ? linker_choice : 'default',
}, section: 'Features')

summary({
    'zlib':            zlib_opt,
    'iconv':           iconv_opt,
    'Boost':           boost_opt,
    'fmt':             fmt_opt,
    'gtest':             gtest_opt,
    'LuaJIT':          luajit_opt,
    'Lua formatter':   lua_formatter_enabled,
    'SQLite':          sqlite_opt,
    'YAML':            yaml_opt,
    'Telegram':        telegram_opt,
    'OpenTelemetry':   otel_opt,
}, section: 'Dependencies')
