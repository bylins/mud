// Автобаланс зоны (issue #4362): поля зоны autobalance / autobalance_remort_min / autobalance_remort_max.
// Проверяется приведение диапазона, чтение и запись в SQLite (и дополнение старой базы) и то, что YAML-зона читает поля, пишет их обратно и не пишет вовсе,
// если автобаланс не задан (файлы остальных зон при сохранении не меняются).

#include "engine/entities/mob_limits.h"
#include "engine/entities/zone.h"
#include "engine/db/global_objects.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <random>
#include <string>

namespace {

// Уникальная часть имени временного файла: getpid() из <unistd.h> на Windows нет.
std::string UniqueSuffix() {
	return std::to_string(std::random_device{}());
}

} // namespace

TEST(ZoneAutobalance, NormalizeKeepsValidRange) {
	ZoneData zone;
	zone.autobalance_remort_min = 3;
	zone.autobalance_remort_max = 9;
	NormalizeAutobalanceRemorts(zone);
	EXPECT_EQ(zone.autobalance_remort_min, 3);
	EXPECT_EQ(zone.autobalance_remort_max, 9);
}

TEST(ZoneAutobalance, NormalizeClampsAndOrders) {
	ZoneData zone;
	zone.autobalance_remort_min = -5;
	zone.autobalance_remort_max = mob_limits::kRemort.max + 50;
	NormalizeAutobalanceRemorts(zone);
	EXPECT_EQ(zone.autobalance_remort_min, mob_limits::kRemort.min);
	EXPECT_EQ(zone.autobalance_remort_max, mob_limits::kRemort.max);

	zone.autobalance_remort_min = 10;
	zone.autobalance_remort_max = 4;
	NormalizeAutobalanceRemorts(zone);
	EXPECT_EQ(zone.autobalance_remort_min, 10);
	EXPECT_EQ(zone.autobalance_remort_max, 10);
}

#ifdef HAVE_YAML

#include "engine/db/yaml_world_data_source.h"
// Деструктор источника встроенный и удаляет пул потоков: тип пула нужен целиком.
#include "utils/thread_pool.h"

namespace {

namespace fs = std::filesystem;

class ZoneAutobalanceYaml : public ::testing::Test {
 protected:
	void SetUp() override {
		saved_zones_.swap(zone_table);
		dir_ = fs::temp_directory_path() / ("zone_autobalance_" + UniqueSuffix());
		fs::remove_all(dir_);
		fs::create_directories(dir_ / "zones" / "100");
		const fs::path world = fs::path(BYLINS_SOURCE_ROOT) / "lib.template" / "worlddata" / "world";
		fs::copy(world / "dictionaries", dir_ / "dictionaries", fs::copy_options::recursive);
		fs::copy_file(world / "world_config.yaml", dir_ / "world_config.yaml");
		std::ofstream(dir_ / "zones" / "index.yaml") << "zones:\n- 100\n";
	}

	void TearDown() override {
		zone_table.swap(saved_zones_);
		fs::remove_all(dir_);
	}

	void WriteZone(const std::string &extra) {
		std::ofstream(dir_ / "zones" / "100" / "zone.yaml")
			<< "name: Test zone\n"
			   "top_room: 10099\n"
			   "lifespan: 10\n"
			   "reset_mode: 2\n"
			   "reset_idle: 0\n"
			<< extra;
	}

	std::string ReadZoneFile() const {
		std::ifstream in(dir_ / "zones" / "100" / "zone.yaml");
		std::stringstream ss;
		ss << in.rdbuf();
		return ss.str();
	}

	fs::path dir_;
	ZoneTable saved_zones_;
};

TEST_F(ZoneAutobalanceYaml, ReadsAndWritesBack) {
	WriteZone("autobalance: 1\nautobalance_remort_min: 5\nautobalance_remort_max: 12\n");
	world_loader::YamlWorldDataSource source(dir_.string());
	source.LoadZones();
	ASSERT_EQ(zone_table.size(), 1u);
	EXPECT_TRUE(zone_table[0].autobalance);
	EXPECT_EQ(zone_table[0].autobalance_remort_min, 5);
	EXPECT_EQ(zone_table[0].autobalance_remort_max, 12);

	zone_table[0].autobalance_remort_max = 20;
	source.SaveZone(0);
	zone_table.clear();
	world_loader::YamlWorldDataSource reread(dir_.string());
	reread.LoadZones();
	ASSERT_EQ(zone_table.size(), 1u);
	EXPECT_TRUE(zone_table[0].autobalance);
	EXPECT_EQ(zone_table[0].autobalance_remort_min, 5);
	EXPECT_EQ(zone_table[0].autobalance_remort_max, 20);
}

TEST_F(ZoneAutobalanceYaml, AbsentKeysMeanOffAndAreNotWritten) {
	WriteZone("");
	world_loader::YamlWorldDataSource source(dir_.string());
	source.LoadZones();
	ASSERT_EQ(zone_table.size(), 1u);
	EXPECT_FALSE(zone_table[0].autobalance);
	EXPECT_EQ(zone_table[0].autobalance_remort_min, 0);
	EXPECT_EQ(zone_table[0].autobalance_remort_max, 0);

	source.SaveZone(0);
	EXPECT_EQ(ReadZoneFile().find("autobalance"), std::string::npos);
}

TEST_F(ZoneAutobalanceYaml, OutOfRangeIsClampedOnLoad) {
	WriteZone("autobalance: 1\nautobalance_remort_min: 8\nautobalance_remort_max: 3\n");
	world_loader::YamlWorldDataSource source(dir_.string());
	source.LoadZones();
	ASSERT_EQ(zone_table.size(), 1u);
	EXPECT_EQ(zone_table[0].autobalance_remort_min, 8);
	EXPECT_EQ(zone_table[0].autobalance_remort_max, 8);
}

} // namespace

