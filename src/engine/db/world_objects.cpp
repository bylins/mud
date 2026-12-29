#include "world_objects.h"
#include "engine/core/obj_handler.h"
#include "engine/entities/char_data.h"
#include "obj_prototypes.h"
#include "db.h"
#include "gameplay/mechanics/liquid.h"
#include "engine/scripting/dg_scripts.h"
#include "engine/scripting/lua/lua_script_engine.h"
#include "utils/utils.h"
#include "global_objects.h"
#include "utils/backtrace.h"
#include "gameplay/mechanics/dungeons.h"

#include <algorithm>
#include <vector>

void WorldObjects::WO_VNumChangeObserver::notify(CObjectPrototype &object, const ObjVnum old_vnum) {
	if (old_vnum != object.get_vnum()) {
		// find shared_ptr
		auto i = m_parent.m_object_raw_ptr_to_object_ptr.find(&object);
		if (i == m_parent.m_object_raw_ptr_to_object_ptr.end()) {
			log("LOGIC ERROR: object with VNUM %d has not been found in world objects container. New VNUM is %d.",
				old_vnum, object.get_vnum());
			return;
		}
		ObjData::shared_ptr object_ptr = *i->second;

		// remove old index entry
		auto vnum_to_object_i = m_parent.m_vnum_to_object_ptr.find(old_vnum);
		if (vnum_to_object_i != m_parent.m_vnum_to_object_ptr.end()) {
			vnum_to_object_i->second.erase(object_ptr);
		}

		// insert new entry to the index
		const auto vnum = object_ptr->get_vnum();
		m_parent.m_vnum_to_object_ptr[vnum].insert(object_ptr);

		// update zone index
		const auto old_zone = old_vnum / 100;
		const auto new_zone = vnum / 100;
		if (old_zone != new_zone) {
			auto zone_i = m_parent.m_zone_to_object_ptr.find(old_zone);
			if (zone_i != m_parent.m_zone_to_object_ptr.end()) {
				zone_i->second.erase(object_ptr);
			}
			m_parent.m_zone_to_object_ptr[new_zone].insert(object_ptr);
		}
	}
}

void WorldObjects::WO_RNumChangeObserver::notify(CObjectPrototype &object, const ObjRnum old_rnum) {
	if (old_rnum != object.get_rnum()) {
		// find shared_ptr
		auto i = m_parent.m_object_raw_ptr_to_object_ptr.find(&object);
		if (i == m_parent.m_object_raw_ptr_to_object_ptr.end()) {
			log("LOGIC ERROR: object with RNUM %d has not been found in world objects container. New RNUM is %d.",
				old_rnum, object.get_rnum());
			return;
		}
		ObjData::shared_ptr object_ptr = *i->second;

		// remove old index entry
		if (m_parent.m_rnum_to_object_ptr.contains(old_rnum)) {
			m_parent.m_rnum_to_object_ptr[old_rnum].erase(object_ptr);
		}

		// insert new entry to the index
		const auto rnum = object_ptr->get_rnum();
		m_parent.m_rnum_to_object_ptr[rnum].insert(object_ptr);
	}
}

void WorldObjects::WO_UIDChangeObserver::notify(ObjData &object, const object_id_t old_uid) {
	if (old_uid != object.get_uid()) {
		// find shared_ptr
		auto i = m_parent.m_object_raw_ptr_to_object_ptr.find(&object);
		if (i == m_parent.m_object_raw_ptr_to_object_ptr.end()) {
			log("LOGIC ERROR: object with UID %ld has not been found in world objects container. New UID is %ld.",
				old_uid, object.get_uid());
			return;
		}

		ObjData::shared_ptr object_ptr = *i->second;

		// remove old index entry
		auto uid_to_object_ptr_i = m_parent.m_uid_to_object_ptr.find(old_uid);
		if (uid_to_object_ptr_i != m_parent.m_uid_to_object_ptr.end()) {
			m_parent.m_uid_to_object_ptr.erase(uid_to_object_ptr_i);
		}
		// insert new entry to the index
		const auto uid = object_ptr->get_uid();
		m_parent.m_uid_to_object_ptr[uid] = object_ptr;
	}
}

