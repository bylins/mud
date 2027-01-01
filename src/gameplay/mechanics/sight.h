/**
\file sight.h - a part of the Bylins engine.
\authors Created by Sventovit.
\date 11.09.2024.
\brief Mechanics of sight.
*/

#ifndef BYLINS_SRC_GAME_MECHANICS_SIGHT_H_
#define BYLINS_SRC_GAME_MECHANICS_SIGHT_H_

#include "engine/entities/room_data.h"
#include "gameplay/affects/affect_contants.h"   // EAffect

#include <memory>
#include <string>
#include <vector>

class CharData;
class ObjData;
class CObjectPrototype;

namespace sight {

const int EXIT_SHOW_WALL = (1 << 0);
const int EXIT_SHOW_LOOKING = (1 << 1);
void look_at_room(CharData *ch, int ignore_brief);
// Соблюдаем правила видимости обычного осмотра комнаты, но не выводим текст игроку.
std::string RoomDescription(CharData *ch);
std::string CharacterDescription(CharData *target);
std::string HealthDescription(CharData *target);
std::string DoorAffectLook(CharData *viewer, const RoomData::exit_data_ptr &exit);
std::string RoomAffectsText(CharData *ch, bool include_debug);
std::string RoomEnvironmentText(CharData *ch);
bool quest_item(ObjData *obj);
std::string ObjectAppearance(ObjData *object, CharData *ch);
enum class Activity { kNone, kRiding, kFlyingMount, kTethered, kFlying, kSwimming, kFighting };
struct CharacterActivity {
	Activity kind;
	CharData *horse = nullptr;
};
CharacterActivity VisibleActivity(CharData *target);
bool UsesLongDescription(CharData *target);
std::vector<std::string> VisibleCharacterAffects(CharData *viewer, CharData *target);
void skip_hide_on_look(CharData *ch);
void list_char_to_char(const RoomData::people_t &list, CharData *ch);
bool look_at_target(CharData *ch, char *arg, int subcmd);
void show_glow_objs(CharData *ch);
void look_in_obj(CharData *ch, char *arg);
void look_in_direction(CharData *ch, int dir, int info_is);
void list_obj_to_char(ObjData *list, CharData *ch, int mode, int show);
void print_zone_info(CharData *ch);
const char *find_exdesc(const char *word, const std::vector<ExtraDescription> &list);
std::string show_obj_to_char(ObjData *object, CharData *ch, int mode, int show_state, int how);
void obj_info(CharData *ch, ObjData *obj, char buf[kMaxStringLength]);
void print_zone_info(CharData *ch);
const char *print_obj_state(int tm_pct);
void diag_char_to_char(CharData *i, CharData *ch);
// #4308: does viewer see target's affect when looking at target? The affect must be on target, and an
// affect flagged kAfNeedsDetectMagic in affects.xml is seen only under kDetectMagic. A game rule: every
// way of showing the affect (full look lines, mageshields tags) asks here.
bool CanSeeAffect(const CharData *viewer, const CharData *target, EAffect affect);
// The short affect tags (affect_msg.xml kLookTag) shown after a character's room line, " (ОЩ МЗ ...)",
// or "" -- only in the compact and compressed mageshields modes, which hide the matching full lines.
std::string BuildCompactShieldSuffix(const CharData *viewer, const CharData *target);
// Раскрыть персонажа: снять незаметность (невидимость, прятки, кража, маскировка) и объявить
// появление. keep_equipment_stealth=true (по умолчанию) означает "вне боя оставить то, что даёт
// надетая вещь": её волшебство подавляется только боем, и раскрывать им чара насовсем нельзя.
// Осознанное раскрытие ("появиться") зовёт с false -- там именно это и просили.
void Appear(CharData *ch, bool keep_equipment_stealth = true);


// issue.chardata-cleaning: "who can see whom" predicates (moved off CharData).
// issue.utils-cleaning: consider_light=false skips the room-darkness check; CanSeeIgnoringLight
// folds the old MORT_CAN_SEE_CHAR/IMM_CAN_SEE_CHAR/CAN_SEE_CHAR "see without light" macros.
// issue.utils-cleaning: moved here from utils.h / char_data.h (both are vision predicates).
bool CanSeeInDark(const CharData *ch);   // infravision or holylight
bool InvisOk(const CharData *sub, const CharData *obj);  // invis/hide/disguise don't block sub seeing obj
inline bool InvisOk(const CharData *sub, const std::shared_ptr<CharData> &obj) { return InvisOk(sub, obj.get()); }
bool MortCanSee(const CharData *sub, const CharData *obj, bool consider_light = true);
bool MaySee(const CharData *ch, const CharData *sub, const CharData *obj);
bool ImmCanSee(const CharData *sub, const CharData *obj, bool consider_light = true);
bool CanSee(const CharData *sub, const CharData *obj);
bool CanSeeIgnoringLight(const CharData *sub, const CharData *obj);
inline bool CanSee(const CharData *sub, const std::shared_ptr<CharData> &obj) { return CanSee(sub, obj.get()); }
inline bool CanSee(const std::shared_ptr<CharData> &sub, const CharData *obj) { return CanSee(sub.get(), obj); }
inline bool CanSee(const std::shared_ptr<CharData> &sub, const std::shared_ptr<CharData> &obj) {
	return CanSee(sub.get(), obj.get());
}
inline bool CanSeeIgnoringLight(const CharData *sub, const std::shared_ptr<CharData> &obj) { return CanSeeIgnoringLight(sub, obj.get()); }
inline bool CanSeeIgnoringLight(const std::shared_ptr<CharData> &sub, const CharData *obj) { return CanSeeIgnoringLight(sub.get(), obj); }
inline bool CanSeeIgnoringLight(const std::shared_ptr<CharData> &sub, const std::shared_ptr<CharData> &obj) {
	return CanSeeIgnoringLight(sub.get(), obj.get());
}

// issue.utils-cleaning: PERS as a function. A viewer's rendering of character `ch`'s name in
// grammatical case `pad`: the real declined name if the viewer can see them, else the indefinite
// "кто-то" fallback. (Replaces the PERS macro that lived in utils.h.)
const char *PersonName(const CharData *ch, const CharData *viewer, int pad);

// issue.utils-cleaning: object visibility predicates, mirroring CanSee/MortCanSee (moved here
// from engine/core/utils_char_obj.inl for cohesion -- all "who/what can see what" in one place).
bool MortCanSeeObj(const CharData *sub, const ObjData *obj);
bool CanSeeObj(const CharData *sub, const ObjData *obj);

// issue.chardata-cleaning: object-description helpers (were ad-hoc extern-declared in economics/etc.)
char *diag_weapon_to_char(const CObjectPrototype *obj, int show_wear);
char *diag_timer_to_char(const ObjData *obj);
const char *diag_obj_timer(const ObjData *obj);

}  // namespace sight

#endif //BYLINS_SRC_GAME_MECHANICS_SIGHT_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
