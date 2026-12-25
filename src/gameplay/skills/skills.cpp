/*************************************************************************
*   File: skills.cpp                                   Part of Bylins    *
*   Skill functions here                                                *
*                                                                        *
*  $Author$                                                       *
*  $Date$                                          *
*  $Revision$                                                     *
************************************************************************ */

#include "engine/db/obj_prototypes.h"
#include "utils/logger.h"
#include "gameplay/core/experience.h"
#include "gameplay/mechanics/minions.h"
#include "gameplay/mechanics/mount.h"
#include "engine/db/global_objects.h"
#include "engine/entities/char_data.h"
#include "gameplay/mechanics/awake.h"
#include "gameplay/mechanics/equipment.h"
#include "administration/privilege.h"
#include "engine/ui/color.h"
#include "utils/random.h"
#include "gameplay/magic/magic.h"
#include "gameplay/mechanics/bonus.h"
#include "gameplay/fight/fight.h"
#include "gameplay/mechanics/initiative.h"
#include "gameplay/core/base_stats.h"
#include "gameplay/mechanics/weather.h"
#include "gameplay/abilities/feats.h"
#include "gameplay/mechanics/illumination.h"
#include "gameplay/core/remort.h"
#include "gameplay/skills/skill_cap.h"
#include "gameplay/abilities/abilities_constants.h"   // abilities::kNoviceSkillThreshold

#include <cmath>
#include <algorithm>

#include <fmt/format.h>
#include "gameplay/mechanics/sight.h"


//const int kNoviceSkillThreshold = 75;
const int kNoviceSkillThreshold = 0;
const short kSkillDiceSize = 100;
const short kSkillCriticalFailure = 6;
const short kSkillCriticalSuccess = 95;
const short kSkillDegreeDivider = 5;
const int kMinSkillDegree = 0;
const int kMaxSkillDegree = 10;
const double kSkillWeight = 1.0;
const double kNoviceSkillWeight = 0.75;
//const double kParameterWeight = 3.0;
const double kParameterWeight = 1.0;
const double kBonusWeight = 1.0;
const double kSaveWeight = 1.0;

const short kDummyKnight = 390;
const short kDummyShield = 391;
const short kDummyWeapon = 392;

const int kMinTalentLevelDecrement = -1;
const long kMinImprove = 0L;

enum class ELuckTestResult {
	kLuckTestFail = 0,
	kLuckTestSuccess,
	kLuckTestCriticalSuccess,
};

ELuckTestResult MakeLuckTest(CharData *ch, CharData *vict);
void SendSkillRollMsg(CharData *ch, CharData *victim, ESkill skill_id,
					  int actor_rate, int victim_rate, int threshold, int roll, SkillRollResult &result);

char *how_good(int skill_level, int skill_cap) {
	static char out_str[128];
	int skill_percent = skill_level * 100 / skill_cap;

	if (skill_level < 0)
		strcpy(out_str, " !Ошибка! ");
	else if (skill_level == 0)
		snprintf(out_str, sizeof(out_str), " %s(не изучено)", kColorBoldBlk);
	else if (skill_percent <= 10)
		snprintf(out_str, sizeof(out_str), " %s(ужасно)", kColorBoldBlk);
	else if (skill_percent <= 20)
		snprintf(out_str, sizeof(out_str), " %s(очень плохо)", kColorRed);
	else if (skill_percent <= 30)
		snprintf(out_str, sizeof(out_str), " %s(плохо)", kColorRed);
	else if (skill_percent <= 40)
		snprintf(out_str, sizeof(out_str), " %s(слабо)", kColorBoldRed);
	else if (skill_percent <= 50)
		snprintf(out_str, sizeof(out_str), " %s(ниже среднего)", kColorBoldRed);
	else if (skill_percent <= 55)
		snprintf(out_str, sizeof(out_str), " %s(средне)", kColorYel);
	else if (skill_percent <= 60)
		snprintf(out_str, sizeof(out_str), " %s(выше среднего)", kColorYel);
	else if (skill_percent <= 70)
		snprintf(out_str, sizeof(out_str), " %s(хорошо)", kColorYel);
	else if (skill_percent <= 75)
		snprintf(out_str, sizeof(out_str), " %s(очень хорошо)", kColorBoldYel);
	else if (skill_percent <= 80)
		snprintf(out_str, sizeof(out_str), " %s(отлично)", kColorBoldYel);
	else if (skill_percent <= 90)
		snprintf(out_str, sizeof(out_str), " %s(превосходно)", kColorGrn);
	else if (skill_percent <= 95)
		snprintf(out_str, sizeof(out_str), " %s(великолепно)", kColorGrn);
	else if (skill_percent <= 100)
		snprintf(out_str, sizeof(out_str), " %s(мастерски)", kColorBoldGrn);
	else if (skill_percent <= 110)
		snprintf(out_str, sizeof(out_str), " %s(идеально)", kColorBoldGrn);
	else if (skill_percent <= 120)
		snprintf(out_str, sizeof(out_str), " %s(совершенно)", kColorMag);
	else if (skill_percent <= 130)
		snprintf(out_str, sizeof(out_str), " %s(бесподобно)", kColorMag);
	else if (skill_percent <= 140)
		snprintf(out_str, sizeof(out_str), " %s(возвышенно)", kColorCyn);
	else if (skill_percent <= 150)
		snprintf(out_str, sizeof(out_str), " %s(заоблачно)", kColorBoldCyn);
	else if (skill_percent <= 160)
		snprintf(out_str, sizeof(out_str), " %s(божественно)", kColorWht);
	else
		snprintf(out_str, sizeof(out_str), " %s(недостижимо)", kColorWht);
	size_t str_len = strlen(out_str);
	snprintf(out_str + str_len, sizeof(out_str) - str_len, " %d", skill_level);
	return out_str;
}

class WeapForAct {
 public:
	enum WeapType {
		EWT_UNDEFINED,
		EWT_PROTOTYPE_SHARED_PTR,
		EWT_OBJECT_RAW_PTR    // Anton Gorev (09/28/2016): We need to get rid of raw pointers in the future
	};

	class WeaponTypeException : public std::exception {
	 public:
		explicit WeaponTypeException(const char *what) : m_what(what) {}

		virtual const char *what() const throw() { return m_what.c_str(); }

	 private:
		std::string m_what;
	};

	WeapForAct() : m_type(EWT_UNDEFINED), m_prototype_raw_ptr(nullptr) {}
	WeapForAct(const WeapForAct &from);
	WeapForAct &operator=(const CObjectPrototype::shared_ptr &prototype_shared_ptr);
	WeapForAct &operator=(ObjData *prototype_raw_ptr);

	auto type() const { return m_type; }
	const auto &get_prototype_shared_ptr() const;
	auto get_prototype_raw_ptr() const;
	auto get_object_ptr() const;

 private:
	WeapForAct &operator=(const WeapForAct &);

	bool check_type(const WeapType type) const { return check_type(type, true); }
	bool check_type(const WeapType type, const bool raise_exception) const;

	WeapType m_type;
	ObjData::shared_ptr m_prototype_shared_ptr;
	ObjData *m_prototype_raw_ptr;
};

WeapForAct::WeapForAct(const WeapForAct &from) :
	m_type(from.m_type),
	m_prototype_shared_ptr(from.m_prototype_shared_ptr),
	m_prototype_raw_ptr(from.m_prototype_raw_ptr) {
}

const auto &WeapForAct::get_prototype_shared_ptr() const {
	check_type(EWT_PROTOTYPE_SHARED_PTR);
	return m_prototype_shared_ptr;
}

auto WeapForAct::get_prototype_raw_ptr() const {
	check_type(EWT_OBJECT_RAW_PTR);
	return m_prototype_raw_ptr;
}

auto WeapForAct::get_object_ptr() const {
	if (check_type(EWT_OBJECT_RAW_PTR, false)) {
		return m_prototype_raw_ptr;
	} else if (check_type(EWT_PROTOTYPE_SHARED_PTR, false)) {
		return m_prototype_shared_ptr.get();
	}

	std::stringstream ss;
	ss << "Requested object ptr but actual weapon type is [" << m_type << "]";
	throw WeaponTypeException(ss.str().c_str());
}


bool WeapForAct::check_type(const WeapType type, const bool raise_exception) const {
	if (type != m_type) {
		if (raise_exception) {
			std::stringstream ss;
			ss << "Type of weapon [" << m_type << "] does not match to expected [" << type << "]";
			throw WeaponTypeException(ss.str().c_str());
		}

		return false;
	}

	return true;
}

WeapForAct &WeapForAct::operator=(ObjData *prototype_raw_ptr) {
	m_type = EWT_OBJECT_RAW_PTR;
	m_prototype_raw_ptr = prototype_raw_ptr;
	return *this;
}

WeapForAct &WeapForAct::operator=(const CObjectPrototype::shared_ptr &prototype_shared_ptr) {
	m_type = EWT_PROTOTYPE_SHARED_PTR;
	m_prototype_shared_ptr.reset();
	if (prototype_shared_ptr) {
		m_prototype_shared_ptr.reset(new ObjData(*prototype_shared_ptr));
	}
	return *this;
}

struct brief_shields {
	brief_shields(CharData *ch_, CharData *vict_, const WeapForAct &weap_, std::string add_);

	void act_to_char(const char *msg);
	void act_to_vict(const char *msg);
	void act_to_room(const char *msg);

	void act_with_exception_handling(const char *msg, int type) const;

	CharData *ch;
	CharData *vict;
	WeapForAct weap;
	std::string add;
	// флаг отражаемого дамага, который надо глушить в режиме EPrf::BRIEF_SHIELDS
	bool reflect;

 private:
	void act_no_add(const char *msg, int type);
	void act_add(const char *msg, int type);
};

brief_shields::brief_shields(CharData *ch_, CharData *vict_, const WeapForAct &weap_, std::string add_)
	: ch(ch_), vict(vict_), weap(weap_), add(add_), reflect(false) {
}

void brief_shields::act_to_char(const char *msg) {
	if (!reflect
		|| (reflect
			&& !ch->IsFlagged(EPrf::kBriefShields))) {
		if (!add.empty()
			&& ch->IsFlagged(EPrf::kBriefShields)) {
			act_add(msg, kToChar);
		} else {
			act_no_add(msg, kToChar);
		}
	}
}

void brief_shields::act_to_vict(const char *msg) {
	if (!reflect
		|| (reflect
			&& !vict->IsFlagged(EPrf::kBriefShields))) {
		if (!add.empty()
			&& vict->IsFlagged(EPrf::kBriefShields)) {
			act_add(msg, kToVict | kToSleep);
		} else {
			act_no_add(msg, kToVict | kToSleep);
		}
	}
}

void brief_shields::act_to_room(const char *msg) {
	if (add.empty()) {
		if (reflect) {
			act_no_add(msg, kToNotVict | kToArenaListen | kToNoBriefShields);
		} else {
			act_no_add(msg, kToNotVict | kToArenaListen);
		}
	} else {
		act_no_add(msg, kToNotVict | kToArenaListen | kToNoBriefShields);
		if (!reflect) {
			act_add(msg, kToNotVict | kToArenaListen | kToBriefShields);
		}
	}
}

void brief_shields::act_with_exception_handling(const char *msg, const int type) const {
	try {
		const auto weapon_type = weap.type();
		switch (weapon_type) {
			case WeapForAct::EWT_OBJECT_RAW_PTR:
			case WeapForAct::EWT_PROTOTYPE_SHARED_PTR: act(msg, false, ch, weap.get_object_ptr(), vict, type);
				break;

			default: act(msg, false, ch, nullptr, vict, type);
		}
	}
	catch (const WeapForAct::WeaponTypeException &e) {
		mudlog(e.what(), BRF, kLvlBuilder, ERRLOG, true);
	}
}

void brief_shields::act_no_add(const char *msg, int type) {
	act_with_exception_handling(msg, type);
}

void brief_shields::act_add(const char *msg, int type) {
	char buf_[kMaxInputLength];
	snprintf(buf_, sizeof(buf_), "%s%s", msg, add.c_str());
	act_with_exception_handling(buf_, type);
}