void WorldObjects::WO_UniqueIdChangeObserver::notify(ObjData &object, const int old_unique_id) {
	m_parent.remove_from_unique_id_index(&object, old_unique_id);
	m_parent.add_to_unique_id_index(&object, object.get_unique_id());
}

WorldObjects::WorldObjects() :
	m_uid_change_observer(new WO_UIDChangeObserver(*this)),
	m_rnum_change_observer(new WO_RNumChangeObserver(*this)),
	m_vnum_change_observer(new WO_VNumChangeObserver(*this)),
	m_unique_id_change_observer(new WO_UniqueIdChangeObserver(*this)) {
}

ObjData::shared_ptr WorldObjects::create_blank() {
	const auto blank = create_from_prototype_by_rnum(0);
	blank->set_extra_flag(EObjFlag::kTransformed);
	blank->set_extra_flag(EObjFlag::kNorent);
	return blank; //вместо -1 вставим реальный объект
}

void SetTestZoneObjectFlags(ObjData *obj) {
	obj->set_extra_flag(EObjFlag::kNolocate);
	obj->set_extra_flag(EObjFlag::kLimitedTimer);
	obj->set_extra_flag(EObjFlag::kTransformed);
	obj->set_extra_flag(EObjFlag::kNosell);
}

bool IsTestZoneObject(ObjRnum rnum) {
	const auto zone = obj_proto.zone(rnum);
	return zone != -1 && zone_table[zone].under_construction;
}

ObjData::shared_ptr WorldObjects::create_from_prototype_by_vnum(ObjVnum vnum) {
	const auto rnum = GetObjRnum(vnum);
	if (rnum < 0) {
		log("Object (V) %d does not exist in database.", vnum);
		return nullptr;
	}

	return create_from_prototype_by_rnum(rnum);
}

ObjData::shared_ptr WorldObjects::create_from_prototype_by_rnum(ObjRnum rnum) {
	auto new_object = create_raw_from_prototype_by_rnum(rnum);
	if (new_object) {
		if (IsTestZoneObject(rnum)) {
			// модификация объектов тестовой зоны
			// Единица таймера -- один проход obj_point_update, а он заведен на kSecsPerMudHour
			// (60 реальных секунд), то есть таймер считается реальными минутами. Было 30 минут:
			// билдер не успевал посмотреть на свою вещь, она рассыпалась прямо посреди проверки.
			// Два часа реального времени хватает на сеанс работы в зоне.
			constexpr int TEST_OBJECT_TIMER = 120;
			new_object->set_timer(TEST_OBJECT_TIMER);
			SetTestZoneObjectFlags(new_object.get());
		}
		new_object->clear_proto_script();
		if (new_object->get_type() == EObjType::kLiquidContainer) {
			if (new_object->GetValue(ObjVal::EValueKey::kLiquidCurrent) > 0) {
				name_from_drinkcon(new_object.get());
				name_to_drinkcon(new_object.get(), new_object->GetValue(ObjVal::EValueKey::kLiquidType));
				}
		}

		assign_triggers(new_object.get(), OBJ_TRIGGER);
		update_obj_indices(new_object.get());
	}

	return new_object;
}

ObjData::shared_ptr WorldObjects::create_raw_from_prototype_by_rnum(ObjRnum rnum) {
	// and ObjRnum
	if (rnum < 0) {
		log("SYSERR: Trying to create obj with negative (%d) num!", rnum);
		return nullptr;
	}

	auto new_object = std::make_shared<ObjData>(*obj_proto[rnum]);
	const auto id = max_id.allocate();

	obj_proto.inc_number(rnum);
	new_object->set_uid(id);
	world_objects.add(new_object);
	if (new_object->get_vnum() / 100  >= dungeons::kZoneStartDungeons && new_object->get_parent_rnum() == -1) {
		ZoneVnum zvn = new_object->get_vnum() / 100;
		mudlog(fmt::format("ERROR: в данж #{} оригинал #{} загружен несуществующий в оригинале предмет #{}", zvn, zone_table[GetZoneRnum(zvn)].copy_from_zone, new_object->get_vnum()));
	}
	return new_object;
}

