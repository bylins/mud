#include "gameplay/classes/mob_autobalance.h"

#include "engine/db/db.h"
#include "engine/db/global_objects.h"
#include "engine/entities/char_data.h"
#include "engine/entities/zone.h"
#include "gameplay/classes/recalc_mob_params_by_vnum.h"
#include "utils/logger.h"

#include <algorithm>
#include <memory>
#include <unordered_map>

namespace mob_autobalance {

namespace {

// Копия -- поверхностная, как у загруженного моба: строки (Questor) общие с прототипом. Своего у неё
// ничего нет, поэтому перед удалением общий указатель обнуляем: деструктор иначе сравнил бы его с
// прототипом по рнуму копии, а рнум после перестройки массивов уже может указывать на другого моба.
struct BalancedProtoDeleter {
	void operator()(CharData *proto) const {
		proto->mob_specials.Questor = nullptr;
		delete proto;
	}
};

using BalancedProto = std::unique_ptr<CharData, BalancedProtoDeleter>;

// Потолок уровня сбалансированной копии: последний уровень смертного игрока.
constexpr int kMaxBalancedLevel = kLvlImmortal - 1;
using Table = std::unordered_map<MobVnum, BalancedProto>;

// Таблица не удаляется никогда, как и сами прототипы (mob_proto): деструктор моба лезет в другие
// глобальные объекты, а при выходе они могут быть уже разрушены.
Table &Protos() {
	static auto *table = new Table;
	return *table;
}

// Таблица мобов ещё не загружена: до загрузки мира top_of_mobt равен 0, а не -1, поэтому одной
// проверки рнума мало.
bool HaveMobTable() {
	return mob_index != nullptr && mob_proto != nullptr;
}

void Build(MobRnum rnum) {
	const MobVnum vnum = mob_index[rnum].vnum;
	Protos().erase(vnum);

	const ZoneRnum zrn = mob_index[rnum].zone;
	if (zrn < 0 || zrn >= static_cast<ZoneRnum>(zone_table.size()) || !zone_table[zrn].autobalance) {
		return;
	}
	const auto &zone = zone_table[zrn];
	const CharData &proto = mob_proto[rnum];
	// Ручной баланс: автор просит оставить моба как есть.
	if (proto.IsFlagged(EMobFlag::kManualBalance)) {
		return;
	}
	// Босс всегда получает верхний край диапазона зоны (добавку перевоплощений босса к нему прибавит
	// ApplyMobParams), остальные -- свои перевоплощения, сдвинутые в диапазон.
	const int remort_max = std::max(zone.autobalance_remort_min, zone.autobalance_remort_max);
	const int remorts = proto.get_role(RoleBit(EMobClass::kBoss))
		? remort_max
		: std::clamp(proto.get_remort(), zone.autobalance_remort_min, remort_max);

	// Уровень копии -- не выше смертного потолка: сверх него моба делают сильнее перевоплощения зоны.
	const int level = std::min(proto.GetLevel(), kMaxBalancedLevel);

	BalancedProto balanced(new CharData(proto));
	if (!ApplyMobParams(balanced.get(), zone.vnum, level, remorts, 0)) {
		return;
	}
	Protos().emplace(vnum, std::move(balanced));
}

} // namespace

const CharData *FindBalancedProto(MobRnum rnum) {
	const auto &protos = Protos();
	if (protos.empty() || rnum < 0 || rnum > top_of_mobt) {
		return nullptr;
	}
	const auto it = protos.find(mob_index[rnum].vnum);
	return it == protos.end() ? nullptr : it->second.get();
}

const CharData &GetProtoFor(const CharData *mob) {
	const MobRnum rnum = mob->get_rnum();
	if (!mob->IsUncountedInstance()) {
		if (const auto *balanced = FindBalancedProto(rnum)) {
			return *balanced;
		}
	}
	return mob_proto[rnum];
}

void RebuildMob(MobRnum rnum) {
	if (!HaveMobTable() || rnum < 0 || rnum > top_of_mobt) {
		return;
	}
	Build(rnum);
}

void RebuildZone(ZoneRnum zrn) {
	if (!HaveMobTable() || zrn < 0 || zrn >= static_cast<ZoneRnum>(zone_table.size())) {
		return;
	}
	// Сначала убираем копии всех мобов зоны: моба могли удалить из зоны, и его копия иначе осталась бы.
	std::erase_if(Protos(), [zrn](const auto &entry) {
		const MobRnum rnum = GetMobRnum(entry.first);
		return rnum < 0 || mob_index[rnum].zone == zrn;
	});
	for (MobRnum rnum = 0; rnum <= top_of_mobt; ++rnum) {
		if (mob_index[rnum].zone == zrn) {
			Build(rnum);
		}
	}
}

void RebuildAll() {
	Protos().clear();
	if (!HaveMobTable()) {
		return;
	}
	for (MobRnum rnum = 0; rnum <= top_of_mobt; ++rnum) {
		Build(rnum);
	}
	if (!Protos().empty()) {
		log("Autobalance: %zu balanced mob prototypes.", Protos().size());
	}
}

std::size_t Count() {
	return Protos().size();
}

} // namespace mob_autobalance

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
