/**
 \authors Created by Sventovit
 \date 13.01.2022.
 \brief Константы для персонажей, комнат и предметов и коддля их парсинга.
 \details Код для парсинга названимй констант из конфигурационных файлов.
*/

#include "entities_constants.h"
#include "utils/utils.h"

#include <algorithm>
#include <map>
#include <sstream>

std::unordered_map<int, std::string> SECTOR_TYPE_BY_VALUE = {
	{ESector::kInside, "inside"},
	{ESector::kCity, "city"},
	{ESector::kField, "field"},
	{ESector::kForest, "forest"},
	{ESector::kHills, "hills"},
	{ESector::kMountain, "mountain"},
	{ESector::kWaterSwim, "swim water"},
	{ESector::kWaterNoswim, "no swim water"},
	{ESector::kOnlyFlying, "flying"},
	{ESector::kUnderwater, "underwater"},
	{ESector::kSecret, "secret"},
	{ESector::kStoneroad, "stone road"},
	{ESector::kRoad, "road"},
	{ESector::kWildroad, "wild road"},
	{ESector::kFieldSnow, "snow field"},
	{ESector::kFieldRain, "rain field"},
	{ESector::kForestSnow, "snow forest"},
	{ESector::kForestRain, "rain forest"},
	{ESector::kHillsSnow, "snow hills"},
	{ESector::kHillsRain, "rain hills"},
	{ESector::kMountainSnow, "snow mountain"},
	{ESector::kThinIce, "thin ice"},
	{ESector::kNormalIce, "normal ice"},
	{ESector::kThickIce, "thick ice"}
};

typedef std::map<EGender, std::string> EGender_name_by_value_t;
typedef std::map<const std::string, EGender> EGender_value_by_name_t;
EGender_name_by_value_t EGender_name_by_value;
EGender_value_by_name_t EGender_value_by_name;

void init_EGender_ITEM_NAMES() {
	EGender_name_by_value.clear();
	EGender_value_by_name.clear();

	EGender_name_by_value[EGender::kNeutral] = "kNeutral";
	EGender_name_by_value[EGender::kMale] = "kMale";
	EGender_name_by_value[EGender::kFemale] = "kFemale";
	EGender_name_by_value[EGender::kPoly] = "kPoly";

	for (const auto &i : EGender_name_by_value) {
		EGender_value_by_name[i.second] = i.first;
	}
}

template<>
EGender ITEM_BY_NAME(const std::string &name) {
	if (EGender_name_by_value.empty()) {
		init_EGender_ITEM_NAMES();
	}
	return EGender_value_by_name.at(name);
}

template<>
const std::string &NAME_BY_ITEM(const EGender item) {
	if (EGender_name_by_value.empty()) {
		init_EGender_ITEM_NAMES();
	}
	return EGender_name_by_value.at(item);
}

typedef std::map<EWearFlag, std::string> EWearFlag_name_by_value_t;
typedef std::map<const std::string, EWearFlag> EWearFlag_value_by_name_t;
EWearFlag_name_by_value_t EWearFlag_name_by_value;
EWearFlag_value_by_name_t EWearFlag_value_by_name;

void init_EWearFlag_ITEM_NAMES() {
	EWearFlag_name_by_value.clear();
	EWearFlag_value_by_name.clear();

	EWearFlag_name_by_value[EWearFlag::kTake] = "kTake";
	EWearFlag_name_by_value[EWearFlag::kFinger] = "kFinger";
	EWearFlag_name_by_value[EWearFlag::kNeck] = "kNeck";
	EWearFlag_name_by_value[EWearFlag::kBody] = "kBody";
	EWearFlag_name_by_value[EWearFlag::kHead] = "kHead";
	EWearFlag_name_by_value[EWearFlag::kLegs] = "kLegs";
	EWearFlag_name_by_value[EWearFlag::kFeet] = "kFeet";
	EWearFlag_name_by_value[EWearFlag::kHands] = "kHands";
	EWearFlag_name_by_value[EWearFlag::kArms] = "kArms";
	EWearFlag_name_by_value[EWearFlag::kShield] = "kShield";
	EWearFlag_name_by_value[EWearFlag::kShoulders] = "kShoulders";
	EWearFlag_name_by_value[EWearFlag::kWaist] = "kWaist";
	EWearFlag_name_by_value[EWearFlag::kWrist] = "kWrist";
	EWearFlag_name_by_value[EWearFlag::kWield] = "kWield";
	EWearFlag_name_by_value[EWearFlag::kHold] = "kHold";
	EWearFlag_name_by_value[EWearFlag::kBoth] = "kBoth";
	EWearFlag_name_by_value[EWearFlag::kQuiver] = "kQuiver";

	for (const auto &i : EWearFlag_name_by_value) {
		EWearFlag_value_by_name[i.second] = i.first;
	}
}

template<>
const std::string &NAME_BY_ITEM<EWearFlag>(const EWearFlag item) {
	if (EWearFlag_name_by_value.empty()) {
		init_EWearFlag_ITEM_NAMES();
	}
	return EWearFlag_name_by_value.at(item);
}

template<>
EWearFlag ITEM_BY_NAME<EWearFlag>(const std::string &name) {
	if (EWearFlag_name_by_value.empty()) {
		init_EWearFlag_ITEM_NAMES();
	}
	return EWearFlag_value_by_name.at(name);
}

typedef std::map<EObjFlag, std::string> EObjFlag_name_by_value_t;
typedef std::map<const std::string, EObjFlag> EObjFlag_value_by_name_t;
EObjFlag_name_by_value_t EObjFlag_name_by_value;
EObjFlag_value_by_name_t EObjFlag_value_by_name;