// Picks the object shown as $o in combat messages, by the damage source.
const WeapForAct InitWeapForAct(CharData *ch, ESkill skill_id, fight::EDamageSource damage_source) {
	WeapForAct weap;
	int weap_i = 0;

	switch (skill_id) {
		case ESkill::kBackstab:
		case ESkill::kThrow: weap = GET_EQ(ch, EEquipPos::kWield);
			if (!weap.get_prototype_raw_ptr()) {
				weap_i = GetObjRnum(kDummyKnight);
				if (0 <= weap_i) {
					weap = obj_proto[weap_i];
				}
			}
			break;

		case ESkill::kBash: weap = GET_EQ(ch, EEquipPos::kShield);
			if (!weap.get_prototype_raw_ptr()) {
				weap_i = GetObjRnum(kDummyShield);
				if (0 <= weap_i) {
					weap = obj_proto[weap_i];
				}
			}
			break;

		default:
			// Голый удар рукой (kHit) - без предмета в сообщении; остальное - условное оружие.
			if (damage_source != fight::EDamageSource::kHit) {
				weap_i = GetObjRnum(kDummyWeapon);
				if (0 <= weap_i) {
					weap = obj_proto[weap_i];
				}
			}
	}

	return weap;
}

typedef std::map<ESkill, std::string> ESkill_name_by_value_t;
typedef std::map<const std::string, ESkill> ESkill_value_by_name_t;
ESkill_name_by_value_t ESkill_name_by_value;
ESkill_value_by_name_t ESkill_value_by_name;

void init_ESkill_ITEM_NAMES() {
	ESkill_name_by_value.clear();
	ESkill_value_by_name.clear();

	ESkill_name_by_value[ESkill::kUndefined] = "kUndefined";
	ESkill_name_by_value[ESkill::kAny] = "kAny";
	ESkill_name_by_value[ESkill::kGlobalCooldown] = "kGlobalCooldown";
	ESkill_name_by_value[ESkill::kProtect] = "kProtect";
	ESkill_name_by_value[ESkill::kIntercept] = "kIntercept";
	ESkill_name_by_value[ESkill::kLeftHit] = "kLeftHit";
	ESkill_name_by_value[ESkill::kHammer] = "kHammer";
	ESkill_name_by_value[ESkill::kOverwhelm] = "kOverwhelm";
	ESkill_name_by_value[ESkill::kPoisoning] = "kPoisoning";
	ESkill_name_by_value[ESkill::kSense] = "kSense";
	ESkill_name_by_value[ESkill::kRiding] = "kRiding";
	ESkill_name_by_value[ESkill::kHideTrack] = "kHideTrack";
	ESkill_name_by_value[ESkill::kReligion] = "kReligion";
	ESkill_name_by_value[ESkill::kSkinning] = "kSkinning";
	ESkill_name_by_value[ESkill::kMultiparry] = "kMultiparry";
	ESkill_name_by_value[ESkill::kCutting] = "kCutting";
	ESkill_name_by_value[ESkill::kReforging] = "kReforging";
	ESkill_name_by_value[ESkill::kShieldBash] = "kShieldBash";
	ESkill_name_by_value[ESkill::kLeadership] = "kLeadership";
	ESkill_name_by_value[ESkill::kPunctual] = "kPunctual";
	ESkill_name_by_value[ESkill::kAwake] = "kAwake";
	ESkill_name_by_value[ESkill::kIdentify] = "kIdentify";
	ESkill_name_by_value[ESkill::kHearing] = "kHearing";
	ESkill_name_by_value[ESkill::kCreatePotion] = "kCreatePotion";
	ESkill_name_by_value[ESkill::kCreateScroll] = "kCreateScroll";
	ESkill_name_by_value[ESkill::kCreateWand] = "kCreateWand";
	ESkill_name_by_value[ESkill::kPry] = "kPry";
	ESkill_name_by_value[ESkill::kArmoring] = "kArmoring";
	ESkill_name_by_value[ESkill::kHangovering] = "kHangovering";
	ESkill_name_by_value[ESkill::kFirstAid] = "kFirstAid";
	ESkill_name_by_value[ESkill::kCampfire] = "kCampfire";
	ESkill_name_by_value[ESkill::kCreateBow] = "kCreateBow";
	ESkill_name_by_value[ESkill::kThrow] = "kThrow";
	ESkill_name_by_value[ESkill::kBackstab] = "kBackstab";
	ESkill_name_by_value[ESkill::kBash] = "kBash";
	ESkill_name_by_value[ESkill::kHide] = "kHide";
	ESkill_name_by_value[ESkill::kKick] = "kKick";
	ESkill_name_by_value[ESkill::kPickLock] = "kPickLock";
	ESkill_name_by_value[ESkill::kPunch] = "kPunch";
	ESkill_name_by_value[ESkill::kRescue] = "kRescue";
	ESkill_name_by_value[ESkill::kSneak] = "kSneak";
	ESkill_name_by_value[ESkill::kSteal] = "kSteal";
	ESkill_name_by_value[ESkill::kTrack] = "kTrack";
	ESkill_name_by_value[ESkill::kClubs] = "kClubs";
	ESkill_name_by_value[ESkill::kAxes] = "kAxes";
	ESkill_name_by_value[ESkill::kLongBlades] = "kLongBlades";
	ESkill_name_by_value[ESkill::kShortBlades] = "kShortBlades";
	ESkill_name_by_value[ESkill::kNonstandart] = "kNonstandart";
	ESkill_name_by_value[ESkill::kTwohands] = "kTwohands";
	ESkill_name_by_value[ESkill::kPicks] = "kPicks";
	ESkill_name_by_value[ESkill::kSpades] = "kSpades";
	ESkill_name_by_value[ESkill::kSideAttack] = "kSideAttack";
	ESkill_name_by_value[ESkill::kDisarm] = "kDisarm";
	ESkill_name_by_value[ESkill::kParry] = "kParry";
	ESkill_name_by_value[ESkill::kCharge] = "kCharge";
	ESkill_name_by_value[ESkill::kMorph] = "kMorph";
	ESkill_name_by_value[ESkill::kBows] = "kBows";
	ESkill_name_by_value[ESkill::kAddshot] = "kAddshot";
	ESkill_name_by_value[ESkill::kDisguise] = "kDisguise";
	ESkill_name_by_value[ESkill::kDodge] = "kDodge";
	ESkill_name_by_value[ESkill::kShieldBlock] = "kShieldBlock";
	ESkill_name_by_value[ESkill::kLooking] = "kLooking";
	ESkill_name_by_value[ESkill::kChopoff] = "kChopoff";
	ESkill_name_by_value[ESkill::kRepair] = "kRepair";
	ESkill_name_by_value[ESkill::kDazzle] = "kDazzle";
	ESkill_name_by_value[ESkill::kThrowout] = "kThrowout";
	ESkill_name_by_value[ESkill::kSharpening] = "kSharpening";
	ESkill_name_by_value[ESkill::kCourage] = "kCourage";
	ESkill_name_by_value[ESkill::kJinx] = "kJinx";
	ESkill_name_by_value[ESkill::kNoParryHit] = "kNoParryHit";
	ESkill_name_by_value[ESkill::kTownportal] = "kTownportal";
	ESkill_name_by_value[ESkill::kMakeStaff] = "kMakeStaff";
	ESkill_name_by_value[ESkill::kMakeBow] = "kMakeBow";
	ESkill_name_by_value[ESkill::kMakeWeapon] = "kMakeWeapon";
	ESkill_name_by_value[ESkill::kMakeArmor] = "kMakeArmor";
	ESkill_name_by_value[ESkill::kMakeJewel] = "kMakeJewel";
	ESkill_name_by_value[ESkill::kMakeWear] = "kMakeWear";
	ESkill_name_by_value[ESkill::kMakePotion] = "kMakePotion";
	ESkill_name_by_value[ESkill::kDigging] = "kDigging";
	ESkill_name_by_value[ESkill::kJewelry] = "kJewelry";
	ESkill_name_by_value[ESkill::kWarcry] = "kWarcry";
	ESkill_name_by_value[ESkill::kTurnUndead] = "kTurnUndead";
	ESkill_name_by_value[ESkill::kIronwind] = "kIronwind";
	ESkill_name_by_value[ESkill::kStrangle] = "kStrangle";
	ESkill_name_by_value[ESkill::kAirMagic] = "kAirMagic";
	ESkill_name_by_value[ESkill::kFireMagic] = "kFireMagic";
	ESkill_name_by_value[ESkill::kWaterMagic] = "kWaterMagic";
	ESkill_name_by_value[ESkill::kEarthMagic] = "kEarthMagic";
	ESkill_name_by_value[ESkill::kLightMagic] = "kLightMagic";
	ESkill_name_by_value[ESkill::kDarkMagic] = "kDarkMagic";
	ESkill_name_by_value[ESkill::kMindMagic] = "kMindMagic";
	ESkill_name_by_value[ESkill::kLifeMagic] = "kLifeMagic";
	ESkill_name_by_value[ESkill::kMakeAmulet] = "kMakeAmulet";
	ESkill_name_by_value[ESkill::kStun] = "kStun";
	ESkill_name_by_value[ESkill::kFrenzy] = "kFrenzy";
	ESkill_name_by_value[ESkill::kSlay] = "kSlay";

	for (const auto &i: ESkill_name_by_value) {
		ESkill_value_by_name[i.second] = i.first;
	}

	// Alias used as the default sheaf id in lib/cfg/skill_msg.xml (issue #3310).
	// "kDefault" resolves to ESkill::kUndefined; the reverse map keeps "kUndefined".
	ESkill_value_by_name["kDefault"] = ESkill::kUndefined;
}

template<>
ESkill ITEM_BY_NAME(const std::string &name) {
	if (ESkill_name_by_value.empty()) {
		init_ESkill_ITEM_NAMES();
	}
	return ESkill_value_by_name.at(name);
}

template<>
const std::string &NAME_BY_ITEM<ESkill>(const ESkill item) {
	if (ESkill_name_by_value.empty()) {
		init_ESkill_ITEM_NAMES();
	}
	return ESkill_name_by_value.at(item);
}

template<>
const std::map<ESkill, std::string> &NAMES_OF<ESkill>() {
	if (ESkill_name_by_value.empty()) {
		init_ESkill_ITEM_NAMES();
	}
	return ESkill_name_by_value;
}


///
/// \param add = "", строка для добавления после основного сообщения (краткий режим щитов)
///
// Intensity adverb for a hit, substituted into the {intensity} placeholder of
// kFightHit* messages. issue.unstable-hotfixes: graded by ABSOLUTE damage (HP)
// via MUD::PointsIntensity's <damage> table. The empty mid tier ("normal hit,
// no adverb") collapses cleanly because each table row carries its own trailing
// space.
static const std::string &HitIntensity(int dam, const CharData * /*striker*/) {
	// issue.unstable-hotfixes: grade the hit by ABSOLUTE damage (HP). The earlier
	// percentage scale (dam * 100 / striker max HP) was unintuitive for players --
	// the same hit read differently depending on who threw it. The <damage> table
	// thresholds in points_intensity.xml are now absolute HP values.
	return MUD::PointsIntensity().Resolve(points_intensity::ECategory::kDamage, dam);
}