void WorldObjects::add(const ObjData::shared_ptr &object) {
	m_objects_list.push_front(object);
	add_to_index(m_objects_list.begin());

	object->subscribe_for_uid_change(m_uid_change_observer);
	object->subscribe_for_rnum_changes(m_rnum_change_observer);
	object->subscribe_for_vnum_changes(m_vnum_change_observer);
	object->subscribe_for_unique_id_change(m_unique_id_change_observer);
}

void WorldObjects::remove(ObjData *object) {
	const auto object_i = m_object_raw_ptr_to_object_ptr.find(object);
	if (object_i == m_object_raw_ptr_to_object_ptr.end()) {
		log("LOGIC ERROR: Couldn't find object at address %p. It cannot be removed.", static_cast<void *>(object));
		return;
	}

	const ObjData::shared_ptr object_ptr = get_by_raw_ptr(object);
	obj_proto.dec_number(object->get_rnum());
	object_ptr->unsubscribe_from_uid_change(m_uid_change_observer);
	object_ptr->unsubscribe_from_rnum_changes(m_rnum_change_observer);
	object_ptr->unsubscribe_from_vnum_changes(m_vnum_change_observer);
	object_ptr->unsubscribe_from_unique_id_change(m_unique_id_change_observer);

	remove_from_unique_id_index(object, object->get_unique_id());
	m_uid_to_object_ptr.erase(object_ptr->get_uid());
	m_vnum_to_object_ptr[object_ptr->get_vnum()].erase(object_ptr);
	m_rnum_to_object_ptr[object_ptr->get_rnum()].erase(object_ptr);
	m_zone_to_object_ptr[object_ptr->get_vnum() / 100].erase(object_ptr);
	m_random_trigger_objs.erase(object);
	m_named_objs.erase(object);
	m_decay_manager.remove(object);
	m_objects_list.erase(object_i->second);
	m_object_raw_ptr_to_object_ptr.erase(object);

	m_purge_list.push_back(object_ptr);
}

void WorldObjects::foreach(const foreach_f &function) const {
	const list_t &list = get_list();
	std::for_each(list.begin(), list.end(), function);
}

void WorldObjects::foreach_on_copy(const foreach_f &function) const {
	const list_t list = get_list();
	std::for_each(list.begin(), list.end(), function);
}

void WorldObjects::foreach_on_copy_while(const foreach_while_f &function) const {
	const list_t list = get_list();
	for (const auto &it : list) {
		if (!function(it)) {
			break;
		}
	}
}

void WorldObjects::foreach_with_vnum(const ObjVnum vnum, const foreach_f &function) const {
	const auto set_i = m_vnum_to_object_ptr.find(vnum);
	if (set_i != m_vnum_to_object_ptr.end()) {
		std::for_each(set_i->second.begin(), set_i->second.end(), function);
	}
}

void WorldObjects::foreach_with_rnum(const ObjRnum rnum, const foreach_f &function) const {
	const auto set_i = m_rnum_to_object_ptr.find(rnum);
	if (set_i != m_rnum_to_object_ptr.end()) {
		std::for_each(set_i->second.begin(), set_i->second.end(), function);
	}
}

void WorldObjects::foreach_with_unique_id(const long unique_id, const std::function<void(ObjData *)> &function) const {
	const auto set_i = m_unique_id_to_objects.find(unique_id);
	if (set_i != m_unique_id_to_objects.end()) {
		std::for_each(set_i->second.begin(), set_i->second.end(), function);
	}
}

void WorldObjects::foreach_in_zone(const ZoneVnum zone_vnum, const foreach_f &function) const {
	const auto set_i = m_zone_to_object_ptr.find(zone_vnum);
	if (set_i != m_zone_to_object_ptr.end()) {
		std::for_each(set_i->second.begin(), set_i->second.end(), function);
	}
}