void init_EObjFlag_ITEM_NAMES() {
	EObjFlag_name_by_value.clear();
	EObjFlag_value_by_name.clear();

	EObjFlag_name_by_value[EObjFlag::kGlow] = "kGlow";
	EObjFlag_name_by_value[EObjFlag::kHum] = "kHum";
	EObjFlag_name_by_value[EObjFlag::kNorent] = "kNorent";
	EObjFlag_name_by_value[EObjFlag::kNodonate] = "kNodonate";
	EObjFlag_name_by_value[EObjFlag::kNoinvis] = "kNoinvis";
	EObjFlag_name_by_value[EObjFlag::kInvisible] = "kInvisible";
	EObjFlag_name_by_value[EObjFlag::kMagic] = "kMagic";
	EObjFlag_name_by_value[EObjFlag::kNodrop] = "kNodrop";
	EObjFlag_name_by_value[EObjFlag::kBless] = "kBless";
	EObjFlag_name_by_value[EObjFlag::kNosell] = "kNosell";
	EObjFlag_name_by_value[EObjFlag::kDecay] = "kDecay";
	EObjFlag_name_by_value[EObjFlag::kZonedecay] = "kZonedecay";
	EObjFlag_name_by_value[EObjFlag::kNodisarm] = "kNodisarm";
	EObjFlag_name_by_value[EObjFlag::kNodecay] = "kNodecay";
	EObjFlag_name_by_value[EObjFlag::kPoisoned] = "kPoisoned";
	EObjFlag_name_by_value[EObjFlag::kSharpen] = "kSharpen";
	EObjFlag_name_by_value[EObjFlag::kArmored] = "kArmored";
	EObjFlag_name_by_value[EObjFlag::kAppearsDay] = "kAppearsDay";
	EObjFlag_name_by_value[EObjFlag::kAppearsNight] = "kAppearsNight";
	EObjFlag_name_by_value[EObjFlag::kAppearsFullmoon] = "kAppearsFullmoon";
	EObjFlag_name_by_value[EObjFlag::kAppearsWinter] = "kAppearsWinter";
	EObjFlag_name_by_value[EObjFlag::kAppearsSpring] = "kAppearsSpring";
	EObjFlag_name_by_value[EObjFlag::kAppearsSummer] = "kAppearsSummer";
	EObjFlag_name_by_value[EObjFlag::kAppearsAutumn] = "kAppearsAutumn";
	EObjFlag_name_by_value[EObjFlag::kSwimming] = "kSwimming";
	EObjFlag_name_by_value[EObjFlag::kFlying] = "kFlying";
	EObjFlag_name_by_value[EObjFlag::kThrowing] = "kThrowing";
	EObjFlag_name_by_value[EObjFlag::kTicktimer] = "kTicktimer";
	EObjFlag_name_by_value[EObjFlag::kFire] = "kFire";
	EObjFlag_name_by_value[EObjFlag::kRepopDecay] = "kRepopDecay";
	EObjFlag_name_by_value[EObjFlag::kNolocate] = "kNolocate";
	EObjFlag_name_by_value[EObjFlag::kTimedLvl] = "kTimedLvl";
	EObjFlag_name_by_value[EObjFlag::kNoalter] = "kNoalter";
	EObjFlag_name_by_value[EObjFlag::kHasOneSlot] = "kHasOneSlot";
	EObjFlag_name_by_value[EObjFlag::kHasTwoSlots] = "kHasTwoSlots";
	EObjFlag_name_by_value[EObjFlag::kHasThreeSlots] = "kHasThreeSlots";
	EObjFlag_name_by_value[EObjFlag::kSetItem] = "kSetItem";
	EObjFlag_name_by_value[EObjFlag::kNofail] = "kNofail";
	EObjFlag_name_by_value[EObjFlag::kNamed] = "kNamed";
	EObjFlag_name_by_value[EObjFlag::kBloody] = "kBloody";
	EObjFlag_name_by_value[EObjFlag::kQuestItem] = "kQuestItem";
	EObjFlag_name_by_value[EObjFlag::k2inlaid] = "k2inlaid";
	EObjFlag_name_by_value[EObjFlag::k3inlaid] = "k3inlaid";
	EObjFlag_name_by_value[EObjFlag::kNopour] = "kNopour";
	EObjFlag_name_by_value[EObjFlag::kUnique] = "kUnique";
	EObjFlag_name_by_value[EObjFlag::kTransformed] = "kTransformed";
	EObjFlag_name_by_value[EObjFlag::kNoRentTimer] = "kNoRentTimer";
	EObjFlag_name_by_value[EObjFlag::kLimitedTimer] = "kLimitedTimer";
	EObjFlag_name_by_value[EObjFlag::kBindOnPurchase] = "kBindOnPurchase";
	EObjFlag_name_by_value[EObjFlag::kNotOneInClanChest] = "kNotOneInClanChest";

	for (const auto &i : EObjFlag_name_by_value) {
		EObjFlag_value_by_name[i.second] = i.first;
	}
}

template<>
const std::string &NAME_BY_ITEM(const EObjFlag item) {
	if (EObjFlag_name_by_value.empty()) {
		init_EObjFlag_ITEM_NAMES();
	}
	return EObjFlag_name_by_value.at(item);
}

template<>
EObjFlag ITEM_BY_NAME(const std::string &name) {
	if (EObjFlag_name_by_value.empty()) {
		init_EObjFlag_ITEM_NAMES();
	}
	return EObjFlag_value_by_name.at(name);
}

typedef std::map<ENoFlag, std::string> ENoFlag_name_by_value_t;
typedef std::map<const std::string, ENoFlag> ENoFlag_value_by_name_t;
ENoFlag_name_by_value_t ENoFlag_name_by_value;
ENoFlag_value_by_name_t ENoFlag_value_by_name;
void init_ENoFlag_ITEM_NAMES() {
	ENoFlag_value_by_name.clear();
	ENoFlag_name_by_value.clear();

	ENoFlag_name_by_value[ENoFlag::kMono] = "kMono";
	ENoFlag_name_by_value[ENoFlag::kPoly] = "kPoly";
	ENoFlag_name_by_value[ENoFlag::kNeutral] = "kNeutral";
	ENoFlag_name_by_value[ENoFlag::kMage] = "kMage";
	ENoFlag_name_by_value[ENoFlag::kSorcerer] = "kSorcerer";
	ENoFlag_name_by_value[ENoFlag::kThief] = "kThief";
	ENoFlag_name_by_value[ENoFlag::kWarrior] = "kWarrior";
	ENoFlag_name_by_value[ENoFlag::kAssasine] = "kAssasine";
	ENoFlag_name_by_value[ENoFlag::kGuard] = "kGuard";
	ENoFlag_name_by_value[ENoFlag::kPaladine] = "kPaladine";
	ENoFlag_name_by_value[ENoFlag::kRanger] = "kRanger";
	ENoFlag_name_by_value[ENoFlag::kVigilant] = "kVigilant";
	ENoFlag_name_by_value[ENoFlag::kMerchant] = "kMerchant";
	ENoFlag_name_by_value[ENoFlag::kMagus] = "kMagus";
	ENoFlag_name_by_value[ENoFlag::kConjurer] = "kConjurer";
	ENoFlag_name_by_value[ENoFlag::kCharmer] = "kCharmer";
	ENoFlag_name_by_value[ENoFlag::kWizard] = "kWizard";
	ENoFlag_name_by_value[ENoFlag::kNecromancer] = "kNecromancer";
	ENoFlag_name_by_value[ENoFlag::kFighter] = "kFighter";
	ENoFlag_name_by_value[ENoFlag::kKiller] = "kKiller";
	ENoFlag_name_by_value[ENoFlag::kColored] = "kColored";
	ENoFlag_name_by_value[ENoFlag::kBattle] = "kBattle";
	ENoFlag_name_by_value[ENoFlag::kMale] = "kMale";
	ENoFlag_name_by_value[ENoFlag::kFemale] = "kFemale";
	ENoFlag_name_by_value[ENoFlag::kCharmice] = "kCharmice";

	for (const auto &i : ENoFlag_name_by_value) {
		ENoFlag_value_by_name[i.second] = i.first;
	}
}