// Renders one combat-message set (god/death/hit/miss x char/vict/room) for the given
// damage source from its message container, reproducing the legacy colouring and
// brief-shields handling. Returns false only when neither the source's own sheaf nor the
// default sheaf has anything to say for this category - the caller may then fall back to a
// generic message.
template<typename IdEnum, typename MsgEnum>
static bool SendCombatMessages(msg_container::MsgContainer<IdEnum, MsgEnum> &cont, IdEnum id,
							   int dam, CharData *ch, CharData *vict,
							   bool white_color, bool reflect, const WeapForAct &weap, const std::string &add) {
	MsgEnum to_char{}, to_vict{}, to_room{};
	const char *char_color = "&y&q";	// colour wrap for the attacker line
	const char *vict_color = nullptr;	// colour wrap for the victim line (nullptr - no wrap)

	if (!vict->IsNpc() && (GetRealLevel(vict) >= kLvlImmortal) && !ch->IsFlagged(EPlrFlag::kWriting)) {
		to_char = MsgEnum::kFightGodToChar;
		to_vict = MsgEnum::kFightGodToVict;
		to_room = MsgEnum::kFightGodToRoom;
		char_color = white_color ? "&W&q" : "&y&q";
	} else if (dam != 0) {
		if (vict->GetPosition() == EPosition::kDead) {
			to_char = MsgEnum::kFightDeathToChar;
			to_vict = MsgEnum::kFightDeathToVict;
			to_room = MsgEnum::kFightDeathToRoom;
		} else {
			to_char = MsgEnum::kFightHitToChar;
			to_vict = MsgEnum::kFightHitToVict;
			to_room = MsgEnum::kFightHitToRoom;
		}
		char_color = "&Y&q";
		vict_color = "&R&q";
	} else if (ch != vict) {
		to_char = MsgEnum::kFightMissToChar;
		to_vict = MsgEnum::kFightMissToVict;
		to_room = MsgEnum::kFightMissToRoom;
		char_color = white_color ? "&W&q" : "&y&q";
		vict_color = "&r&q";
	} else {
		return true;	// dam == 0 && ch == vict: ничего не выводим (как в старом коде)
	}

	// Берём связку самого источника урона, если в ней есть хоть одно сообщение этой
	// категории (это сохраняет '#'-пропуски внутри категории, например отсутствие
	// сообщения "наносящему" у серверного урона); иначе - связку по умолчанию.
	const bool own = cont.IsKnown(id)
		&& (cont[id].HasMessage(to_char) || cont[id].HasMessage(to_vict) || cont[id].HasMessage(to_room));
	const auto &sheaf = own ? cont[id] : cont[IdEnum::kUndefined];
	if (!sheaf.HasMessage(to_char) && !sheaf.HasMessage(to_vict) && !sheaf.HasMessage(to_room)) {
		return false;
	}

	brief_shields brief(ch, vict, weap, add);
	brief.reflect = reflect;

	// Substitute the {intensity} placeholder on weapon-hit messages (issue #3322;
	// issue.mag-points step 2: switched from absolute-damage tiers to percentage
	// lookup against MUD::PointsIntensity). Messages without the placeholder
	// (skills/spells, death/miss/god lines) are used as-is.
	const std::string &intensity = HitIntensity(dam, ch);
	auto resolve = [&](MsgEnum type, std::string &buf) -> const char * {
		const std::string &raw = sheaf.GetMessage(type);
		if (raw.find("{intensity}") == std::string::npos) {
			return raw.c_str();
		}
		buf = fmt::format(fmt::runtime(raw), fmt::arg("intensity", intensity));
		return buf.c_str();
	};

	if (sheaf.HasMessage(to_char)) {
		std::string buf;
		SendMsgToChar(char_color, ch);
		brief.act_to_char(resolve(to_char, buf));
		SendMsgToChar("&Q&n", ch);
	}
	if (sheaf.HasMessage(to_vict)) {
		std::string buf;
		if (vict_color) {
			SendMsgToChar(vict_color, vict);
		}
		brief.act_to_vict(resolve(to_vict, buf));
		if (vict_color) {
			SendMsgToChar("&Q&n", vict);
		}
	}
	if (sheaf.HasMessage(to_room)) {
		std::string buf;
		brief.act_to_room(resolve(to_room, buf));
	}
	return true;
}

int SendSkillMessages(int dam, CharData *ch, CharData *vict, ESpell spell_id, const std::string add) {
	const bool reflect = (spell_id == ESpell::kFireShield || spell_id == ESpell::kMagicGlass);
	const auto weap = InitWeapForAct(ch, ESkill::kUndefined, fight::EDamageSource::kUndefined);
	return SendCombatMessages(MUD::SpellMessages(), spell_id, dam, ch, vict, false, reflect, weap, add);
}

int SendSkillMessages(int dam, CharData *ch, CharData *vict, ESkill skill_id, const std::string add) {
	const bool white = (skill_id == ESkill::kBackstab || skill_id == ESkill::kThrow
						|| skill_id == ESkill::kBash || skill_id == ESkill::kKick);
	const auto weap = InitWeapForAct(ch, skill_id, fight::EDamageSource::kUndefined);
	return SendCombatMessages(MUD::SkillMessages(), skill_id, dam, ch, vict, white, false, weap, add);
}

int SendSkillMessages(int dam, CharData *ch, CharData *vict, fight::EDamageSource damage_source, const std::string add) {
	// Урон от триггеров (odamage и т.п.) озвучивает автор скрипта - сами ничего не выводим.
	if (damage_source == fight::EDamageSource::kTriggerDeath) {
		return 1;
	}
	const auto weap = InitWeapForAct(ch, ESkill::kUndefined, damage_source);
	return SendCombatMessages(MUD::FightMessages(), damage_source, dam, ch, vict, false, false, weap, add);
}
 
/* неточный дубль CalcSaving
int GetRealSave(CharData *ch, const ESkill skill_id) {
	int rate = static_cast<int>(round(GetSave(ch, MUD::Skill(skill_id).save_type) * kSaveWeight));

	switch (MUD::Skill(skill_id).save_type) {
		case ESaving::kStability:
			rate -= dex_bonus(GetRealCon(ch) + (mount::IsOnHorse(ch) ? 20 : 0));
			break;
		case ESaving::kReflex:
			rate -= dex_bonus(GetRealDex(ch) + (mount::IsOnHorse(ch) ? -20 : 0));
			break;
		case ESaving::kCritical:
			rate -= dex_bonus(GetRealCon(ch));
			break;
		case ESaving::kWill:
			rate -= dex_bonus(GetRealWis(ch));
			break;
		default:
			break;
	}
	return rate;
}
*/ 

// Здесь считается СОПРОТИВЛЕНИЕ жертвы: в MakeSkillTest порог успеха равен actor_rate - victim_rate,
// так что чем больше rate, тем умение проходит хуже. Знак у модификаторов жертвы здесь обратный
// тому, что в CalcCurrentSkill, где victim_modi попадает в сумму со знаком плюс (percent =
// base_percent + bonus + victim_sav + victim_modi/2) и потому уменьшается.
int CalculateVictimRate(CharData *ch, const ESkill skill_id, CharData *vict) {
	if (!vict) {
		return 0;
	}

	int rate = 0;

	switch (skill_id) {

		case ESkill::kBackstab: {
			if ((vict->GetPosition() >= EPosition::kFight) && AFF_FLAGGED(vict, EAffect::kAwarness)) {
				rate += 30;
			}
			rate += dex_bonus(GetRealDex(vict));
			//rate -= SizeApp(GET_POS_SIZE(vict)).ac;
			break;
		}

		case ESkill::kCharge: {
			if (vict->IsFlagged(EPrf::kAwake)) {
				rate += CalculateSkillAwakeModifier(ch, vict);
			}
			break;
		}

		case ESkill::kBash: {
			if (vict->GetPosition() < EPosition::kFight && vict->GetPosition() >= EPosition::kSleep) {
				rate -= 20;
			}
			if (vict->IsFlagged(EPrf::kAwake)) {
				rate += CalculateSkillAwakeModifier(ch, vict);
			}
			break;
		}
		case ESkill::kSlay: {
			if (vict->IsFlagged(EPrf::kAwake)) {
				rate += CalculateSkillAwakeModifier(ch, vict);
			}
			break;
		}

		case ESkill::kHide: {
			if (AWAKE(vict)) {
				rate -= IntApp(GetRealInt(vict)).observation;
			}
			break;
		}

		case ESkill::kKick: {
			//rate += SizeApp(GET_POS_SIZE(vict)).interpolate;
			rate += GetRealCon(vict);
			if (vict->IsFlagged(EPrf::kAwake)) {
				rate += CalculateSkillAwakeModifier(ch, vict);
			}
			break;
		}

		case ESkill::kSneak: {
			if (AWAKE(vict)) {
				rate -= IntApp(GetRealInt(vict)).observation;
			}
			break;
		}

		case ESkill::kSteal: {
			if (AWAKE(vict)) {
				rate -= IntApp(GetRealInt(vict)).observation;
			}
			break;
		}

		case ESkill::kTrack: {
			rate += GetRealCon(vict) / 2;
			break;
		}

		case ESkill::kMultiparry:
		case ESkill::kParry: {
			rate = 100;
			break;
		}

		case ESkill::kIntercept: {
			rate -= dex_bonus(GetRealDex(vict));
			rate -= SizeApp(GET_POS_SIZE(vict)).interpolate;
			break;
		}

		case ESkill::kProtect: {
			rate = 50;
			break;
		}

		case ESkill::kDisarm: {
			rate += dex_bonus(GetRealStr(ch));
			if (GET_EQ(vict, EEquipPos::kBoths))
				rate -= 10;
			if (vict->IsFlagged(EPrf::kAwake))
				rate += CalculateSkillAwakeModifier(ch, vict);
			break;
		}

		case ESkill::kDisguise: {
			if (AWAKE(vict))
				rate -= IntApp(GetRealInt(vict)).observation;
			break;
		}

		case ESkill::kDodge: {
			rate -= dex_bonus(GetRealDex(vict));
			break;
		}

		case ESkill::kChopoff: {
			if (AWAKE(vict) || AFF_FLAGGED(vict, EAffect::kAwarness) || vict->IsFlagged(EMobFlag::kMobAwake))
				rate -= 20;
			if (vict->IsFlagged(EPrf::kAwake))
				rate += CalculateSkillAwakeModifier(ch, vict);
			break;
		}

		case ESkill::kHammer: {
			if (vict->IsNpc())
				rate -= SizeApp(GET_POS_SIZE(vict)).shocking / 2;
			else
				rate -= SizeApp(GET_POS_SIZE(vict)).shocking;
			break;
		}

		case ESkill::kOverwhelm: {
			rate -= GetRealCon(vict);
			break;
		}

		case ESkill::kPunctual: {
			// Наблюдательность жертвы повышает её сопротивление: rate здесь вычитается из
			// броска нападающего, так что знак обратный тому, что в CalcCurrentSkill.
			rate += IntApp(GetRealInt(vict)).observation;
			break;
		}

		case ESkill::kAwake: {
			rate -= IntApp(GetRealInt(vict)).observation;
		}
			break;

		case ESkill::kPry: {
			if (sight::CanSee(vict, ch) && AWAKE(vict)) {
				rate -= IntApp(GetRealInt(ch)).observation;
			}
			break;
		}

		case ESkill::kStrangle: {
			if (sight::CanSee(ch, vict) && (vict->IsFlagged(EPrf::kAwake))) {
				rate += CalculateSkillAwakeModifier(ch, vict);
			}
			break;
		}

		case ESkill::kDazzle: {
			if (sight::CanSee(ch, vict) && (vict->IsFlagged(EPrf::kAwake))) {
				rate += CalculateSkillAwakeModifier(ch, vict);
			}
			break;
		}

		case ESkill::kStun: {
			if (vict->IsFlagged(EPrf::kAwake))
				rate += CalculateSkillAwakeModifier(ch, vict);
			break;
		}

		case ESkill::kPoisoning: {
			// issue #4120: общий хвост функции вычитает спасбросок целиком, а у моба 20+ уровня он
			// -80...-107 -- на уровне всего умения. Второй и третий стак яда идут только через эту
			// проверку, и против сильных мобов она давала около нуля. Прибавляем спасбросок здесь:
			// хвост делит набранный rate на два, поэтому в итоге вычитается его половина.
			rate += CalcSaving(ch, vict, MUD::Skill(skill_id).save_type, false);
			break;
		}

		default: {
			rate = 0;
			break;
		}
	}

	if (!MUD::Skill(skill_id).autosuccess) {
		rate /= 2;
		rate -= CalcSaving(ch, vict, MUD::Skill(skill_id).save_type, false);
	}
	return rate;
}