void WorldObjects::foreach_random_trigger_obj(const std::function<void(ObjData *)> &function) const {
	// Trigger callbacks can remove or reindex objects during this pass.
	const std::vector snapshot(m_random_trigger_objs.begin(), m_random_trigger_objs.end());
	for (auto *obj : snapshot) {
		if (m_random_trigger_objs.contains(obj)) function(obj);
	}
}

void WorldObjects::foreach_named_obj(const std::function<void(ObjData *)> &function) const {
	for (auto *obj : m_named_objs) {
		function(obj);
	}
}

void WorldObjects::update_obj_indices(ObjData *obj) {
	if (obj->has_flag(EObjFlag::kNamed)) {
		m_named_objs.insert(obj);
	} else {
		m_named_objs.erase(obj);
	}

	if (obj->get_script()->has_triggers()) {
		auto sc = obj->get_script().get();
		if (IS_SET(SCRIPT_TYPES(sc), OTRIG_RANDOM_GLOBAL) || IS_SET(SCRIPT_TYPES(sc), OTRIG_RANDOM)) {
			m_random_trigger_objs.insert(obj);
			return;
		}
	}
	m_random_trigger_objs.erase(obj);
}

ObjData::shared_ptr WorldObjects::find_if(const predicate_f &predicate) const {
	return find_if(predicate, 0);
}

ObjData::shared_ptr WorldObjects::find_if(const predicate_f &predicate, int number) const {
	return find_if_and_dec_number(predicate, number);
}

ObjData::shared_ptr WorldObjects::find_if_and_dec_number(const predicate_f &predicate, int &number) const {
	auto result_i = std::find_if(m_objects_list.begin(), m_objects_list.end(), predicate);

	while (result_i != m_objects_list.end() && number > 1) {
		result_i = std::find_if(++result_i, m_objects_list.end(), predicate);
		--number;
	}

	ObjData::shared_ptr result;
	if (result_i != m_objects_list.end()) {
		result = *result_i;
	}

	return result;
}

ObjData::shared_ptr WorldObjects::find_by_name(const char *name) const {
	return find_if([&](const ObjData::shared_ptr &obj) -> bool {
		return isname(name, obj->get_aliases());
	});
}

void WorldObjects::swap_uid(const object_id_t from_id, const object_id_t to_id) {
	std::swap(m_uid_to_object_ptr[from_id], m_uid_to_object_ptr[to_id]);
}

ObjData::shared_ptr WorldObjects::find_by_uid(const object_id_t id) const {
	const auto it = m_uid_to_object_ptr.find(id);
	if (it != m_uid_to_object_ptr.end()) {
		return it->second;
	}
	return nullptr;
}

ObjData::shared_ptr WorldObjects::find_by_vnum(const ObjVnum vnum, unsigned number) const {
	return find_by_vnum_and_dec_number(vnum, number);
}

ObjData::shared_ptr WorldObjects::find_by_vnum_and_dec_number(const ObjVnum vnum, unsigned &number) const {
	object_id_set_t except;
	return find_by_vnum_and_dec_number(vnum, number, except);
}

ObjData::shared_ptr WorldObjects::find_by_vnum_and_dec_number(const ObjVnum vnum,
															  unsigned &number,
															  const object_id_set_t &except) const {
	const auto set_i = m_vnum_to_object_ptr.find(vnum);
	if (set_i != m_vnum_to_object_ptr.end()) {
		for (const auto &object : set_i->second) {
			if (except.find(object->get_uid()) == except.end()) {
				if (0 == number) {
					return object;
				}

				--number;
			}
		}
	}

	return nullptr;
}