template<>
const std::string &NAME_BY_ITEM<ENoFlag>(const ENoFlag item) {
	if (ENoFlag_name_by_value.empty()) {
		init_ENoFlag_ITEM_NAMES();
	}
	return ENoFlag_name_by_value.at(item);
}

template<>
ENoFlag ITEM_BY_NAME<ENoFlag>(const std::string &name) {
	if (ENoFlag_name_by_value.empty()) {
		init_ENoFlag_ITEM_NAMES();
	}
	return ENoFlag_value_by_name.at(name);
}

typedef std::map<EAntiFlag, std::string> EAntiFlag_name_by_value_t;
typedef std::map<const std::string, EAntiFlag> EAntiFlag_value_by_name_t;
EAntiFlag_name_by_value_t EAntiFlag_name_by_value;
EAntiFlag_value_by_name_t EAntiFlag_value_by_name;
void init_EAntiFlag_ITEM_NAMES() {
	EAntiFlag_value_by_name.clear();
	EAntiFlag_name_by_value.clear();

	EAntiFlag_name_by_value[EAntiFlag::kMono] = "kMono";
	EAntiFlag_name_by_value[EAntiFlag::kPoly] = "kPoly";
	EAntiFlag_name_by_value[EAntiFlag::kNeutral] = "kNeutral";
	EAntiFlag_name_by_value[EAntiFlag::kMage] = "kMage";
	EAntiFlag_name_by_value[EAntiFlag::kSorcerer] = "kSorcerer";
	EAntiFlag_name_by_value[EAntiFlag::kThief] = "kThief";
	EAntiFlag_name_by_value[EAntiFlag::kWarrior] = "kWarrior";
	EAntiFlag_name_by_value[EAntiFlag::kAssasine] = "kAssasine";
	EAntiFlag_name_by_value[EAntiFlag::kGuard] = "kGuard";
	EAntiFlag_name_by_value[EAntiFlag::kPaladine] = "kPaladine";
	EAntiFlag_name_by_value[EAntiFlag::kRanger] = "kRanger";
	EAntiFlag_name_by_value[EAntiFlag::kVigilant] = "kVigilant";
	EAntiFlag_name_by_value[EAntiFlag::kMerchant] = "kMerchant";
	EAntiFlag_name_by_value[EAntiFlag::kMagus] = "kMagus";
	EAntiFlag_name_by_value[EAntiFlag::kConjurer] = "kConjurer";
	EAntiFlag_name_by_value[EAntiFlag::kCharmer] = "kCharmer";
	EAntiFlag_name_by_value[EAntiFlag::kWizard] = "kWizard";
	EAntiFlag_name_by_value[EAntiFlag::kNecromancer] = "kNecromancer";
	EAntiFlag_name_by_value[EAntiFlag::kFighter] = "kFighter";
	EAntiFlag_name_by_value[EAntiFlag::kKiller] = "kKiller";
	EAntiFlag_name_by_value[EAntiFlag::kColored] = "kColored";
	EAntiFlag_name_by_value[EAntiFlag::kBattle] = "kBattle";
	EAntiFlag_name_by_value[EAntiFlag::kMale] = "kMale";
	EAntiFlag_name_by_value[EAntiFlag::kFemale] = "kFemale";
	EAntiFlag_name_by_value[EAntiFlag::kCharmice] = "kCharmice";
	EAntiFlag_name_by_value[EAntiFlag::kNoPkClan] = "kNoPkClan";

	for (const auto &i : EAntiFlag_name_by_value) {
		EAntiFlag_value_by_name[i.second] = i.first;
	}
}

template<>
const std::string &NAME_BY_ITEM<EAntiFlag>(const EAntiFlag item) {
	if (EAntiFlag_name_by_value.empty()) {
		init_EAntiFlag_ITEM_NAMES();
	}
	return EAntiFlag_name_by_value.at(item);
}

template<>
EAntiFlag ITEM_BY_NAME(const std::string &name) {
	if (EAntiFlag_name_by_value.empty()) {
		init_EAntiFlag_ITEM_NAMES();
	}
	return EAntiFlag_value_by_name.at(name);
}

typedef std::map<EPosition, std::string> EPosition_name_by_value_t;
typedef std::map<const std::string, EPosition> EPosition_value_by_name_t;
EPosition_name_by_value_t EPosition_name_by_value;
EPosition_value_by_name_t EPosition_value_by_name;

void init_EPosition_ITEM_NAMES() {
	EPosition_name_by_value.clear();
	EPosition_value_by_name.clear();

	EPosition_name_by_value[EPosition::kUndefined] = "kUndefined";
	EPosition_name_by_value[EPosition::kDead] = "kDead";
	EPosition_name_by_value[EPosition::kPerish] = "kPerish";
	EPosition_name_by_value[EPosition::kIncap] = "kIncap";
	EPosition_name_by_value[EPosition::kStun] = "kStun";
	EPosition_name_by_value[EPosition::kSleep] = "kSleep";
	EPosition_name_by_value[EPosition::kRest] = "kRest";
	EPosition_name_by_value[EPosition::kSit] = "kSit";
	EPosition_name_by_value[EPosition::kFight] = "kFight";
	EPosition_name_by_value[EPosition::kStand] = "kStand";
	EPosition_name_by_value[EPosition::kLast] = "kLast";

	for (const auto &i : EPosition_name_by_value) {
		EPosition_value_by_name[i.second] = i.first;
	}
}

int operator-(EPosition p1,  EPosition p2) {
	return (static_cast<int>(p1) - static_cast<int>(p2));
}

EPosition operator--(const EPosition &p) {
	auto pp = (p == EPosition::kDead) ? EPosition::kDead : static_cast<EPosition>(static_cast<int>(p)-1);
	return pp;
}

template<>
const std::string &NAME_BY_ITEM<EPosition>(const EPosition item) {
	if (EPosition_name_by_value.empty()) {
		init_EPosition_ITEM_NAMES();
	}
	return EPosition_name_by_value.at(item);
}

template<>
const std::map<EPosition, std::string> &NAMES_OF<EPosition>() {
	if (EPosition_name_by_value.empty()) {
		init_EPosition_ITEM_NAMES();
	}
	return EPosition_name_by_value;
}

template<>
EPosition ITEM_BY_NAME<EPosition>(const std::string &name) {
	if (EPosition_name_by_value.empty()) {
		init_EPosition_ITEM_NAMES();
	}
	return EPosition_value_by_name.at(name);
}

typedef std::map<EBaseStat, std::string> EBaseStat_name_by_value_t;
typedef std::map<const std::string, EBaseStat> EBaseStat_value_by_name_t;
EBaseStat_name_by_value_t EBaseStat_name_by_value;
EBaseStat_value_by_name_t EBaseStat_value_by_name;

