#ifndef OBJ_DECAY_MANAGER_H_
#define OBJ_DECAY_MANAGER_H_

#include <cstdint>
#include <list>
#include <set>
#include <unordered_map>
#include <unordered_set>

class ObjData;

struct DecayEntry {
	uint64_t deadline;
	ObjData *obj;

	bool operator<(const DecayEntry &o) const {
		if (deadline != o.deadline) {
			return deadline < o.deadline;
		}
		return obj < o.obj;
	}
};

struct TickResult {
	std::list<ObjData *> env_destroy;
	std::list<ObjData *> decay_timer;
};

class ObjDecayManager {
 public:
	void insert(ObjData *obj);
	void remove(ObjData *obj);
	void on_timer_changed(ObjData *obj);
	void add_env_check(ObjData *obj);
	void remove_env_check(ObjData *obj);
	void add_periodic_obj(ObjData *obj);
	void remove_periodic_obj(ObjData *obj);
	// issue.potion-hotfix: track a food/liquid container so its CONTENTS freshness (val[3]) spoils each
	// tick -- independent of the item's own decay timer, timed spells, or whether it is carried.
	void register_perishable(ObjData *obj);
	TickResult process_tick();
	uint64_t current_mud_hour() const { return m_counter; }
	size_t size() const { return m_obj_to_deadline.size(); }
	size_t periodic_obj_count() const { return m_periodic_objs.size(); }
	size_t perishable_obj_count() const { return m_perishable_objs.size(); }
	bool contains(const ObjData *obj) const { return m_obj_to_deadline.count(const_cast<ObjData *>(obj)) > 0; }
	uint64_t get_deadline(const ObjData *obj) const;

 private:
	void update_queue_entry(ObjData *obj, uint64_t new_deadline);
	void remove_queue_entry(ObjData *obj);
	void compute_and_store_deadline(ObjData *obj);
	void drop_obj_from_indices(ObjData *obj);
	bool is_outside_home_zone(ObjData *obj) const;

	uint64_t m_counter = 0;
	std::set<DecayEntry> m_queue;
	std::unordered_map<ObjData *, uint64_t> m_obj_to_deadline;
	std::unordered_set<ObjData *> m_env_check_objs;
	std::unordered_set<ObjData *> m_periodic_objs;
	std::unordered_set<ObjData *> m_perishable_objs;  // food/liquid with a decaying val[3] freshness
	std::unordered_set<ObjData *> m_zonedecay_objs;
};

#endif // OBJ_DECAY_MANAGER_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