// \TODO По-хорошему, нужна отдельно функция, которая считает голый скилл с бонусами от перков
// И отдельно - бонус от статов и всего прочего. Однако не вижу сейчас смысла этим заниматься,
// потому что по-хорошему половина этих параметров должна находиться в описании соответствующей абилки
// которого не имеется и которое сейчас вводить не время.
int CalculateSkillRate(CharData *ch, const ESkill skill_id, CharData *vict) {
	int base_percent = GetSkill(ch, skill_id);
	int parameter_bonus = 0; // бонус от ключевого параметра
	int bonus = 0; // бонус от дополнительных параметров.
	int size = 0; // бонусы/штрафы размера (не спрашивайте...)

	if (base_percent <= 0) {
		return 0;
	}

	base_percent += IntApp(GetRealInt(ch)).to_skilluse;
	if (!ch->IsNpc() && !ch->affected.empty()) {
		for (const auto &aff: ch->affected) {
			if (aff->location == EApply::kPlague) {
				base_percent -= number(GetSkill(ch, skill_id) * 0.4, GetSkill(ch, skill_id) * 0.05);
			}
		}
	}

	if (!ch->IsNpc()) {
		size = std::max(0, GET_REAL_SIZE(ch) - 50);
	} else {
		size = SizeApp(GET_POS_SIZE(ch)).interpolate / 2;
	}

	switch (skill_id) {

		case ESkill::kHideTrack: {
			parameter_bonus += GetRealInt(ch);
			break;
		}

		case ESkill::kBackstab: {
			parameter_bonus += dex_bonus(GetRealDex(ch)) * 2;
			if (IsAwakeOthers(ch) || IsEquipInMetall(ch)) {
				bonus += -50;
			}
			if (vict) {
				if (!sight::CanSee(vict, ch)) {
					bonus += 25;
				}
				if (vict->GetPosition() < EPosition::kFight) {
					bonus += (20 * (EPosition::kFight - vict->GetPosition()));
				}
			}
			break;
		}

		case ESkill::kBash: {
			parameter_bonus += dex_bonus(GetRealDex(ch));
			bonus = (GET_REAL_SIZE(ch) - 50) + (GET_EQ(ch, EEquipPos::kShield) ?
							WeaponApp(std::clamp(GET_EQ(ch, EEquipPos::kShield)->get_weight(), 0, 35)).bashing : 0);
			if (ch->IsFlagged(EPrf::kAwake)) {
				bonus = -50;
			}
			if (ch->IsNpc()) {
				bonus += GetRealLevel(ch);
			}
			break;
		}

		case ESkill::kCharge: {
			bonus += calc_initiative(ch, false) + (ch->get_real_max_move() / 15);
			break;
		}

		case ESkill::kShieldBash: {
			parameter_bonus += GetRealStr(ch);
			break;
		}

		case ESkill::kSlay: {
			parameter_bonus += dex_bonus(GetRealDex(ch));
			break;
		}

		case ESkill::kHide: {
			parameter_bonus += dex_bonus(GetRealDex(ch));
			bonus = SizeApp(GET_POS_SIZE(ch)).ac;
			if (IsAwakeOthers(ch) || IsEquipInMetall(ch)) {
				bonus -= 50;
			}
			if (is_dark(ch->in_room)) {
				bonus += 25;
			}
			if (SECT(ch->in_room) == ESector::kInside) {
				bonus += 20;
			} else if (SECT(ch->in_room) == ESector::kCity) {
				bonus -= 15;
			} else if (SECT(ch->in_room) == ESector::kForest) {
				bonus += 20;
			} else if (SECT(ch->in_room) == ESector::kHills
				|| SECT(ch->in_room) == ESector::kMountain) {
				bonus += 10;
			}
			break;
		}

		case ESkill::kKick: {
			if (!mount::IsOnHorse(ch) && mount::IsOnHorse(vict)) {
				base_percent = 0;
			} else {
				parameter_bonus += GetRealStr(ch);
				if (AFF_FLAGGED(vict, EAffect::kHold)) {
					bonus += 50;
				}
			}
			break;
		}

		case ESkill::kPickLock: {
			parameter_bonus = dex_bonus(GetRealDex(ch));
			break;
		}

		case ESkill::kRescue: {
			parameter_bonus = dex_bonus(GetRealDex(ch));
			break;
		}

		case ESkill::kSneak: {
			parameter_bonus = dex_bonus(GetRealDex(ch));
			if (IsAwakeOthers(ch) || IsEquipInMetall(ch))
				bonus -= 50;
			if (SECT(ch->in_room) == ESector::kCity)
				bonus -= 10;
			if (is_dark(ch->in_room)) {
				bonus += 20;
			}
			if (vict) {
				if (!sight::CanSee(vict, ch))
					bonus += 25;
			}
			break;
		}

		case ESkill::kSteal: {
			parameter_bonus = dex_bonus(GetRealDex(ch));
			if (IsAwakeOthers(ch) || IsEquipInMetall(ch))
				bonus -= 50;
			if (is_dark(ch->in_room))
				bonus += 20;
			if (vict) {
				if (!sight::CanSee(vict, ch))
					bonus += 25;
				if (AWAKE(vict)) {
					if (AFF_FLAGGED(vict, EAffect::kAwarness))
						bonus -= 30;
				}
			}
			break;
		}

		case ESkill::kTrack: {
			parameter_bonus = IntApp(GetRealInt(ch)).observation;
			if (SECT(ch->in_room) == ESector::kForest
				|| SECT(ch->in_room) == ESector::kField) {
				bonus += 10;
			}
			if (SECT(ch->in_room) == ESector::kUnderwater) {
				bonus -= 30;
			}
			bonus = GetComplexSkillMod(ch, ESkill::kUndefined, GAPPLY_SKILL_SUCCESS, bonus);
			if (SECT(ch->in_room) == ESector::kWaterSwim
				|| SECT(ch->in_room) == ESector::kWaterNoswim
				|| SECT(ch->in_room) == ESector::kOnlyFlying
				|| SECT(ch->in_room) == ESector::kUnderwater
				|| SECT(ch->in_room) == ESector::kSecret
				|| ROOM_FLAGGED(ch->in_room, ERoomFlag::kNoTrack)) {
				parameter_bonus = 0;
				bonus = -100;
			}

			break;
		}

		case ESkill::kSense: {
			parameter_bonus += IntApp(GetRealInt(ch)).observation;
			break;
		}

		case ESkill::kMultiparry:
		case ESkill::kParry: {
			parameter_bonus += dex_bonus(GetRealDex(ch));
			if (ch->battle_affects.get(kEafAwake)) {
				bonus += GetSkill(ch, ESkill::kAwake);
			}
			if (GET_EQ(ch, EEquipPos::kHold)
				&& GET_EQ(ch, EEquipPos::kHold)->get_type() == EObjType::kWeapon) {
				bonus += WeaponApp(std::clamp(GET_EQ(ch, EEquipPos::kHold)->get_weight(), 0, 50)).parrying;
			}
			break;
		}

		case ESkill::kShieldBlock: {
			parameter_bonus += dex_bonus(GetRealDex(ch));
			bonus += GET_EQ(ch, EEquipPos::kShield) ?
					 std::clamp(GET_EQ(ch, EEquipPos::kShield)->get_weight() - 20, 0, 10) : 0;
			break;
		}

		case ESkill::kIntercept: {
			parameter_bonus += dex_bonus(GetRealDex(ch));
			if (vict) {
				bonus += SizeApp(GET_POS_SIZE(vict)).interpolate;
			}
			break;
		}

		case ESkill::kProtect: {
			parameter_bonus = dex_bonus(GetRealDex(ch)) + size;
			break;
		}

		case ESkill::kBows: {
			parameter_bonus = dex_bonus(GetRealDex(ch));
			break;
		}

		case ESkill::kLooking:[[fallthrough]];
		case ESkill::kHearing: {
			parameter_bonus += IntApp(GetRealInt(ch)).observation;
			break;
		}

		case ESkill::kDisarm: {
			parameter_bonus += (dex_bonus(GetRealDex(ch)) + dex_bonus(GetRealStr(ch))) / 2;
			break;
		}

		case ESkill::kAddshot: {
			if (IsEquipInMetall(ch)) {
				bonus -= 20;
			}
			break;
		}

		case ESkill::kNoParryHit: {
			parameter_bonus = dex_bonus(GetRealDex(ch));
			break;
		}

		case ESkill::kDisguise: {
			parameter_bonus = dex_bonus(GetRealDex(ch)) - SizeApp(GET_POS_SIZE(ch)).ac;
			if (IsAwakeOthers(ch))
				bonus -= 100;
			if (is_dark(ch->in_room))
				bonus += 15;
			if (SECT(ch->in_room) == ESector::kCity)
				bonus -= 15;
			else if (SECT(ch->in_room) == ESector::kForest)
				bonus += 10;
			else if (SECT(ch->in_room) == ESector::kHills
				|| SECT(ch->in_room) == ESector::kMountain)
				bonus += 5;
			if (IsEquipInMetall(ch))
				bonus -= 30;

			break;
		}

		case ESkill::kDodge: {
			parameter_bonus = -SizeApp(GET_POS_SIZE(ch)).ac + dex_bonus(GetRealDex(ch));
			if (IsEquipInMetall(ch))
				bonus -= 40;
			break;
		}

		case ESkill::kChopoff: {
			parameter_bonus = dex_bonus(GetRealDex(ch));
			if (IsEquipInMetall(ch)) {
				bonus -= 10;
			}
			if (vict) {
				if (!sight::CanSee(vict, ch))
					bonus += 10;
				if (vict->GetPosition() < EPosition::kSit)
					bonus -= 50;
			}
			break;
		}

		case ESkill::kHammer: {
			bonus = size + dex_bonus(GetRealStr(ch));
			break;
		}

		case ESkill::kOverwhelm: {
			bonus = dex_bonus(GetRealStr(ch));
			if (GET_EQ(ch, EEquipPos::kWield)) {
				bonus += WeaponApp(GET_EQ(ch, EEquipPos::kWield)->get_weight()).shocking;
			} else {
				if (GET_EQ(ch, EEquipPos::kBoths)) {
					bonus += WeaponApp(GET_EQ(ch, EEquipPos::kBoths)->get_weight()).shocking;
				}
			}
			break;
		}

		case ESkill::kLeadership: {
			parameter_bonus += ChaApp(GetRealCha(ch)).leadership;
			break;
		}

		case ESkill::kPunctual: {
			parameter_bonus = dex_bonus(GetRealInt(ch));
			if (GET_EQ(ch, EEquipPos::kWield))
				bonus += std::max(18, GET_EQ(ch, EEquipPos::kWield)->get_weight()) - 18
					+ std::max(25, GET_EQ(ch, EEquipPos::kWield)->get_weight()) - 25
					+ std::max(30, GET_EQ(ch, EEquipPos::kWield)->get_weight()) - 30;
			if (GET_EQ(ch, EEquipPos::kHold))
				bonus += std::max(18, GET_EQ(ch, EEquipPos::kHold)->get_weight()) - 18
					+ std::max(25, GET_EQ(ch, EEquipPos::kHold)->get_weight()) - 25
					+ std::max(30, GET_EQ(ch, EEquipPos::kHold)->get_weight()) - 30;
			if (GET_EQ(ch, EEquipPos::kBoths))
				bonus += std::max(25, GET_EQ(ch, EEquipPos::kBoths)->get_weight()) - 25
					+ std::max(30, GET_EQ(ch, EEquipPos::kBoths)->get_weight()) - 30;
			break;
		}

		case ESkill::kAwake: {
			parameter_bonus = dex_bonus(GetRealDex(ch));
			bonus += IntApp(GetRealInt(ch)).observation;
		}
			break;

		case ESkill::kIdentify: {
			parameter_bonus = IntApp(GetRealInt(ch)).observation;
			break;
		}

		case ESkill::kPry: {
			parameter_bonus = ChaApp(GetRealCha(ch)).illusive;
			if (vict) {
				if (!sight::CanSee(vict, ch)) {
					bonus += 50;
				}
			}
			break;
		}

		case ESkill::kHangovering: {
			parameter_bonus = GetRealCon(ch) / 2;
			break;
		}

		case ESkill::kCampfire: {
			if (get_room_sky(ch->in_room) == kSkyRaining)
				bonus -= 50;
			else if (get_room_sky(ch->in_room) != kSkyLightning)
				bonus -= number(10, 25);
			break;
		}

		case ESkill::kRiding: {
			bonus = ChaApp(GetRealCha(ch)).leadership;
			break;
		}

		case ESkill::kStrangle: {
			bonus = dex_bonus(GetRealDex(ch));
			if (AFF_FLAGGED(vict, EAffect::kHold)) {
				bonus += 30;
			} else {
				if (!sight::CanSee(ch, vict))
					bonus += 20;
			}
			break;
		}

		case ESkill::kDazzle: {
			bonus += dex_bonus(GetRealDex(ch));
			break;
		}

		case ESkill::kStun: {
			parameter_bonus = dex_bonus(GetRealStr(ch));
			if (GET_EQ(ch, EEquipPos::kWield))
				bonus += WeaponApp(GET_EQ(ch, EEquipPos::kWield)->get_weight()).shocking;
			else if (GET_EQ(ch, EEquipPos::kBoths))
				bonus += WeaponApp(GET_EQ(ch, EEquipPos::kBoths)->get_weight()).shocking;
			break;
		}
		default: break;
	}

	if (AFF_FLAGGED(ch, EAffect::kNoobRegen)) {
		bonus += 5;
	}

	double rate = 0;
//	if (MakeLuckTest(ch, vict) != ELuckTestResult::kLuckTestFail) {
		rate = round(std::max(0, base_percent - kNoviceSkillThreshold) * kSkillWeight
						 + std::min(kNoviceSkillThreshold, base_percent) * kNoviceSkillWeight
						 + bonus * kBonusWeight
						 + parameter_bonus * kParameterWeight);
//	}

	return static_cast<int>(rate);
}