void init_EBaseStat_ITEM_NAMES() {
	EBaseStat_name_by_value.clear();
	EBaseStat_value_by_name.clear();

	EBaseStat_name_by_value[EBaseStat::kStr] = "kStr";
	EBaseStat_name_by_value[EBaseStat::kDex] = "kDex";
	EBaseStat_name_by_value[EBaseStat::kCon] = "kCon";
	EBaseStat_name_by_value[EBaseStat::kWis] = "kWis";
	EBaseStat_name_by_value[EBaseStat::kInt] = "kInt";
	EBaseStat_name_by_value[EBaseStat::kCha] = "kCha";

	for (const auto &i : EBaseStat_name_by_value) {
		EBaseStat_value_by_name[i.second] = i.first;
	}
}

EBaseStat& operator++(EBaseStat &s) {
	s =  static_cast<EBaseStat>(to_underlying(s) + 1);
	return s;
}

template<>
const std::string &NAME_BY_ITEM<EBaseStat>(const EBaseStat item) {
	if (EBaseStat_name_by_value.empty()) {
		init_EBaseStat_ITEM_NAMES();
	}
	return EBaseStat_name_by_value.at(item);
}

template<>
const std::map<EBaseStat, std::string> &NAMES_OF<EBaseStat>() {
	if (EBaseStat_name_by_value.empty()) {
		init_EBaseStat_ITEM_NAMES();
	}
	return EBaseStat_name_by_value;
}

template<>
EBaseStat ITEM_BY_NAME<EBaseStat>(const std::string &name) {
	if (EBaseStat_name_by_value.empty()) {
		init_EBaseStat_ITEM_NAMES();
	}
	return EBaseStat_value_by_name.at(name);
}


typedef std::map<EObjType, std::string> EObjectType_name_by_value_t;
typedef std::map<const std::string, EObjType> EObjectType_value_by_name_t;
EObjectType_name_by_value_t EObjectType_name_by_value;
EObjectType_value_by_name_t EObjectType_value_by_name;
void init_EObjectType_ITEM_NAMES() {
	EObjectType_value_by_name.clear();
	EObjectType_name_by_value.clear();

	EObjectType_name_by_value[EObjType::kLightSource] = "kLight";
	EObjectType_name_by_value[EObjType::kScroll] = "kScroll";
	EObjectType_name_by_value[EObjType::kWand] = "kWand";
	EObjectType_name_by_value[EObjType::kStaff] = "kStaff";
	EObjectType_name_by_value[EObjType::kWeapon] = "kWeapon";
	EObjectType_name_by_value[EObjType::kElementWeapon] = "kElementWeapon";
	EObjectType_name_by_value[EObjType::kMissile] = "kMissile";
	EObjectType_name_by_value[EObjType::kTreasure] = "kTreasure";
	EObjectType_name_by_value[EObjType::kArmor] = "kArmor";
	EObjectType_name_by_value[EObjType::kPotion] = "kPorion";
	EObjectType_name_by_value[EObjType::kWorm] = "kWorm";
	EObjectType_name_by_value[EObjType::kOther] = "kOther";
	EObjectType_name_by_value[EObjType::kTrash] = "kTrash";
	EObjectType_name_by_value[EObjType::kTrap] = "kTrap";
	EObjectType_name_by_value[EObjType::kContainer] = "kContainer";
	EObjectType_name_by_value[EObjType::kNote] = "kNote";
	EObjectType_name_by_value[EObjType::kLiquidContainer] = "kLiquidContainer";
	EObjectType_name_by_value[EObjType::kKey] = "kKey";
	EObjectType_name_by_value[EObjType::kFood] = "kFood";
	EObjectType_name_by_value[EObjType::kMoney] = "kMoney";
	EObjectType_name_by_value[EObjType::kPen] = "kPen";
	EObjectType_name_by_value[EObjType::kBoat] = "kBoat";
	EObjectType_name_by_value[EObjType::kFountain] = "kFounrain";
	EObjectType_name_by_value[EObjType::kBook] = "kBook";
	EObjectType_name_by_value[EObjType::kMagicIngredient] = "kMagicIngredient";
	EObjectType_name_by_value[EObjType::kMagicComponent] = "kMagicComponent";
	EObjectType_name_by_value[EObjType::kCraftMaterial] = "kCraftMaterial";
	EObjectType_name_by_value[EObjType::kBandage] = "kBandage";
	EObjectType_name_by_value[EObjType::kLightArmor] = "kLightArmor";
	EObjectType_name_by_value[EObjType::kMediumArmor] = "kMediumArmor";
	EObjectType_name_by_value[EObjType::kHeavyArmor] = "kHeavyArmor";
	EObjectType_name_by_value[EObjType::kEnchant] = "kEnchant";
	EObjectType_name_by_value[EObjType::kMagicMaterial] = "kMagicMaterial";
	EObjectType_name_by_value[EObjType::kMagicArrow] = "kMagicArrow";
	EObjectType_name_by_value[EObjType::kMagicContaner] = "kMagicContaner";
	EObjectType_name_by_value[EObjType::kCraftMaterial2] = "kCraftMaterial2";

	for (const auto &i : EObjectType_name_by_value) {
		EObjectType_value_by_name[i.second] = i.first;
	}
}

template<>
const std::string &NAME_BY_ITEM<EObjType>(const EObjType item) {
	if (EObjectType_name_by_value.empty()) {
		init_EObjectType_ITEM_NAMES();
	}
	return EObjectType_name_by_value.at(item);
}

template<>
EObjType ITEM_BY_NAME(const std::string &name) {
	if (EObjectType_name_by_value.empty()) {
		init_EObjectType_ITEM_NAMES();
	}
	return EObjectType_value_by_name.at(name);
}

