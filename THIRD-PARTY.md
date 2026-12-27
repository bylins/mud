# Сторонние компоненты

Проект использует сторонние библиотеки, перечисленные ниже. Все они подключаются как
Meson-сабпроекты: исходники подгружаются из оригинальных репозиториев при необходимости, `subprojects/*.wrap` фиксируют версию, ревизию и ссылку на исходный код. Полные тексты лицензий лежат в самих библиотеках.

| Библиотека | Версия | Лицензия | Авторы / правообладатели |
|---|---|---|---|
| [crypt](https://github.com/michaeldipperstein/crypt) | `cef73ca8` | public domain (Unlicense) | Michael Dipperstein |
| [EmmyLuaCodeStyle](https://github.com/CppCXY/EmmyLuaCodeStyle) | 1.6.0 | MIT | CppCXY, 2022 |
| [{fmt}](https://github.com/fmtlib/fmt) | 12.2.1 | MIT | Victor Zverovich и участники, 2012-наст. вр. |
| [GoogleTest](https://github.com/google/googletest) | 1.18.0 | BSD-3-Clause | Google Inc., 2008 |
| [libfort](https://github.com/seleznevae/libfort) | 0.5.2 | MIT | Seleznev Anton, 2017-2026 |
| [LuaJIT](https://luajit.org/) | 2.1 (`b82d612f`) | MIT | Mike Pall, 2005-2026 |
| [nlohmann/json](https://github.com/nlohmann/json) | 3.12.0 | MIT | Niels Lohmann, 2013-2025 |
| [pugixml](https://pugixml.org/) | 1.16 | MIT | Arseny Kapoulkine, 2006-2026 |
| [sol2](https://github.com/ThePhD/sol2) | 3.3.0 | MIT | Rapptz, ThePhD и участники, 2013-2022 |
| [SQLite](https://sqlite.org/) | 3.54.1 | public domain | SQLite authors |
| [yaml-cpp](https://github.com/jbeder/yaml-cpp) | 0.9.0 | MIT | Jesse Beder, 2008-2015 |
| [zlib](https://zlib.net/) | 1.4 | zlib | Jean-loup Gailly и Mark Adler, 1995-2026 |

## Наши изменения

Патчи лежат в `subprojects/packagefiles/`. Мы изменяем исходники следующих библиотек:

- libfort - собственные ANSI-цвета, разделитель `:` в `FT_EMPTY2_STYLE` и явные C-касты для MSVC;
- {fmt} - `operator~` для запасного `uint128`, без которого не собираются 32-битные цели;
- LuaJIT - `_GNU_SOURCE` для GNU-целей, флаги MSVC для host-части и явные приведения типов;
- sol2 - исправления emplace, определения компилятора и неявных преобразований в `unicode.hpp`;
- EmmyLuaCodeStyle - недостающие include.

Остальные библиотеки используются без изменений исходного кода. Настройки сборки и
обёртки для Meson правками библиотек не считаются.

GoogleTest подключается только при `-Dbuild_tests=true`. EmmyLuaCodeStyle используется
только при включённом LuaJIT и `-Dlua_formatter=true`.

## Системные библиотеки

Не входят в исходники проекта и не распространяются вместе с ним, но могут быть нужны
для сборки и работы: OpenSSL, libcurl, expat, gettext, а также zlib, SQLite, iconv и
crypt, если они берутся из системы. Их условия определяются установленными пакетами.

## Основа движка

"Былины" выросли из CircleMUD, который, в свою очередь, происходит от DikuMUD. Условия
использования этого кода - в [LICENSE](LICENSE), там же перечислены авторы обеих систем и
разработчики "Былин".