#endif // HAVE_YAML

#ifdef HAVE_SQLITE

#include "engine/db/sqlite_world_data_source.h"

#include <sqlite3.h>

namespace {

namespace fs = std::filesystem;

class ZoneAutobalanceSqlite : public ::testing::Test {
 protected:
	void SetUp() override {
		saved_zones_.swap(zone_table);
		db_ = fs::temp_directory_path() / ("zone_autobalance_" + UniqueSuffix() + ".db");
		fs::remove(db_);
		{
			// Пустая база: источник сам заводит схему (EnsureCoreSchema через IsWritable).
			world_loader::SqliteWorldDataSource bootstrap(db_.string());
			ASSERT_TRUE(bootstrap.IsWritable());
		}
		Exec("INSERT INTO zones (vnum, name, top_room, lifespan, reset_mode) VALUES (100, 'Test zone', 10099, 10, 2);");
	}

	void TearDown() override {
		zone_table.swap(saved_zones_);
		fs::remove(db_);
	}

	void Exec(const std::string &sql) {
		sqlite3 *db = nullptr;
		ASSERT_EQ(sqlite3_open(db_.string().c_str(), &db), SQLITE_OK);
		char *err = nullptr;
		const int rc = sqlite3_exec(db, sql.c_str(), nullptr, nullptr, &err);
		EXPECT_EQ(rc, SQLITE_OK) << (err ? err : "");
		sqlite3_free(err);
		sqlite3_close(db);
	}

	fs::path db_;
	ZoneTable saved_zones_;
};

TEST_F(ZoneAutobalanceSqlite, SavesAndLoadsBack) {
	{
		world_loader::SqliteWorldDataSource source(db_.string());
		source.LoadZones();
		ASSERT_EQ(zone_table.size(), 1u);
		EXPECT_FALSE(zone_table[0].autobalance);
		zone_table[0].autobalance = true;
		zone_table[0].autobalance_remort_min = 4;
		zone_table[0].autobalance_remort_max = 11;
		source.SaveZone(0);
	}
	zone_table.clear();
	world_loader::SqliteWorldDataSource reread(db_.string());
	reread.LoadZones();
	ASSERT_EQ(zone_table.size(), 1u);
	EXPECT_TRUE(zone_table[0].autobalance);
	EXPECT_EQ(zone_table[0].autobalance_remort_min, 4);
	EXPECT_EQ(zone_table[0].autobalance_remort_max, 11);
}

// world.db, собранная до автобаланса: столбцов нет. Зоны грузятся (автобаланс выключен), столбцы
// добавляются, и сохранение зоны проходит.
TEST_F(ZoneAutobalanceSqlite, OldDatabaseIsMigrated) {
	Exec("ALTER TABLE zones DROP COLUMN autobalance;"
		 "ALTER TABLE zones DROP COLUMN autobalance_remort_min;"
		 "ALTER TABLE zones DROP COLUMN autobalance_remort_max;");
	{
		world_loader::SqliteWorldDataSource source(db_.string());
		source.LoadZones();
		ASSERT_EQ(zone_table.size(), 1u);
		EXPECT_EQ(zone_table[0].name, "Test zone");
		EXPECT_FALSE(zone_table[0].autobalance);
		zone_table[0].autobalance = true;
		zone_table[0].autobalance_remort_max = 7;
		source.SaveZone(0);
	}
	zone_table.clear();
	world_loader::SqliteWorldDataSource reread(db_.string());
	reread.LoadZones();
	ASSERT_EQ(zone_table.size(), 1u);
	EXPECT_TRUE(zone_table[0].autobalance);
	EXPECT_EQ(zone_table[0].autobalance_remort_max, 7);
}

} // namespace

#endif // HAVE_SQLITE

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