typedef std::map<EObjMaterial, std::string> EObjMaterial_name_by_value_t;
typedef std::map<const std::string, EObjMaterial> EObjMaterial_value_by_name_t;
EObjMaterial_name_by_value_t EObjMaterial_name_by_value;
EObjMaterial_value_by_name_t EObjMaterial_value_by_name;
void init_EObjMaterial_ITEM_NAMES() {
	EObjMaterial_value_by_name.clear();
	EObjMaterial_name_by_value.clear();

	EObjMaterial_name_by_value[EObjMaterial::kMaterialUndefined] = "kMaterialUndefined";
	EObjMaterial_name_by_value[EObjMaterial::kBulat] = "kBulat";
	EObjMaterial_name_by_value[EObjMaterial::kBronze] = "kBronze";
	EObjMaterial_name_by_value[EObjMaterial::kIron] = "kIron";
	EObjMaterial_name_by_value[EObjMaterial::kSteel] = "kSteel";
	EObjMaterial_name_by_value[EObjMaterial::kForgedSteel] = "kForgedSteel";
	EObjMaterial_name_by_value[EObjMaterial::kPreciousMetel] = "kPreciousMetel";
	EObjMaterial_name_by_value[EObjMaterial::kCrystal] = "kCrystal";
	EObjMaterial_name_by_value[EObjMaterial::kWood] = "kWood";
	EObjMaterial_name_by_value[EObjMaterial::kHardWood] = "kSolidWood";
	EObjMaterial_name_by_value[EObjMaterial::kCeramic] = "kCeramic";
	EObjMaterial_name_by_value[EObjMaterial::kGlass] = "kGlass";
	EObjMaterial_name_by_value[EObjMaterial::kStone] = "kStone";
	EObjMaterial_name_by_value[EObjMaterial::kBone] = "kBone";
	EObjMaterial_name_by_value[EObjMaterial::kCloth] = "kCloth";
	EObjMaterial_name_by_value[EObjMaterial::kSkin] = "kSkin";
	EObjMaterial_name_by_value[EObjMaterial::kOrganic] = "kOrganic";
	EObjMaterial_name_by_value[EObjMaterial::kPaper] = "kPaper";
	EObjMaterial_name_by_value[EObjMaterial::kDiamond] = "kDiamond";

	for (const auto &i : EObjMaterial_name_by_value) {
		EObjMaterial_value_by_name[i.second] = i.first;
	}
}

template<>
const std::string &NAME_BY_ITEM<EObjMaterial>(const EObjMaterial item) {
	if (EObjMaterial_name_by_value.empty()) {
		init_EObjMaterial_ITEM_NAMES();
	}
	return EObjMaterial_name_by_value.at(item);
}

template<>
EObjMaterial ITEM_BY_NAME(const std::string &name) {
	if (EObjMaterial_name_by_value.empty()) {
		init_EObjMaterial_ITEM_NAMES();
	}
	return EObjMaterial_value_by_name.at(name);
}

EDirection& operator++(EDirection &d) {
	d =  static_cast<EDirection>(to_underlying(d) + 1);
	return d;
}

// issue.npc-races: EMobFlag / ENpcFlag name tables (mob_flags / npc_flags parsing + Vedun).
typedef std::map<EMobFlag, std::string> EMobFlag_name_by_value_t;
typedef std::map<const std::string, EMobFlag> EMobFlag_value_by_name_t;
EMobFlag_name_by_value_t EMobFlag_name_by_value;
EMobFlag_value_by_name_t EMobFlag_value_by_name;

void init_EMobFlag_ITEM_NAMES() {
	EMobFlag_name_by_value.clear();
	EMobFlag_value_by_name.clear();

	EMobFlag_name_by_value[EMobFlag::kSpec] = "kSpec";
	EMobFlag_name_by_value[EMobFlag::kSentinel] = "kSentinel";
	EMobFlag_name_by_value[EMobFlag::kScavenger] = "kScavenger";
	EMobFlag_name_by_value[EMobFlag::kNpc] = "kNpc";
	EMobFlag_name_by_value[EMobFlag::kAware] = "kAware";
	EMobFlag_name_by_value[EMobFlag::kAgressive] = "kAgressive";
	EMobFlag_name_by_value[EMobFlag::kStayZone] = "kStayZone";
	EMobFlag_name_by_value[EMobFlag::kWimpy] = "kWimpy";
	EMobFlag_name_by_value[EMobFlag::kAgressiveDay] = "kAgressiveDay";
	EMobFlag_name_by_value[EMobFlag::kAggressiveNight] = "kAggressiveNight";
	EMobFlag_name_by_value[EMobFlag::kAgressiveFullmoon] = "kAgressiveFullmoon";
	EMobFlag_name_by_value[EMobFlag::kMemory] = "kMemory";
	EMobFlag_name_by_value[EMobFlag::kHelper] = "kHelper";
	EMobFlag_name_by_value[EMobFlag::kNoCharm] = "kNoCharm";
	EMobFlag_name_by_value[EMobFlag::kNoSummon] = "kNoSummon";
	EMobFlag_name_by_value[EMobFlag::kNoSleep] = "kNoSleep";
	EMobFlag_name_by_value[EMobFlag::kNoBash] = "kNoBash";
	EMobFlag_name_by_value[EMobFlag::kNoBlind] = "kNoBlind";
	EMobFlag_name_by_value[EMobFlag::kMounting] = "kMounting";
	EMobFlag_name_by_value[EMobFlag::kNoHold] = "kNoHold";
	EMobFlag_name_by_value[EMobFlag::kNoSilence] = "kNoSilence";
	EMobFlag_name_by_value[EMobFlag::kAgressiveMono] = "kAgressiveMono";
	EMobFlag_name_by_value[EMobFlag::kAgressivePoly] = "kAgressivePoly";
	EMobFlag_name_by_value[EMobFlag::kNoFear] = "kNoFear";
	EMobFlag_name_by_value[EMobFlag::kNoGroup] = "kNoGroup";
	EMobFlag_name_by_value[EMobFlag::kCorpse] = "kCorpse";
	EMobFlag_name_by_value[EMobFlag::kLooter] = "kLooter";
	EMobFlag_name_by_value[EMobFlag::kProtect] = "kProtect";
	EMobFlag_name_by_value[EMobFlag::kMobDeleted] = "kMobDeleted";
	EMobFlag_name_by_value[EMobFlag::kMobFreed] = "kMobFreed";
	EMobFlag_name_by_value[EMobFlag::kSwimming] = "kSwimming";
	EMobFlag_name_by_value[EMobFlag::kFlying] = "kFlying";
	EMobFlag_name_by_value[EMobFlag::kOnlySwimming] = "kOnlySwimming";
	EMobFlag_name_by_value[EMobFlag::kAgressiveWinter] = "kAgressiveWinter";
	EMobFlag_name_by_value[EMobFlag::kAgressiveSpring] = "kAgressiveSpring";
	EMobFlag_name_by_value[EMobFlag::kAgressiveSummer] = "kAgressiveSummer";
	EMobFlag_name_by_value[EMobFlag::kAgressiveAutumn] = "kAgressiveAutumn";
	EMobFlag_name_by_value[EMobFlag::kAppearsDay] = "kAppearsDay";
	EMobFlag_name_by_value[EMobFlag::kAppearsNight] = "kAppearsNight";
	EMobFlag_name_by_value[EMobFlag::kAppearsFullmoon] = "kAppearsFullmoon";
	EMobFlag_name_by_value[EMobFlag::kAppearsWinter] = "kAppearsWinter";
	EMobFlag_name_by_value[EMobFlag::kAppearsSpring] = "kAppearsSpring";
	EMobFlag_name_by_value[EMobFlag::kAppearsSummer] = "kAppearsSummer";
	EMobFlag_name_by_value[EMobFlag::kAppearsAutumn] = "kAppearsAutumn";
	EMobFlag_name_by_value[EMobFlag::kNoFight] = "kNoFight";
	EMobFlag_name_by_value[EMobFlag::kDecreaseAttack] = "kDecreaseAttack";
	EMobFlag_name_by_value[EMobFlag::kHorde] = "kHorde";
	EMobFlag_name_by_value[EMobFlag::kClone] = "kClone";
	EMobFlag_name_by_value[EMobFlag::kNotKillPunctual] = "kNotKillPunctual";
	EMobFlag_name_by_value[EMobFlag::kNoUndercut] = "kNoUndercut";
	EMobFlag_name_by_value[EMobFlag::kTutelar] = "kTutelar";
	EMobFlag_name_by_value[EMobFlag::kCityGuardian] = "kCityGuardian";
	EMobFlag_name_by_value[EMobFlag::kIgnoreForbidden] = "kIgnoreForbidden";
	EMobFlag_name_by_value[EMobFlag::kNoBattleExp] = "kNoBattleExp";
	EMobFlag_name_by_value[EMobFlag::kNoHammer] = "kNoHammer";
	EMobFlag_name_by_value[EMobFlag::kMentalShadow] = "kMentalShadow";
	EMobFlag_name_by_value[EMobFlag::kCompanion] = "kCompanion";
	EMobFlag_name_by_value[EMobFlag::kSummoned] = "kSummoned";
	EMobFlag_name_by_value[EMobFlag::kUndead] = "kUndead";
	EMobFlag_name_by_value[EMobFlag::kFireBreath] = "kFireBreath";
	EMobFlag_name_by_value[EMobFlag::kGasBreath] = "kGasBreath";
	EMobFlag_name_by_value[EMobFlag::kFrostBreath] = "kFrostBreath";
	EMobFlag_name_by_value[EMobFlag::kAcidBreath] = "kAcidBreath";
	EMobFlag_name_by_value[EMobFlag::kLightingBreath] = "kLightingBreath";
	EMobFlag_name_by_value[EMobFlag::kNoSkillTrain] = "kNoSkillTrain";
	EMobFlag_name_by_value[EMobFlag::kNoRest] = "kNoRest";
	EMobFlag_name_by_value[EMobFlag::kAreaAttack] = "kAreaAttack";
	EMobFlag_name_by_value[EMobFlag::kNoOverwhelm] = "kNoOverwhelm";
	EMobFlag_name_by_value[EMobFlag::kNoHelp] = "kNoHelp";
	EMobFlag_name_by_value[EMobFlag::kOpensDoor] = "kOpensDoor";
	EMobFlag_name_by_value[EMobFlag::kIgnoresNoMob] = "kIgnoresNoMob";
	EMobFlag_name_by_value[EMobFlag::kIgnoresPeaceRoom] = "kIgnoresPeaceRoom";
	EMobFlag_name_by_value[EMobFlag::kNoResurrection] = "kNoResurrection";
	EMobFlag_name_by_value[EMobFlag::kMobAwake] = "kMobAwake";
	EMobFlag_name_by_value[EMobFlag::kIgnoresFormation] = "kIgnoresFormation";

	for (const auto &i : EMobFlag_name_by_value) {
		EMobFlag_value_by_name[i.second] = i.first;
	}
}