bool CritLuckTest(CharData *ch, CharData *vict) {
	if (MakeLuckTest(ch, vict) == ELuckTestResult::kLuckTestCriticalSuccess)
		return true;
	return false;
}

ELuckTestResult MakeLuckTest(CharData *ch, CharData *vict) {
	int luck = ch->calc_morale();

	if (AFF_FLAGGED(ch, EAffect::kDeafness)) {
		luck -= 20;
	}
	if (vict && CanUseFeat(vict, EFeat::kWarriorSpirit)) {
		luck -= 10;
	}

	const int prob = number(0, 999);
	if (luck < 0) {
		luck = luck * 10;
	}
	const int bonus_limit = std::min(150, std::max(1, luck - 50));
	int fail_limit = std::min(990, 950 + luck * 10 / 6);
	if (luck >= 50) {
		fail_limit = 999;
	}
	if (prob >= fail_limit) {   // Абсолютный фейл 4.9 процента
		return ELuckTestResult::kLuckTestFail;
	} else if (prob < bonus_limit) {
		return ELuckTestResult::kLuckTestCriticalSuccess;
	}
	return ELuckTestResult::kLuckTestSuccess;
}

SkillRollResult MakeSkillTest(CharData *ch, ESkill skill_id, CharData *vict, bool need_log) {
	int actor_rate = CalculateSkillRate(ch, skill_id, vict);
	int victim_rate = CalculateVictimRate(ch, skill_id, vict);

	int success_threshold = std::max(0, actor_rate - victim_rate);// - MUD::Skill(skill_id).difficulty);
	int dice_roll = number(1, MUD::Skill(skill_id).difficulty); //number(1, kSkillDiceSize);
	SkillRollResult result;
	switch (MakeLuckTest(ch, vict)) {
		case ELuckTestResult::kLuckTestSuccess: 
			break;
		case ELuckTestResult::kLuckTestFail: 
			actor_rate = 0;
			break;
		case ELuckTestResult::kLuckTestCriticalSuccess: 
			actor_rate = MUD::Skill(skill_id).cap;
			result.CritLuck = true;
			break;
	}
	result.SkillRate = success_threshold;
	result.success = dice_roll <= success_threshold;
	result.critical = (dice_roll > kSkillCriticalSuccess) || (dice_roll < kSkillCriticalFailure);
	result.degree = std::abs(dice_roll - success_threshold) / kSkillDegreeDivider;
	result.degree = std::clamp(result.degree, kMinSkillDegree, kMaxSkillDegree);
	if (need_log)
		SendSkillRollMsg(ch, vict, skill_id, actor_rate, victim_rate, success_threshold, dice_roll, result);
	return result;
}

void SendSkillRollMsg(CharData *ch, CharData *victim, ESkill skill_id,
	int actor_rate, int victim_rate, int /*threshold*/, int roll, SkillRollResult &result) {
	std::stringstream buffer;
	int save = CalcSaving(ch, victim, MUD::Skill(skill_id).save_type, false);
	// Сколько в этом спасе от осторожного стиля: в Saving добавка уже сидит, но слитно с
	// остальным, и по строке подсчёта было не понять, откуда у жертвы взялось сопротивление.
	const int awake_save = CalcAwakeSaving(victim, MUD::Skill(skill_id).save_type);

//	sprintf(buf, "Saving2 == %d dex_bouus %d", save, dex_bonus(GetRealDex(victim)));
//	mudlog(buf, CMP, kLvlGreatGod, SYSLOG, true);
	buffer << kColorBoldCyn
		   << "Skill:'" << MUD::Skill(skill_id).name << "'"
//		   << " SkillRate: " << result.SkillRate
		   << " T.Percent:" << result.SkillRate
		   << " A.Rate:" << actor_rate
		<< " Vict:" << victim->get_name()
		<< " V.Rate:" << victim_rate
		<< " Dfclt:" << MUD::Skill(skill_id).difficulty
//		   << " Threshold: " << threshold
		   << " Percent:" << roll
		<< " Success:" << (result.success ? "&Gyes&C" : "&Rno&C")
//		   << " Crit: " << (result.critical ? "yes" : "no")
		   << " CritLuck:" << (result.CritLuck ? "&Gyes&C" : "&Rno&C")
//		   << " Degree: " << result.degree
		   << " SavType:" << saving_name.at(MUD::Skill(skill_id).save_type)
		   << " Saving:" << save
		   << " Awake:" << awake_save
		<< kColorNrm << "\r\n";
	SendToTC(ch, false, true, true, "%s", buffer.str().c_str());
	if (GET_GOD_FLAG(ch, EGf::kSkillTester) && skill_id != ESkill::kUndefined) {
		buffer.str("");
		buffer << "SKILLTEST:;" << GET_NAME(ch)
			   << ";Skill;" << MUD::Skill(skill_id).name
			   << ";T.Percent;" << result.SkillRate
			   << ";A.Rate;" << actor_rate
			   << ";Vict " << victim->get_name() << "(" << GET_MOB_VNUM(victim) << ");"
			   << ";V.Rate;" << victim_rate
			   << ";Dfclt;" << MUD::Skill(skill_id).difficulty
			   << ";Percent;"<< roll
			   << ";Success;" << (result.success ? "yes" : "no")
			   << ";CritLuck;" << (result.CritLuck ? "yes" : "no")
			   << ";SaviType;" << saving_name.at(MUD::Skill(skill_id).save_type)
			   << ";Saving;" << save
			   << ";Awake;" << awake_save;
		log("%s",  buffer.str().c_str());
	}
}

// \TODO Не забыть убрать после ребаланса умений
void SendSkillBalanceMsg(CharData *ch, const std::string &skill_name, int percent, int prob, bool success) {
	std::stringstream buffer;
	buffer << kColorBoldCyn
		   << "Skill: " << skill_name
		   << " Percent: " << percent
		   << " Prob: " << prob
		   << " Success: " << (success ? "yes" : "no")
		   << kColorNrm << "\r\n";
	SendToTC(ch, false, true, true, "%s", buffer.str().c_str());
}

