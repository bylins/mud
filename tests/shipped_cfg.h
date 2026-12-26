#ifndef BYLINS_TESTS_SHIPPED_CFG_H_
#define BYLINS_TESTS_SHIPPED_CFG_H_

#include <gtest/gtest.h>

// Проверка самого боевого конфига (lib/cfg): без него тест пропускается, а не падает. Боевых
// конфигов в дереве может не быть -- тогда тесты идут на маленьких конфигах из tests/data/cfg,
// а проверять боевой файл не на чем. SHIPPED_CFG выставляет tests/meson.build.
#define REQUIRE_SHIPPED_CFG() \
	do { \
		if (!SHIPPED_CFG) { \
			GTEST_SKIP() << "нет боевых конфигов lib/cfg"; \
		} \
	} while (0)

#endif // BYLINS_TESTS_SHIPPED_CFG_H_