template<>
const std::string &NAME_BY_ITEM<EMobFlag>(const EMobFlag item) {
	if (EMobFlag_name_by_value.empty()) {
		init_EMobFlag_ITEM_NAMES();
	}
	return EMobFlag_name_by_value.at(item);
}

template<>
const std::map<EMobFlag, std::string> &NAMES_OF<EMobFlag>() {
	if (EMobFlag_name_by_value.empty()) {
		init_EMobFlag_ITEM_NAMES();
	}
	return EMobFlag_name_by_value;
}

template<>
EMobFlag ITEM_BY_NAME<EMobFlag>(const std::string &name) {
	if (EMobFlag_name_by_value.empty()) {
		init_EMobFlag_ITEM_NAMES();
	}
	return EMobFlag_value_by_name.at(name);
}

typedef std::map<ERoomFlag, std::string> ERoomFlag_name_by_value_t;
typedef std::map<const std::string, ERoomFlag> ERoomFlag_value_by_name_t;
ERoomFlag_name_by_value_t ERoomFlag_name_by_value;
ERoomFlag_value_by_name_t ERoomFlag_value_by_name;

void init_ERoomFlag_ITEM_NAMES() {
	ERoomFlag_name_by_value.clear();
	ERoomFlag_value_by_name.clear();

	ERoomFlag_name_by_value[ERoomFlag::kDarked] = "kDarked";
	ERoomFlag_name_by_value[ERoomFlag::kDeathTrap] = "kDeathTrap";
	ERoomFlag_name_by_value[ERoomFlag::kNoEntryMob] = "kNoEntryMob";
	ERoomFlag_name_by_value[ERoomFlag::kIndoors] = "kIndoors";
	ERoomFlag_name_by_value[ERoomFlag::kPeaceful] = "kPeaceful";
	ERoomFlag_name_by_value[ERoomFlag::kSoundproof] = "kSoundproof";
	ERoomFlag_name_by_value[ERoomFlag::kNoTrack] = "kNoTrack";
	ERoomFlag_name_by_value[ERoomFlag::kNoMagic] = "kNoMagic";
	ERoomFlag_name_by_value[ERoomFlag::kTunnel] = "kTunnel";
	ERoomFlag_name_by_value[ERoomFlag::kNoTeleportIn] = "kNoTeleportIn";
	ERoomFlag_name_by_value[ERoomFlag::kGodsRoom] = "kGodsRoom";
	ERoomFlag_name_by_value[ERoomFlag::kHouse] = "kHouse";
	ERoomFlag_name_by_value[ERoomFlag::kHouseCrash] = "kHouseCrash";
	ERoomFlag_name_by_value[ERoomFlag::kHouseEntry] = "kHouseEntry";
	ERoomFlag_name_by_value[ERoomFlag::kBfsMark] = "kBfsMark";
	ERoomFlag_name_by_value[ERoomFlag::kForMages] = "kForMages";
	ERoomFlag_name_by_value[ERoomFlag::kForSorcerers] = "kForSorcerers";
	ERoomFlag_name_by_value[ERoomFlag::kForThieves] = "kForThieves";
	ERoomFlag_name_by_value[ERoomFlag::kForWarriors] = "kForWarriors";
	ERoomFlag_name_by_value[ERoomFlag::kForAssasines] = "kForAssasines";
	ERoomFlag_name_by_value[ERoomFlag::kForGuards] = "kForGuards";
	ERoomFlag_name_by_value[ERoomFlag::kForPaladines] = "kForPaladines";
	ERoomFlag_name_by_value[ERoomFlag::kForRangers] = "kForRangers";
	ERoomFlag_name_by_value[ERoomFlag::kForPoly] = "kForPoly";
	ERoomFlag_name_by_value[ERoomFlag::kForMono] = "kForMono";
	ERoomFlag_name_by_value[ERoomFlag::kForge] = "kForge";
	ERoomFlag_name_by_value[ERoomFlag::kForMerchants] = "kForMerchants";
	ERoomFlag_name_by_value[ERoomFlag::kForMaguses] = "kForMaguses";
	ERoomFlag_name_by_value[ERoomFlag::kArena] = "kArena";
	ERoomFlag_name_by_value[ERoomFlag::kNoSummonOut] = "kNoSummonOut";
	ERoomFlag_name_by_value[ERoomFlag::kNoTeleportOut] = "kNoTeleportOut";
	ERoomFlag_name_by_value[ERoomFlag::kNohorse] = "kNohorse";
	ERoomFlag_name_by_value[ERoomFlag::kNoWeather] = "kNoWeather";
	ERoomFlag_name_by_value[ERoomFlag::kSlowDeathTrap] = "kSlowDeathTrap";
	ERoomFlag_name_by_value[ERoomFlag::kIceTrap] = "kIceTrap";
	ERoomFlag_name_by_value[ERoomFlag::kNoRelocateIn] = "kNoRelocateIn";
	ERoomFlag_name_by_value[ERoomFlag::kTribune] = "kTribune";
	ERoomFlag_name_by_value[ERoomFlag::kArenaSend] = "kArenaSend";
	ERoomFlag_name_by_value[ERoomFlag::kNoBattle] = "kNoBattle";
	ERoomFlag_name_by_value[ERoomFlag::kAlwaysLit] = "kAlwaysLit";
	ERoomFlag_name_by_value[ERoomFlag::kNoMapper] = "kNoMapper";
	ERoomFlag_name_by_value[ERoomFlag::kNoItem] = "kNoItem";
	ERoomFlag_name_by_value[ERoomFlag::kDominationArena] = "kDominationArena";

	for (const auto &i : ERoomFlag_name_by_value) {
		ERoomFlag_value_by_name[i.second] = i.first;
	}
}