int CalcCurrentSkill(CharData *ch, const ESkill skill_id, CharData *vict, bool /* need_log */) {

	if (MUD::Skills().IsInvalid(skill_id)) {
		return 0;
	}

	int base_percent = GetSkill(ch, skill_id);
	int total_percent{0};
	int victim_sav{0};			// савис жертвы,
	int victim_modi{0};			// другие модификаторы, влияющие на прохождение
	int bonus{0};				// бонус от дополнительных параметров.
	bool ignore_luck{false};	// Для скиллов, не учитывающих удачу

	if (base_percent <= 0) {
		return 0;
	}

	if (!ch->IsNpc() && !ch->affected.empty()) {
		for (const auto &aff: ch->affected) {
			if (aff->location == EApply::kPlague) {
				base_percent -= number(GetSkill(ch, skill_id) * 0.4, GetSkill(ch, skill_id) * 0.05);
			}
		}
	}

	base_percent += IntApp(GetRealInt(ch)).to_skilluse;

	switch (skill_id) {
		case ESkill::kBackstab: {
			victim_sav = CalcSaving(ch, vict, ESaving::kReflex, 0);
			bonus = dex_bonus(GetRealDex(ch)) * 2;
			if (IsAwakeOthers(ch)
				|| IsEquipInMetall(ch)) {
				bonus -= 50;
			}

			if (vict) {
				if (!sight::CanSee(vict, ch)) {
					bonus += 25;
				}

				if (vict->GetPosition() < EPosition::kFight) {
					bonus += (20 * (EPosition::kFight - vict->GetPosition()));
				} else if (AFF_FLAGGED(vict, EAffect::kAwarness)) {
					victim_modi -= 30;
				}
				victim_modi += SizeApp(GET_POS_SIZE(vict)).ac;
				victim_modi -= dex_bonus(GetRealDex(vict));
			}
			break;
		}

		case ESkill::kBash: {
			victim_sav = CalcSaving(ch, vict, ESaving::kReflex, 0);
			bonus = (GET_REAL_SIZE(ch) - 50)
				+ dex_bonus(GetRealDex(ch))
				+ (GET_EQ(ch, EEquipPos::kShield)
				   ? WeaponApp(std::clamp(GET_EQ(ch, EEquipPos::kShield)->get_weight(), 0, 50)).bashing
				   : 0);
			if (vict) {
				if (vict->GetPosition() < EPosition::kFight && vict->GetPosition() > EPosition::kSleep) {
					victim_modi -= 20;
				}
				if (vict->IsFlagged(EPrf::kAwake)) {
					victim_modi -= CalculateSkillAwakeModifier(ch, vict);
				}
			}
			break;
		}

		case ESkill::kHide: {
			bonus = dex_bonus(GetRealDex(ch)) - SizeApp(GET_POS_SIZE(ch)).ac;
			if (IsAwakeOthers(ch) || IsEquipInMetall(ch)) {
				bonus -= 50;
			}

			if (is_dark(ch->in_room)) {
				bonus += 25;
			}

			if (SECT(ch->in_room) == ESector::kInside) {
				bonus += 20;
			} else if (SECT(ch->in_room) == ESector::kCity) {
				bonus -= 15;
			} else if (SECT(ch->in_room) == ESector::kForest) {
				bonus += 20;
			} else if (SECT(ch->in_room) == ESector::kHills
				|| SECT(ch->in_room) == ESector::kMountain) {
				bonus += 10;
			}

			if (vict) {
				if (AWAKE(vict)) {
					victim_modi -= IntApp(GetRealInt(vict)).observation;
				}
			}
			break;
		}

		case ESkill::kKick: {
			victim_sav = CalcSaving(ch, vict, ESaving::kStability, 0);
			bonus = dex_bonus(GetRealDex(ch)) + dex_bonus(GetRealStr(ch));
			if (vict) {
				victim_modi += SizeApp(GET_POS_SIZE(vict)).interpolate;
				victim_modi -= GetRealCon(vict);
				if (vict->IsFlagged(EPrf::kAwake)) {
					victim_modi -= CalculateSkillAwakeModifier(ch, vict);
				}
			}
			break;
		}

		case ESkill::kPickLock: {
			bonus = dex_bonus(GetRealDex(ch));
			break;
		}

		case ESkill::kPunch: {
			victim_sav = CalcSaving(ch, vict, ESaving::kStability, 0);
			break;
		}

		case ESkill::kRescue: {
			bonus = dex_bonus(GetRealDex(ch));
			break;
		}

		case ESkill::kSneak: {
			bonus = dex_bonus(GetRealDex(ch));

			if (IsAwakeOthers(ch) || IsEquipInMetall(ch))
				bonus -= 50;

			if (SECT(ch->in_room) == ESector::kCity)
				bonus -= 10;
			if (is_dark(ch->in_room))
				bonus += 20;

			if (vict) {
				if (GetRealLevel(vict) > 35)
					bonus -= 50;
				if (!sight::CanSee(vict, ch))
					bonus += 25;
				if (AWAKE(vict)) {
					victim_modi -= IntApp(GetRealInt(vict)).observation;
				}
			}
			break;
		}

		case ESkill::kSteal: {
			bonus = dex_bonus(GetRealDex(ch));

			if (IsAwakeOthers(ch) || IsEquipInMetall(ch))
				bonus -= 50;
			if (is_dark(ch->in_room))
				bonus += 20;

			if (vict) {
				victim_sav = CalcSaving(ch, vict, ESaving::kReflex, 0);
				if (!sight::CanSee(vict, ch))
					bonus += 25;
				if (AWAKE(vict)) {
					victim_modi -= IntApp(GetRealInt(vict)).observation;
					if (AFF_FLAGGED(vict, EAffect::kAwarness))
						bonus -= 30;
				}
			}
			break;
		}

		case ESkill::kTrack: {
			ignore_luck = true;
			total_percent =
				base_percent + IntApp(GetRealInt(ch)).observation;

			if (SECT(ch->in_room) == ESector::kForest || SECT(ch->in_room) == ESector::kField) {
				total_percent += 10;
			}

			total_percent = GetComplexSkillMod(ch, ESkill::kUndefined, GAPPLY_SKILL_SUCCESS, total_percent);

			if (SECT(ch->in_room) == ESector::kWaterSwim
				|| SECT(ch->in_room) == ESector::kWaterNoswim
				|| SECT(ch->in_room) == ESector::kOnlyFlying
				|| SECT(ch->in_room) == ESector::kUnderwater
				|| SECT(ch->in_room) == ESector::kSecret
				|| ROOM_FLAGGED(ch->in_room, ERoomFlag::kNoTrack))
				total_percent = 0;

			if (vict) {
				victim_modi += GetRealCon(vict) / 2;
			}
			break;
		}

		case ESkill::kSense: {
			bonus = IntApp(GetRealInt(ch)).observation;
			break;
		}

		case ESkill::kMultiparry:
		case ESkill::kParry: {
			victim_sav = dex_bonus(GetRealDex(vict));
			bonus = dex_bonus(GetRealDex(ch));
			if (ch->battle_affects.get(kEafAwake)) {
				bonus += GetSkill(ch, ESkill::kAwake);
			}

			if (GET_EQ(ch, EEquipPos::kHold)
				&& GET_EQ(ch, EEquipPos::kHold)->get_type() == EObjType::kWeapon) {
				bonus +=
					WeaponApp(std::clamp(GET_EQ(ch, EEquipPos::kHold)->get_weight(), 0, 50)).parrying;
			}
			victim_modi = 100;
			break;
		}

		case ESkill::kShieldBlock: {
			int shield_mod =
				GET_EQ(ch, EEquipPos::kShield) ?
					std::min(10, std::max(0, GET_EQ(ch, EEquipPos::kShield)->get_weight() - 20)) : 0;
			int dex_mod = std::max(0, (GetRealDex(ch) - 20) / 3);
			bonus = dex_mod + shield_mod;
			break;
		}

		case ESkill::kIntercept: {
			victim_sav = dex_bonus(GetRealDex(vict));
			bonus = dex_bonus(GetRealDex(ch)) +
				SizeApp(GET_POS_SIZE(vict)).interpolate;

			if (vict) {
				victim_modi -= dex_bonus(GetRealDex(vict));
				victim_modi -= SizeApp(GET_POS_SIZE(vict)).interpolate;
			}
			break;
		}

		case ESkill::kProtect: {
			bonus = dex_bonus(GetRealDex(ch));
			float size_bonus = 50 * (GET_REAL_SIZE(ch) / GET_REAL_SIZE(vict));
			victim_modi = static_cast<int>(size_bonus);
			break;
		}

		case ESkill::kBows: {
			bonus = dex_bonus(GetRealDex(ch));
			break;
		}

		case ESkill::kTwohands: break;
		case ESkill::kLongBlades: break;
		case ESkill::kSpades: break;
		case ESkill::kShortBlades: break;
		case ESkill::kClubs: break;
		case ESkill::kPicks: break;
		case ESkill::kNonstandart: break;
		case ESkill::kAxes: break;
		case ESkill::kSideAttack: {
			victim_sav = CalcSaving(ch, vict, ESaving::kStability, 0);
			break;
		}

		case ESkill::kLooking:[[fallthrough]];
		case ESkill::kHearing: {
			bonus = IntApp(GetRealInt(ch)).observation;
			break;
		}

		case ESkill::kDisarm: {
			victim_sav = CalcSaving(ch, vict, ESaving::kReflex, 0);
			bonus = dex_bonus(GetRealDex(ch)) + dex_bonus(GetRealStr(ch));
			if (vict) {
				victim_modi -= dex_bonus(GetRealStr(ch));
				if (GET_EQ(vict, EEquipPos::kBoths))
					victim_modi -= 10;
				if (vict->IsFlagged(EPrf::kAwake))
					victim_modi -= CalculateSkillAwakeModifier(ch, vict);
			}
			break;
		}

		case ESkill::kAddshot: {
			if (IsEquipInMetall(ch))
				bonus -= 5;
			ignore_luck = true;
			break;
		}

		case ESkill::kNoParryHit: {
			bonus = dex_bonus(GetRealDex(ch));
			break;
		}

		case ESkill::kDisguise: {
			bonus = dex_bonus(GetRealDex(ch)) - SizeApp(GET_POS_SIZE(ch)).ac;

			if (IsAwakeOthers(ch))
				bonus -= 100;

			if (is_dark(ch->in_room))
				bonus += 15;

			if (SECT(ch->in_room) == ESector::kCity)
				bonus -= 15;
			else if (SECT(ch->in_room) == ESector::kForest)
				bonus += 10;
			else if (SECT(ch->in_room) == ESector::kHills
				|| SECT(ch->in_room) == ESector::kMountain)
				bonus += 5;
			if (IsEquipInMetall(ch))
				bonus -= 30;

			if (vict) {
				if (AWAKE(vict))
					victim_modi -= IntApp(GetRealInt(vict)).observation;
			}
			break;
		}

		case ESkill::kDodge: {
			bonus = -SizeApp(GET_POS_SIZE(ch)).ac +
				dex_bonus(GetRealDex(ch));

			if (IsEquipInMetall(ch))
				bonus -= 40;

			if (vict) {
				victim_modi -= dex_bonus(GetRealDex(vict));
			}
			break;
		}

		case ESkill::kChopoff: {
			victim_sav = CalcSaving(ch, vict, ESaving::kReflex, 0);
			bonus = dex_bonus(GetRealDex(ch)) + ((dex_bonus(GetRealDex(ch)) * 5) / 10)
				+ SizeApp(GET_POS_SIZE(ch)).ac; // тест х3 признан вредительским
			if (IsEquipInMetall(ch))
				bonus -= 10;
			if (vict) {
				if (!sight::CanSee(vict, ch))
					bonus += 10;
				if (vict->GetPosition() < EPosition::kSit)
					bonus -= 50;
				if (AWAKE(vict) || AFF_FLAGGED(vict, EAffect::kAwarness) || vict->IsFlagged(EMobFlag::kMobAwake))
					victim_modi -= 20;
				if (vict->IsFlagged(EPrf::kAwake))
					victim_modi -= CalculateSkillAwakeModifier(ch, vict);
			}
			break;
		}

		case ESkill::kHammer: {
			victim_sav = CalcSaving(ch, vict, ESaving::kStability, 0);
			bonus = (GET_REAL_SIZE(ch) - 50) + dex_bonus(GetRealStr(ch));

			if (vict->IsNpc())
				victim_modi -= (SizeApp(GET_POS_SIZE(vict)).shocking) / 2;
			else
				victim_modi -= SizeApp(GET_POS_SIZE(vict)).shocking;
			break;
		}

		case ESkill::kOverwhelm: {
			victim_sav = CalcSaving(ch, vict, ESaving::kStability, 0);
			bonus = dex_bonus(GetRealStr(ch));
			if (GET_EQ(ch, EEquipPos::kWield))
				bonus +=
					WeaponApp(GET_EQ(ch, EEquipPos::kWield)->get_weight()).shocking;
			else if (GET_EQ(ch, EEquipPos::kBoths))
				bonus +=
					WeaponApp(GET_EQ(ch, EEquipPos::kBoths)->get_weight()).shocking;

			if (vict) {
				victim_modi -= GetRealCon(vict);
			}
			break;
		}

		case ESkill::kLeadership: {
			bonus = ChaApp(GetRealCha(ch)).leadership;
			break;
		}

		case ESkill::kPunctual: {
			victim_sav = CalcSaving(ch, vict, ESaving::kCritical, 0);
			bonus = dex_bonus(GetRealInt(ch));
			if (GET_EQ(ch, EEquipPos::kWield))
				bonus += std::max(18, GET_EQ(ch, EEquipPos::kWield)->get_weight()) - 18
					+ std::max(25, GET_EQ(ch, EEquipPos::kWield)->get_weight()) - 25
					+ std::max(30, GET_EQ(ch, EEquipPos::kWield)->get_weight()) - 30;
			if (GET_EQ(ch, EEquipPos::kHold))
				bonus += std::max(18, GET_EQ(ch, EEquipPos::kHold)->get_weight()) - 18
					+ std::max(25, GET_EQ(ch, EEquipPos::kHold)->get_weight()) - 25
					+ std::max(30, GET_EQ(ch, EEquipPos::kHold)->get_weight()) - 30;
			if (GET_EQ(ch, EEquipPos::kBoths))
				bonus += std::max(25, GET_EQ(ch, EEquipPos::kBoths)->get_weight()) - 25
					+ std::max(30, GET_EQ(ch, EEquipPos::kBoths)->get_weight()) - 30;
			if (vict) {
				victim_modi -= IntApp(GetRealInt(vict)).observation;
			}
			break;
		}

		case ESkill::kAwake: {
			const size_t real_dex = static_cast<size_t>(GetRealDex(ch));
			if (real_dex < INT_APP_SIZE) {
				bonus = IntApp(static_cast<int>(real_dex)).observation;

				if (vict) {
					victim_modi -= IntApp(GetRealInt(vict)).observation;
				}
			} else {
				log("SYSERR: Global buffer overflow for ESkill::kAwake. Requested real_dex is %zd, but maximal allowed is %zd.",
					real_dex, INT_APP_SIZE);
			}
		}
			break;

		case ESkill::kIdentify: {
			bonus = IntApp(GetRealInt(ch)).observation;
			break;
		}

		case ESkill::kPry: {
			bonus = ChaApp(GetRealCha(ch)).illusive;
			if (vict) {
				if (!sight::CanSee(vict, ch))
					bonus += 50;
				else if (AWAKE(vict))
					victim_modi -= IntApp(GetRealInt(ch)).observation;
			}
			break;
		}

		case ESkill::kHangovering: {
			bonus = -GetRealCon(ch) / 2;
			break;
		}

		case ESkill::kCampfire: {
			if (get_room_sky(ch->in_room) == kSkyRaining)
				bonus -= 50;
			else if (get_room_sky(ch->in_room) != kSkyLightning)
				bonus -= number(10, 25);
			break;
		}

		case ESkill::kRiding: {
			bonus = ChaApp(GetRealCha(ch)).leadership;
			break;
		}

		case ESkill::kStrangle: {
			victim_sav = CalcSaving(ch, vict, ESaving::kReflex, 0);
			bonus = dex_bonus(GetRealDex(ch));
			if (AFF_FLAGGED(vict, EAffect::kHold)) {
				bonus += (base_percent + bonus) / 2;
			} else {
				if (!sight::CanSee(ch, vict))
					bonus += (base_percent + bonus) / 5;
				if (vict->IsFlagged(EPrf::kAwake))
					victim_modi -= CalculateSkillAwakeModifier(ch, vict);
			}
			break;
		}

		case ESkill::kStun: {
			victim_sav = CalcSaving(ch, vict, ESaving::kStability, 0);
			if (!vict->IsNpc())
				victim_sav *= 2;
			else
				victim_sav -= GetRealLevel(vict);

			bonus = dex_bonus(GetRealStr(ch));
			if (GET_EQ(ch, EEquipPos::kWield))
				bonus += WeaponApp(GET_EQ(ch, EEquipPos::kWield)->get_weight()).shocking;
			else if (GET_EQ(ch, EEquipPos::kBoths))
				bonus += WeaponApp(GET_EQ(ch, EEquipPos::kBoths)->get_weight()).shocking;

			if (vict->IsFlagged(EPrf::kAwake))
				victim_modi -= CalculateSkillAwakeModifier(ch, vict);
			break;
		}
		default: break;
	}

	auto percent = base_percent + bonus + victim_sav + victim_modi/2;
	if (skill_id == ESkill::kHammer 
		|| skill_id == ESkill::kBash
		|| skill_id == ESkill::kOverwhelm)
		total_percent = std::clamp(percent, 0, 200);
	else
		total_percent = std::clamp(percent, 0, MUD::Skill(skill_id).cap);
//	total_percent = std::clamp(percent, 0, MUD::Skill(skill_id).cap);

	std::string LuckTempStr = "Удача игнор";
	if (!ignore_luck) {
		switch (MakeLuckTest(ch, vict)) {
			case ELuckTestResult::kLuckTestSuccess: 
				LuckTempStr = "Удача прошла";
				break;
			case ELuckTestResult::kLuckTestFail: 
				LuckTempStr = "Удача фэйл";
				total_percent = 0;
				bonus = 0;
				break;
			case ELuckTestResult::kLuckTestCriticalSuccess: 
				total_percent = MUD::Skill(skill_id).cap;
				LuckTempStr = "Удача крит";
				break;
		}
	}
//	if (number(1, 2) == 1) {
//		total_percent = MUD::Skill(skill_id).cap;
//	}

	if (ch->IsFlagged(EPrf::kAwake) && (skill_id == ESkill::kBash)) {
		total_percent /= 2;
	}

	if (GET_GOD_FLAG(ch, EGf::kGodsLike) || (vict && GET_GOD_FLAG(vict, EGf::kGodscurse))) {
		total_percent = MUD::Skill(skill_id).cap;
	} else if (GET_GOD_FLAG(ch, EGf::kGodscurse)) {
		total_percent = 0;
	}
	if (GET_GOD_FLAG(ch, EGf::kSkillTester) && skill_id != ESkill::kUndefined) {
		log("SKILLTEST:;%s;Target %s (%d);skill;%s;base_percent;%d;bonus;%d;victim_save;%d;victim_modi;%d;total_percent;%d;удача;%s",
			GET_NAME(ch),
			vict ? GET_NAME(vict) : "NULL",
			vict ? GET_MOB_VNUM(vict) : -1,
			MUD::Skill(skill_id).GetName(),
			base_percent,
			bonus,
			victim_sav,
			victim_modi / 2,
			total_percent,
			LuckTempStr.c_str());
	}
	SendToTC(ch, false, true, true,
			"&CTarget: %s, skill: %s, base_percent: %d, bonus: %d, victim_save: %d, victim_modi: %d, total_percent: %d, удача: %s&n\r\n",
			vict ? GET_NAME(vict) : "NULL",
				   MUD::Skill(skill_id).GetName(),
			base_percent,
			bonus,
			victim_sav,
			victim_modi / 2,
			total_percent,
			LuckTempStr.c_str());
	if (vict && !vict->IsNpc()) {
			SendToTC(vict, false, true, true,
					"&CKiller: %s, skill: %s, base_percent: %d, bonus: %d, victim_save: %d, victim_modi: %d, total_percent: %d, удача: %s&n\r\n",
					ch ? GET_NAME(ch) : "NULL",
						   MUD::Skill(skill_id).GetName(),
					base_percent,
					bonus,
					victim_sav,
					victim_modi / 2,
					total_percent,
					LuckTempStr.c_str());
	}
	return (total_percent);
}

