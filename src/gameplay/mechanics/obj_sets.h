// Copyright (c) 2014 Krodo
// Part of Bylins http://www.mud.ru

#ifndef OBJ_SETS_HPP_INCLUDED
#define OBJ_SETS_HPP_INCLUDED

#include "engine/entities/obj_data.h"
#include "gameplay/abilities/feats.h"
#include "engine/ui/interpreter.h"
#include "engine/structs/structs.h"
#include "engine/core/sysdep.h"
#include "engine/core/conf.h"
#include "engine/boot/cfg_manager.h"   // issue.obj-sets: загрузка через CfgManager

#include <array>
#include <vector>
#include <set>
#include "engine/core/char_equip_flags.h"   // CharEquipFlag(s) for set-activation API

class ItemSavings;

/// версия сетовых наборов по принципу навешивания аффектов на чара, а не на
/// конкретные предметы, подменяя их родные статы + как бонус полноценное олц
namespace obj_sets {
int normalize_vnum(int vnum);
struct idx_node {
	// индекс сета
	size_t set_idx;
	// предметы на чаре из данного сета
	std::vector<ObjData *> obj_list;
	// кол-во уже активированных шмоток (для сообщений активации/деактиваций)
	int activated_cnt;
	// показывать или нет сообщения активации
	bool show_msg;
};

/// построение списка предметов с индексами их сетов
/// для сбора сетовых предметов с чара в affect_total()
class WornSets {
 public:
	/// очистка перед каждым использованием
	void clear();
	/// заполнение списка сетов idx_list_ при обходе предметов на чаре
	void add(ObjData *obj);
	/// проверка активаторов (вся магия здесь)
	void check(CharData *ch);

 private:
	std::array<idx_node, EEquipPos::kNumEquipPos> idx_list_;
};

struct bonus_type {
	bonus_type() : phys_dmg(0), mage_dmg(0) {};

	int phys_dmg;
	int mage_dmg;

	bool operator!=(const bonus_type &r) const;
	bool operator==(const bonus_type &r) const;
	bonus_type &operator+=(const bonus_type &r);
	bool empty() const;
};

struct ench_type {
	ench_type() : weight(0), ndice(0), sdice(0) {};

	int weight;
	int ndice;
	int sdice;

	bool operator!=(const ench_type &r) const;
	bool operator==(const ench_type &r) const;
	ench_type &operator+=(const ench_type &r);
	bool empty() const;
};

struct ActivNode;

struct activ_sum {
	activ_sum() {
		affects.clear();
	};

	// суммирование активаторов
	activ_sum &operator+=(const ActivNode *r);

	bool operator!=(const activ_sum &r) const;
	bool operator==(const activ_sum &r) const;
	bool IsEmpty() const;
	void DoClear();

	void update(CharData *ch);
	// Отрицательные спас-броски комплекта уходят в item_savings: они вещевые и сжимаются
	// вместе с apply самих вещей (ItemSavings, saving.h).
	void apply_affects(CharData *ch, ItemSavings &item_savings) const;

	int get_skill(const ESkill num) const;

	// аффекты (obj_flags.affects)
	BitsetFlags<EEquipmentAffect> affects;
	// APPLY_XXX аффекты (affected[kMaxObjAffect])
	std::vector<obj_affected_type> apply;
	// +скилы в обход текущего обхода шмоток
	CObjectPrototype::skills_t skills;
	// числовые сетовые бонусы
	bonus_type bonus;
	// внум шмоток - энчанты с сетов
	std::map<int, ench_type> enchants;
};

// issue.obj-sets: конфиг (cfg/mechanics/obj_sets.xml) грузится через CfgManager
// (ParserWrapper). Запись файла (save) по-прежнему делает pugixml внутри obj_sets.cpp -
// её зовёт OLC-редактор и сам loader в конце загрузки (нормализация). Формат сообщений и
// аффектов переведён с текста тегов на атрибуты (DataNode не читает текст тегов).
class ObjSetsLoader : public cfg_manager::ICfgLoader {
 public:
	void Load(parser_wrapper::DataNode data) final;
	void Reload(parser_wrapper::DataNode data) final;
	// issue.cfg-manager: пересборка сетов в DOM из памяти; путь к файлу выбирает CfgManager.
	void Save(parser_wrapper::DataNode &doc) const final;
};

void save();
void print_off_msg(CharData *ch, ObjData *obj);
void print_identify(CharData *ch, const ObjData *obj);
void init_xhelp();
std::set<int> vnum_list_add(int vnum);
std::string get_name(size_t idx);
bool is_set_item(ObjData *obj);
void PrinSetClasses(const std::bitset<kNumPlayerClasses> &bits, std::string &str, bool print_num = false);

unsigned int ActivateStuff(CharData *ch, ObjData *obj, id_to_set_info_map::const_iterator it,
                           int pos, const CharEquipFlags &equip_flags, unsigned int set_obj_qty);
unsigned int DeactivateStuff(CharData *ch, ObjData *obj, id_to_set_info_map::const_iterator it,
                             int pos, const CharEquipFlags &equip_flags, unsigned int set_obj_qty);

} // namespace obj_sets

namespace obj_sets_olc {

void parse_input(CharData *ch, const char *arg);

} // namespace obj_sets_olc

void do_slist(CharData *ch, char *argument, int cmd, int subcmd);
void do_sedit(CharData *ch, char *argument, int cmd, int subcmd);

#endif // OBJ_SETS_HPP_INCLUDED

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