template<>
const std::string &NAME_BY_ITEM<ERoomFlag>(const ERoomFlag item) {
	if (ERoomFlag_name_by_value.empty()) {
		init_ERoomFlag_ITEM_NAMES();
	}
	return ERoomFlag_name_by_value.at(item);
}

template<>
ERoomFlag ITEM_BY_NAME<ERoomFlag>(const std::string &name) {
	if (ERoomFlag_name_by_value.empty()) {
		init_ERoomFlag_ITEM_NAMES();
	}
	return ERoomFlag_value_by_name.at(name);
}

typedef std::map<ENpcFlag, std::string> ENpcFlag_name_by_value_t;
typedef std::map<const std::string, ENpcFlag> ENpcFlag_value_by_name_t;
ENpcFlag_name_by_value_t ENpcFlag_name_by_value;
ENpcFlag_value_by_name_t ENpcFlag_value_by_name;

void init_ENpcFlag_ITEM_NAMES() {
	ENpcFlag_name_by_value.clear();
	ENpcFlag_value_by_name.clear();

	ENpcFlag_name_by_value[ENpcFlag::kBlockNorth] = "kBlockNorth";
	ENpcFlag_name_by_value[ENpcFlag::kBlockEast] = "kBlockEast";
	ENpcFlag_name_by_value[ENpcFlag::kBlockSouth] = "kBlockSouth";
	ENpcFlag_name_by_value[ENpcFlag::kBlockWest] = "kBlockWest";
	ENpcFlag_name_by_value[ENpcFlag::kBlockUp] = "kBlockUp";
	ENpcFlag_name_by_value[ENpcFlag::kBlockDown] = "kBlockDown";
	ENpcFlag_name_by_value[ENpcFlag::kToxic] = "kToxic";
	ENpcFlag_name_by_value[ENpcFlag::kInvis] = "kInvis";
	ENpcFlag_name_by_value[ENpcFlag::kSneaking] = "kSneaking";
	ENpcFlag_name_by_value[ENpcFlag::kDisguising] = "kDisguising";
	ENpcFlag_name_by_value[ENpcFlag::kMoveFly] = "kMoveFly";
	ENpcFlag_name_by_value[ENpcFlag::kMoveCreep] = "kMoveCreep";
	ENpcFlag_name_by_value[ENpcFlag::kMoveJump] = "kMoveJump";
	ENpcFlag_name_by_value[ENpcFlag::kMoveSwim] = "kMoveSwim";
	ENpcFlag_name_by_value[ENpcFlag::kMoveRun] = "kMoveRun";
	ENpcFlag_name_by_value[ENpcFlag::kAirCreature] = "kAirCreature";
	ENpcFlag_name_by_value[ENpcFlag::kWaterCreature] = "kWaterCreature";
	ENpcFlag_name_by_value[ENpcFlag::kEarthCreature] = "kEarthCreature";
	ENpcFlag_name_by_value[ENpcFlag::kFireCreature] = "kFireCreature";
	ENpcFlag_name_by_value[ENpcFlag::kHelped] = "kHelped";
	ENpcFlag_name_by_value[ENpcFlag::kFreeDrop] = "kFreeDrop";
	ENpcFlag_name_by_value[ENpcFlag::kNoIngrDrop] = "kNoIngrDrop";
	ENpcFlag_name_by_value[ENpcFlag::kNoMercList] = "kNoMercList";
	ENpcFlag_name_by_value[ENpcFlag::kStealing] = "kStealing";
	ENpcFlag_name_by_value[ENpcFlag::kWielding] = "kWielding";
	ENpcFlag_name_by_value[ENpcFlag::kArmoring] = "kArmoring";
	ENpcFlag_name_by_value[ENpcFlag::kUsingLight] = "kUsingLight";
	ENpcFlag_name_by_value[ENpcFlag::kNoTakeItems] = "kNoTakeItems";
	ENpcFlag_name_by_value[ENpcFlag::kIgnoreRareKill] = "kIgnoreRareKill";
	ENpcFlag_name_by_value[ENpcFlag::kUsingMagicItems] = "kUsingMagicItems";

	for (const auto &i : ENpcFlag_name_by_value) {
		ENpcFlag_value_by_name[i.second] = i.first;
	}
}

template<>
const std::string &NAME_BY_ITEM<ENpcFlag>(const ENpcFlag item) {
	if (ENpcFlag_name_by_value.empty()) {
		init_ENpcFlag_ITEM_NAMES();
	}
	return ENpcFlag_name_by_value.at(item);
}

template<>
const std::map<ENpcFlag, std::string> &NAMES_OF<ENpcFlag>() {
	if (ENpcFlag_name_by_value.empty()) {
		init_ENpcFlag_ITEM_NAMES();
	}
	return ENpcFlag_name_by_value;
}