void RemoveAllSkills(CharData *ch) {
	for (auto i = ESkill::kFirst; i <= ESkill::kLast; ++i) {
		if (MUD::Skills().IsValid(i)) {
			SetSkill(ch, i, 0);
		}
	}
}

void SetObligatorySkills(CharData *ch) {
	if (ch->IsNpc()) {
		return;
	}
	for (const auto &skill : MUD::Skills()) {
		if (!skill.IsAvailable() || !skill.IsFlagged(ESkillFlag::kObligatory)) {
			continue;
		}
		if (MUD::Class(ch->GetClass()).skills[skill.GetId()].IsAvailable()
			&& GetTrainedSkill(ch, skill.GetId()) <= 0) {
			SetSkill(ch, skill.GetId(), kObligatorySkillStartLevel);
		}
	}
}

void CheckObligatorySkillsInClasses() {
	for (const auto &skill : MUD::Skills()) {
		if (!skill.IsAvailable() || !skill.IsFlagged(ESkillFlag::kObligatory)) {
			continue;
		}
		for (const auto &char_class : MUD::Classes()) {
			if (char_class.IsAvailable() && !char_class.skills[skill.GetId()].IsAvailable()) {
				err_log("Обязательное умение %s не указано у класса %s, у его персонажей оно не сохранится.",
						NAME_BY_ITEM<ESkill>(skill.GetId()).c_str(),
						NAME_BY_ITEM<ECharClass>(char_class.GetId()).c_str());
			}
		}
	}
}

bool IsSkillTrainableInRoom(const SkillInfo &skill, const RoomData *room) {
	if (!room || room->get_flag(ERoomFlag::kArena)) {
		return false;
	}
	if (room->get_flag(ERoomFlag::kPeaceful) && !skill.IsFlagged(ESkillFlag::kTrainInPeaceful)) {
		return false;
	}
	if ((room->get_flag(ERoomFlag::kHouse) || room->get_flag(ERoomFlag::kHouseEntry))
		&& !skill.IsFlagged(ESkillFlag::kTrainInHouse)) {
		return false;
	}
	return true;
}

void ImproveSkill(CharData *ch, const ESkill skill, int success, CharData *victim) {
	const int trained_skill = GetTrainedSkill(ch, skill);

	if (trained_skill <= 0 || trained_skill >= CalcSkillMinCap(ch, skill)) {
		return;
	}

	if (ch->IsNpc() || ch->agrobd) {
		return;
	}

	if ((skill == ESkill::kSteal) && (!victim || !victim->IsNpc())) {
		return;
	}

	if (victim &&
		(victim->IsFlagged(EMobFlag::kNoSkillTrain)
			|| victim->IsFlagged(EMobFlag::kMounting)
			|| !experience::OkGainExp(ch, victim)
			|| (victim->get_master() && !victim->get_master()->IsNpc()))) {
		return;
	}

	if (!IsSkillTrainableInRoom(MUD::Skill(skill), ch->in_room == kNowhere ? nullptr : world[ch->in_room])) {
		return;
	}

	// Если чар нуб, то до 50% скиллы качаются гораздо быстрее
	int INT_PLAYER = (GetTrainedSkill(ch, skill) < 51
		&& (AFF_FLAGGED(ch, EAffect::kNoobRegen))) ? 50 : GetRealInt(ch);

	long div = IntApp(INT_PLAYER).improve;
	if ((ch)->GetClass() >= ECharClass::kFirst && (ch)->GetClass() <= ECharClass::kLast) {
		div += MUD::Class((ch)->GetClass()).skills[skill].GetImprove()/100;
	}

	int prob = success ? 20000 : 15000;
	if (Bonus::is_bonus_active(Bonus::EBonusType::BONUS_LEARNING))
		prob /= Bonus::get_mult_bonus();
	prob /= std::max(1L, div);
	prob -= 5 * wis_bonus(GetRealWis(ch), WIS_MAX_SKILLS);
	prob += number(1, trained_skill * 5);
	int skill_is = number(1, std::max(1, prob));
	SendToTC(ch, true, true, true,"ImprooveSkill: prob=%d, div=%ld, skill_is=%d, success=%d", prob, div, skill_is, success);
	if ((victim && skill_is <= GetRealInt(ch) * GetRealLevel(victim) / GetRealLevel(ch))
		|| (!victim && skill_is <= GetRealInt(ch))) {
		if (MUD::Skill(skill).IsFlagged(ESkillFlag::kHidden)) {
			// issue #2689: о росте скрытого умения игроку не сообщаем.
		} else if (success) {
			SendMsgToChar(fmt::format("&CВы повысили уровень умения \"{}\".&n\r\n",
									  MUD::Skill(skill).GetName()), ch);
		} else {
			SendMsgToChar(fmt::format("&CПоняв свои ошибки, вы повысили уровень умения \"{}\".&n\r\n",
									  MUD::Skill(skill).GetName()), ch);
		}
		SetSkill(ch, skill, (trained_skill + number(1, 2)));
		if (!privilege::IsImmortal(ch)) {
			SetSkill(ch, skill, (std::min(CalcSkillRemortCap(ch), GetSkillBonus(ch, skill))));
		}
		// Пометку ставим только живому экземпляру. Освежевание качается с ТРУПА, а труп помнит
		// лишь внум покойника, поэтому целью туда приходит ПРОТОТИП моба (skinning.cpp). Пометка
		// на прототипе переходила на всех будущих мобов этого вида: умение качалось с вида один
		// раз за перезагрузку, и репоп не помогал. Экземпляр отличаем по uid -- у прототипа он
		// нулевой, живому его выдаёт ReadMobile.
		if (victim && victim->IsNpc() && victim->get_uid() > 0) {
			victim->SetFlag(EMobFlag::kNoSkillTrain);
		}
	}
}

void TrainSkill(CharData *ch, const ESkill skill, bool success, CharData *vict) {
	if (!ch->IsNpc()) {
		// issue.self-train: применение на себя -- это та же "цели-моба нет", что и пустая цель, но
		// раньше оно отсекалось правилом "цель-игрок не качает" (писавшимся против накрутки об
		// напарника) и не качало вовсе. Теперь решает конфиг умения: с kSelfTrain самокаст идёт
		// по той же ветке, что и применение без цели.
		const bool self_cast = (vict == ch) && MUD::Skill(skill).IsFlagged(ESkillFlag::kSelfTrain);
		if (skill != ESkill::kSideAttack
			&& GetSkillBonus(ch, skill) > 0
			&& (!vict
				|| self_cast
				|| (vict->IsNpc()
					&& !vict->IsFlagged(EMobFlag::kProtect)
					&& !vict->IsFlagged(EMobFlag::kNoSkillTrain)
					&& !AFF_FLAGGED(vict, EAffect::kCharmed)
					&& !mount::IsHorse(vict)))) {
			// Проверки ImproveSkill про цель (OkGainExp, хозяин-игрок, флаги моба) о самом себе
			// говорить нечего, да и прок у них тот же: int * level / level. Отдаём пустую цель.
			ImproveSkill(ch, skill, success, self_cast ? nullptr : vict);
		}
	} else if (!IsCharmice(ch)) {
		if (GetSkill(ch, skill) > 0
			&& GetRealInt(ch) <= number(0, 1000 - 20 * GetRealWis(ch))
			&& GetSkill(ch, skill) < MUD::Skill(skill).difficulty) {
			SetSkill(ch, skill, GetSkillBonus(ch, skill) + 1);
		}
	}
}

/**
* Расчет влияния осторожки у victim против умений killer.
* В данный момент учитывается случай 'игрок против игрока', где осторожка считается как скилл/2
*/
int CalculateSkillAwakeModifier(CharData *killer, CharData *victim) {
	int result = 0;
	if (!killer || !victim) {
		log("SYSERROR: zero character in CalculateSkillAwakeModifier.");
	} else if (killer->IsNpc() || victim->IsNpc()) {
		result = GetSkill(victim, ESkill::kAwake);
	} else {
		result = GetSkill(victim, ESkill::kAwake) / 2;
	}
	return result;
}

//Определим мин уровень для изучения скилла из книги
//req_lvl - требуемый уровень из книги
int GetSkillMinLevel(CharData *ch, ESkill skill, int req_lvl) {
	int min_lvl = std::max(req_lvl, MUD::Class(ch->GetClass()).skills[skill].GetMinLevel())
		- std::max(0, remort::GetRealRemort(ch) / MUD::Class(ch->GetClass()).GetSkillLvlDecrement());
	return std::max(1, min_lvl);
};

/*
 * функция определяет, может ли персонаж илучить скилл
 * \TODO нужно перенести в класс "инфа о классе персонажа" (как и требования по классу, собственно)
 */
int GetSkillMinLevel(CharData *ch, ESkill skill) {
	int min_lvl = MUD::Class(ch->GetClass()).skills[skill].GetMinLevel() -
		std::max(0, remort::GetRealRemort(ch)/ MUD::Class(ch->GetClass()).GetSkillLvlDecrement());
	return std::max(1, min_lvl);
};

bool CanGetSkill(CharData *ch, ESkill skill, int req_lvl) {
	if (remort::GetRealRemort(ch) < MUD::Class(ch->GetClass()).skills[skill].GetMinRemort() ||
		MUD::Class(ch->GetClass()).skills[skill].IsUnavailable()) {
		return false;
	}
	if (GetRealLevel(ch) < GetSkillMinLevel(ch, skill, req_lvl)) {
		return false;
	}
	return true;
}

bool CanGetSkill(CharData *ch, ESkill skill) {
	if (MUD::Class(ch->GetClass()).skills.IsUnavailable(skill)) {
		return false;
	}

	if (remort::GetRealRemort(ch) < MUD::Class(ch->GetClass()).skills[skill].GetMinRemort()) {
		return false;
	}

	if (GetRealLevel(ch) < GetSkillMinLevel(ch, skill)) {
		return false;
	}

	return true;
}

int CalcSkillRemortCap(const CharData *ch) {
	return skill_cap::RemortCap(remort::GetRealRemort(ch));
}

namespace {

// Старая система перевоплощений (+1 ко всем параметрам за перевоплощение): требование по мудрости
// base + step * (перевоплощения / period) из skills.xml, <legacy_requirement>; с поставляемыми
// значениями на 10 морте 19, на 20 -- 28 и так далее, на 100 морте 100. Выше предела мудрости класса
// требование не растет: мудрость выше него не поднимается.
int LegacyWisdomRequirement(const CharData *ch) {
	const auto &cfg = skill_cap::Cfg();
	return std::min(cfg.legacy_base + remort::GetRealRemort(ch) / cfg.legacy_period * cfg.legacy_step,
		MUD::Class(ch->GetClass()).GetBaseStatCap(EBaseStat::kWis));
}

} // namespace

// Числа формулы -- в skills.xml, <skill_cap> (skill_cap.h).
int CalcSkillWisdomCap(const CharData *ch) {
	const auto &cfg = skill_cap::Cfg();
	// #4339: сколько мудрости нужно на этом перевоплощении, решает система перевоплощений. При
	// пропорциональном росте (points_buy) это мудрость, которая была бы у персонажа, создай его с
	// наибольшей мудростью класса; старая формула подразумевает +1 за перевоплощение и при
	// пропорциональном росте насчитывала огромную недостачу.
	const int requirement = remort::IsPointsBuy()
		? remort::ExpectedBaseStat(ch, EBaseStat::kWis)
		: LegacyWisdomRequirement(ch);
	const int remort_cap = CalcSkillRemortCap(ch);
	// кап равномерно увеличивается с каждым левелом
	const int level_cap = remort_cap * GetRealLevel(ch) / cfg.full_level;
	float cap = level_cap;
	const int diff = requirement - GetRealWis(ch);

	if (diff > 0) {
		// недостача мудрости: каждая единица снимает penalty_percent процентов капа, но до порога
		// новичка умения качаются без штрафа
		cap -= cap * (diff * cfg.penalty_percent) / 100;
		cap = std::max(cap, std::min(static_cast<float>(level_cap),
			static_cast<float>(abilities::kNoviceSkillThreshold)));
	} else {
		// лишняя мудрость: каждая единица добавляет min(bonus_max_percent, bonus_percent_per_level *
		// левел) процентов капа, не выше предела bonus_limit
		const double wisdom_mod = std::min(cfg.bonus_max_percent, cfg.bonus_percent_per_level * GetRealLevel(ch));
		cap += cap * (wisdom_mod * -diff) / 100;
		const int limit = (cfg.bonus_limit == skill_cap::EBonusLimit::kLevelCap) ? level_cap : remort_cap;
		cap = std::min(limit, static_cast<int>(cap));
	}
	// большая недостача мудрости не уводит кап в минус
	return std::max(0, static_cast<int>(cap));
}

int CalcSkillHardCap(const CharData *ch, const ESkill skill) {
	return std::min(CalcSkillRemortCap(ch), MUD::Skill(skill).cap);
}

int CalcSkillMinCap(const CharData *ch, const ESkill skill) {
	return std::min(CalcSkillWisdomCap(ch), MUD::Skill(skill).cap);
}

// Число в скобках в списке умений: до чего это умение можно дотянуть сейчас. Выученное растет
// до предела по мудре плюс вещевая прибавка, но не выше предела самого умения; невыученное
// дальше вещевой прибавки не идет; врожденное стоит на своем значении, то есть на пределе по
// перевоплощениям. Без этого витязь видел бы у школы "(0)" при умении 80.
int CalcSkillDisplayLimit(const CharData *ch, const ESkill skill) {
	const int limit = (GetTrainedSkill(ch, skill) == 0)
			? GetEquippedSkill(ch, skill)
			: std::min(CalcSkillMinCap(ch, skill) + GetEquippedSkill(ch, skill), MUD::Skill(skill).cap);
	return std::max(limit, GetInbornSkillBase(ch, skill));
}

int CalcNoviceSkillBonus(CharData *ch, ESkill skill_id, unsigned skill_divisor) {
	if (skill_divisor <= 0) {
		return 0;
	}
	auto low_skill = std::min(GetSkill(ch, skill_id), abilities::kNoviceSkillThreshold);
	return low_skill/skill_divisor;
}

// As CalcNoviceSkillBonus, but from an explicit skill VALUE (a potion's stored MAKER skill) rather
// than a caster's GetSkill. issue.potion-hotfix: a potion buff scales off its maker, not the drinker.
int CalcNoviceSkillBonusForValue(int skill, unsigned skill_divisor) {
	if (skill_divisor <= 0) {
		return 0;
	}
	auto low_skill = std::min(skill, abilities::kNoviceSkillThreshold);
	return low_skill/skill_divisor;
}

// issue.duration-scale: full-skill duration bonus (no 75 cap); CalcDuration bounds it with
// <duration min/max>. Separate from CalcNoviceSkillBonus, which still caps the extra-hits bonus at 75.
int CalcDurationSkillBonus(CharData *ch, ESkill skill_id, unsigned skill_divisor) {
	if (skill_divisor == 0) {
		return 0;
	}
	return GetSkill(ch, skill_id)/skill_divisor;
}

int CalcDurationSkillBonusForValue(int skill, unsigned skill_divisor) {
	if (skill_divisor == 0) {
		return 0;
	}
	return skill/skill_divisor;
}

const ESkill &operator++(ESkill &s) {
	s = static_cast<ESkill>(to_underlying(s) + 1);
	return s;
}

std::ostream& operator<<(std::ostream & os, ESkill &s){
	os << to_underlying(s) << " (" << NAME_BY_ITEM<ESkill>(s) << ")";
	return os;
};

bool IsWeaponSkill(ESkill skill) {
	switch (skill) {
		case ESkill::kClubs:
		case ESkill::kAxes:
		case ESkill::kLongBlades:
		case ESkill::kShortBlades:
		case ESkill::kNonstandart:
		case ESkill::kTwohands:
		case ESkill::kPicks:
		case ESkill::kSpades:
		case ESkill::kBows: return true;
		default: return false;
	}
}

// issue.inborn-magic: врожденный базовый уровень умения, заданный способностью. Витязю школы
// магии классом не положены, а сила, длительность, число целей и шанс удачного колдовства его
// заклинаний считаются именно от умения школы (spells.xml, base_skill), и на нулевом умении
// все эти прибавки обращаются в ноль: у массового молчания это всегда min целей и min
// длительности. Способность "ратный дар" задает школам базовый уровень -- пол, ниже которого
// умение не считается, даже если персонаж его не учил и учить не может. У персонажа при этом
// ничего не выставляется и не хранится: в файл игрока строка умения не попадает, сбросом
// способностей не слетает.
//
// Режем тем же пределом по перевоплощениям, что и выученное умение (CalcSkillHardCap), а не
// пределом самого умения. Значение в feats.xml -- это потолок дара, а не выдаваемый уровень:
// школа у витязя всегда выучена до его собственного предела, как если бы он учил ее наравне
// со всеми. Иначе плоские 200 отдают новичку всю кривую высоких ремортов сразу: сила
// заклинания считается как (min(умение,75)*low + max(0,умение-75)*hi)/100, а у его
// заклинаний low=1 при hi=7, то есть каждое очко выше 75 стоит семи ниже. На 200 коэффициент
// выходит 9.5 против 1.45 у заклинателя того же первого реморта -- в шесть с лишним раз, и
// крутизна выше 75, которой вознаграждают реморты, обращается в ничто. Длительность это все
// равно не трогает: она режется на 75 (min(умение, kNoviceSkillThreshold)).
// Костыль осознанный -- правильно было бы выдать витязю школы как обычные умения класса.
int GetInbornSkillBase(const CharData *ch, ESkill skill_id) {
	// Дешевая отсечка: бит способности есть только у того класса, которому ее выдали врожденной.
	if (!ch->HaveFeat(EFeat::kInbornMagic) || !CanUseFeat(ch, EFeat::kInbornMagic)) {
		return 0;
	}
	return std::clamp(MUD::Feat(EFeat::kInbornMagic).effects.GetSkillBase(skill_id),
					  0, CalcSkillHardCap(ch, skill_id));
}

int GetSkillBonus(const CharData *ch, ESkill skill_id) {
	if (ROOM_FLAGGED(ch->in_room, ERoomFlag::kDominationArena)) {
		// Арена равняет всех: врожденное умение тут такое же, как выученное у остальных.
		if (MUD::Class(ch->GetClass()).skills[skill_id].IsAvailable()
			|| GetInbornSkillBase(ch, skill_id) > 0) {
			return 100;
		}
	}
	if (privilege::CheckSkills(ch)) {
		return std::max(GetInbornSkillBase(ch, skill_id),
						std::clamp(GetTrainedSkill(ch, skill_id), 0, MUD::Skill(skill_id).cap));
	}
	return 0;
}

// Skill with all bonuses/penalties (equipment, talents, poison).
int GetSkill(const CharData *ch, ESkill skill_id) {
	int skill = GetSkillBonus(ch, skill_id);
	if (skill > 0) {
		skill += ch->GetAddSkill(skill_id) + GetEquippedSkill(ch, skill_id);
	}
	if (AFF_FLAGGED(ch, EAffect::kSkillReduce)) {
		skill -= skill * GET_SKILL_REDUCE(ch) / 100;
	}
	if (ROOM_FLAGGED(ch->in_room, ERoomFlag::kDominationArena)) {
		return std::clamp(skill, 0, CalcSkillRemortCap(ch));
	}
	return skill;
}

// Skill with talents but without equipment.
int GetSkillWithoutEquip(const CharData *ch, ESkill skill_id) {
	auto skill = GetTrainedSkill(ch, skill_id);
	if (skill) {
		skill += ch->GetAddSkill(skill_id);
	}
	return skill;
}

// Equipment bonus to a skill, counted only if the character already knows it.
int GetEquippedSkill(const CharData *ch, ESkill skill_id) {
	int skill = 0;
	bool is_native = ch->IsNpc() || MUD::Class(ch->GetClass()).skills[skill_id].IsValid();
	for (const auto item : ch->equipment) {
		if (item && is_native) {
			skill += item->get_skill(skill_id);
		}
	}
	if (is_native) {
		skill += ch->obj_bonus().get_skill(skill_id);
	}
	if (GetSkillBonus(ch, skill_id) > 0) {
		skill += ch->get_skill_bonus();
	}
	return skill;
}

// Trained level without any bonuses.
int GetTrainedSkill(const CharData *ch, ESkill skill_num) {
	if (privilege::CheckSkills(ch)) {
		return std::clamp(ch->Skills().GetLevel(skill_num), 0, MUD::Skill(skill_num).cap);
	}
	return 0;
}

// A zero skill is not stored; zeroing an existing one removes the record.
void SetSkill(CharData *ch, ESkill skill_id, int percent) {
	if (MUD::Skills().IsInvalid(skill_id)) {
		return;
	}
	ch->Skills().SetLevel(skill_id, percent);
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