ObjData::shared_ptr WorldObjects::find_by_rnum(const ObjRnum rnum, unsigned number) const {
	const auto set_i = m_rnum_to_object_ptr.find(rnum);
	if (set_i == m_rnum_to_object_ptr.end()) {
		return nullptr;
	}

	// Бакет хранится в std::unordered_set, поэтому порядок обхода не определён
	// (зависит от хешей указателей, т.е. от раскладки кучи). Раньше это давало
	// недетерминированный выбор, когда в мире несколько экземпляров одного
	// прототипа: например, ресет зоны с командой 'P' клал предмет в случайный
	// из нескольких одинаковых контейнеров. Упорядочиваем по get_uid() (строго
	// монотонный счётчик создания, max_id.allocate), чтобы выбор был стабильным
	// и воспроизводимым. Путь холодный (единственный вызыватель -- ветка 'P' в
	// ResetZoneEssential через SearchObjByRnum), бакет мал, так что сортировка
	// ничего не стоит. См. issue #3371.
	std::vector<ObjData::shared_ptr> ordered(set_i->second.begin(), set_i->second.end());
	std::sort(ordered.begin(), ordered.end(),
		[](const ObjData::shared_ptr &lhs, const ObjData::shared_ptr &rhs) {
			return lhs->get_uid() < rhs->get_uid();
		});

	if (number < ordered.size()) {
		return ordered[number];
	}

	return nullptr;
}

ObjData::shared_ptr WorldObjects::get_by_raw_ptr(ObjData *object) const {
	ObjData::shared_ptr result;

	const auto result_i = m_object_raw_ptr_to_object_ptr.find(object);
	if (result_i != m_object_raw_ptr_to_object_ptr.end()) {
		result = *result_i->second;
	}

	return result;
}

void WorldObjects::GetObjListByRnum(const ObjRnum rnum, std::list<ObjData *> &result) {
	result.clear();
	foreach_with_rnum(rnum, [&result](const ObjData::shared_ptr &obj) {
		result.push_back(obj.get());
	});
}

void WorldObjects::GetObjListByVnum(const ObjVnum vnum, std::list<ObjData *> &result) {
	result.clear();
	foreach_with_vnum(vnum, [&result](const ObjData::shared_ptr &obj) {
		result.push_back(obj.get());
	});
}

void WorldObjects::AddToExtractedList(ObjData *obj) {
	if (obj) {
		LogObjLife("AddToExtractedList", obj);
	}
	lua_scripting::LuaScriptEngine::CancelWaitsForObject(obj);
	const ObjData::shared_ptr object_ptr = get_by_raw_ptr(obj);

	object_ptr->unsubscribe_from_rnum_changes(m_rnum_change_observer);
	m_rnum_to_object_ptr[object_ptr->get_rnum()].erase(object_ptr);
	obj->set_extracted_list(true);
//	obj->get_script()->set_purged(true);
	m_extracted_list.insert(obj);
}

void WorldObjects::PurgeExtractedList() {
	if (!m_extracted_list.empty()) {
		for (auto it : m_extracted_list) {
			ExtractObjFromWorld(it);
		}
		m_extracted_list.clear();
	}
}

void WorldObjects::add_to_index(const list_t::iterator &object_i) {
	const auto object = *object_i;
	const auto vnum = object->get_vnum();
	m_vnum_to_object_ptr[vnum].insert(object);
	m_uid_to_object_ptr[object->get_uid()] = object;
	m_rnum_to_object_ptr[object->get_rnum()].insert(object);
	m_zone_to_object_ptr[vnum / 100].insert(object);
	m_object_raw_ptr_to_object_ptr.emplace(object.get(), object_i);
	add_to_unique_id_index(object.get(), object->get_unique_id());
}

void WorldObjects::add_to_unique_id_index(ObjData *object, const long unique_id) {
	if (unique_id != 0) {
		m_unique_id_to_objects[unique_id].insert(object);
	}
}

void WorldObjects::remove_from_unique_id_index(ObjData *object, const long unique_id) {
	const auto set_i = m_unique_id_to_objects.find(unique_id);
	if (set_i == m_unique_id_to_objects.end()) {
		return;
	}
	set_i->second.erase(object);
	if (set_i->second.empty()) {
		m_unique_id_to_objects.erase(set_i);
	}
}

WorldObjects &world_objects = GlobalObjects::world_objects();    // contains all objects in the world

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