template<>
ENpcFlag ITEM_BY_NAME<ENpcFlag>(const std::string &name) {
	if (ENpcFlag_name_by_value.empty()) {
		init_ENpcFlag_ITEM_NAMES();
	}
	return ENpcFlag_value_by_name.at(name);
}

// ---- equipment positions ------------------------------------------------------------------------
// TODO: move into the equipment mechanic module (gameplay/mechanics/equipment) when it owns the
//       equipment-position constants. They describe equipment, not objects per se.

EWearFlag WearFlagByEquipPos(const std::string &equip_pos) {
	// Equipment-position token (EEquipPos member name) -> the wear-flag slot it occupies. Paired
	// slots collapse: kFingerR/kFingerL -> kFinger, kWristR/kWristL -> kWrist. kBoths -> kBoth.
	static const std::map<std::string, EWearFlag> kWearByEquipPos = {
		{"kFingerR", EWearFlag::kFinger}, {"kFingerL", EWearFlag::kFinger},
		{"kNeck", EWearFlag::kNeck},
		{"kBody", EWearFlag::kBody},
		{"kHead", EWearFlag::kHead},
		{"kLegs", EWearFlag::kLegs},
		{"kFeet", EWearFlag::kFeet},
		{"kHands", EWearFlag::kHands},
		{"kArms", EWearFlag::kArms},
		{"kShield", EWearFlag::kShield},
		{"kShoulders", EWearFlag::kShoulders},
		{"kWaist", EWearFlag::kWaist},
		{"kQuiver", EWearFlag::kQuiver},
		{"kWristR", EWearFlag::kWrist}, {"kWristL", EWearFlag::kWrist},
		{"kWield", EWearFlag::kWield},
		{"kHold", EWearFlag::kHold},
		{"kBoths", EWearFlag::kBoth},
	};
	const auto it = kWearByEquipPos.find(equip_pos);
	return it != kWearByEquipPos.end() ? it->second : EWearFlag::kUndefined;
}

EWearFlag WearFlagByEquipPos(EEquipPos pos) {
	// switch без default: добавят слот в EEquipPos -- не соберётся, пока не скажут, какой флаг
	// надевания ему нужен (или что никакой).
	switch (pos) {
		case EEquipPos::kLight:      return EWearFlag::kUndefined;
		case EEquipPos::kFingerR:
		case EEquipPos::kFingerL:    return EWearFlag::kFinger;
		case EEquipPos::kNeck:       return EWearFlag::kNeck;
		case EEquipPos::kChest:      return EWearFlag::kUndefined;
		case EEquipPos::kBody:       return EWearFlag::kBody;
		case EEquipPos::kHead:       return EWearFlag::kHead;
		case EEquipPos::kLegs:       return EWearFlag::kLegs;
		case EEquipPos::kFeet:       return EWearFlag::kFeet;
		case EEquipPos::kHands:      return EWearFlag::kHands;
		case EEquipPos::kArms:       return EWearFlag::kArms;
		case EEquipPos::kShield:     return EWearFlag::kShield;
		case EEquipPos::kShoulders:  return EWearFlag::kShoulders;
		case EEquipPos::kWaist:      return EWearFlag::kWaist;
		case EEquipPos::kWristR:
		case EEquipPos::kWristL:     return EWearFlag::kWrist;
		case EEquipPos::kWield:      return EWearFlag::kWield;
		case EEquipPos::kHold:       return EWearFlag::kHold;
		case EEquipPos::kBoths:      return EWearFlag::kBoth;
		case EEquipPos::kQuiver:     return EWearFlag::kQuiver;
		case EEquipPos::kNumEquipPos: break;
	}
	return EWearFlag::kUndefined;
}

std::vector<EWearFlag> ParseWearPositions(const std::string &val) {
	std::vector<EWearFlag> out;
	std::stringstream ss(val);
	std::string token;
	while (std::getline(ss, token, '|')) {
		const EWearFlag wear = WearFlagByEquipPos(token);
		if (wear == EWearFlag::kUndefined) {
			err_log("equipment positions: unknown position token '%s'", token.c_str());
			continue;
		}
		if (std::find(out.begin(), out.end(), wear) == out.end()) {
			out.push_back(wear);
		}
	}
	return out;
}

// Единый источник названий типов книг (см. enum EBook). Используется OLC-меню
// и подсказками в yaml. TODO: перенести в конфиги.
const char *GetBookTypeName(EBook type) {
	switch (type) {
		case EBook::kSpell:        return "Книга заклинаний";
		case EBook::kSkill:        return "Книга умений";
		case EBook::kSkillUpgrade: return "Улучшение умения";
		case EBook::kReceipt:      return "Книга рецептов";
		case EBook::kFeat:         return "Книга способностей";
	}
	return "";
}

// Единый источник названий классов магингредиентов (см. enum EIngredientClass).
// Используется OLC-меню и подсказками в yaml. TODO: перенести в конфиги.
const char *GetIngredientClassName(EIngredientClass type) {
	switch (type) {
		case EIngredientClass::kRosl:  return "РОСЛЬ";
		case EIngredientClass::kJiv:   return "ЖИВЬ";
		case EIngredientClass::kTverd: return "ТВЕРДЬ";
	}
	return "";
}

namespace {

// switch без default: допишут значение в ECharExtraFlag -- не соберётся, пока не допишут имя.
const char *NameOfCharExtraFlag(ECharExtraFlag flag) {
	switch (flag) {
		case ECharExtraFlag::kFailHide:        return "!спрятался";
		case ECharExtraFlag::kFailSneak:       return "!подкрался";
		case ECharExtraFlag::kFailCamouflage:  return "!замаскировался";
		case ECharExtraFlag::kGrpKillCount:    return "учтен в добивании";
		case ECharExtraFlag::kToldHide:        return "сказано:скрытность";
		case ECharExtraFlag::kToldSneak:       return "сказано:подкрадывание";
		case ECharExtraFlag::kToldCamouflage:  return "сказано:маскировка";
		case ECharExtraFlag::kGoesToHelp:      return "идет на помощь";
		case ECharExtraFlag::kResurrected:     return "оживлен";
		case ECharExtraFlag::kCount:           break;
	}
	return "UNDEF";
}

}  // namespace

std::string NamesOfCharExtraFlags(const BitsetFlags<ECharExtraFlag> &flags) {
	std::string result;
	for (int i = 0; i < static_cast<int>(ECharExtraFlag::kCount); ++i) {
		const auto flag = static_cast<ECharExtraFlag>(i);
		if (!flags.get(flag)) {
			continue;
		}
		if (!result.empty()) {
			result += ",";
		}
		result += NameOfCharExtraFlag(flag);
	}
	return result;
}

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :