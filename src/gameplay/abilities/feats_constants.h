/**
\authors Created by Sventovit
\date 30.05.2022.
\brief Константы системы способностей.
*/

#ifndef BYLINS_SRC_FEATS_CONSTANTS_H_
#define BYLINS_SRC_FEATS_CONSTANTS_H_

#include "engine/structs/structs.h"
#include "engine/structs/meta_enum.h"

#include <map>

enum class EFeat {
	kUndefined = 0,			//DO NOT USE
	kBerserker = 1,				//предсмертная ярость
	kParryArrow = 2,			//отбить стрелу
	kBlindFight = 3,			//слепой бой
	kImpregnable = 4,			//непробиваемый
	kNightVision = 5,			//ночное зрение
	kDefender = 6,				//щитоносец
	kDodger = 7,				//изворотливость
	kLightWalk = 8,				//легкая поступь
	kWriggler = 9,				//проныра
	kSpellSubstitute = 10,		//подмена заклинания
	kPowerAttack = 11,			//мощная атака
	kWoodenSkin = 12,			//деревянная кожа
	kIronSkin = 13,				//железная кожа
	kConnoiseur = 14,			//знаток
	kExorcist = 15,				//изгоняющий нежить
	kHealer = 16,				//целитель
	kLightingReflex = 17,		//мгновенная реакция
	kDrunkard = 18,				//пьяница
	kPowerMagic = 19,			//мощь колдовства
	kEndurance = 20,			//выносливость
	kGreatFortitude = 21,		//сила духа
	kFastRegen = 22,			//быстрое заживление
	kStealthy = 23,				//незаметность
	kWolfScent = 24,			//чувствовать жизнь способностью
	kSplendidHealth = 25,		//богатырское здоровье
	kTracker = 26,				//следопыт
	kWeaponFinesse = 27,		//ловкий удар
	kCombatCasting = 28,		//боевое чародейство
	kPunchMaster = 29,			//кулачный боец
	kClubsMaster = 30,			//мастер палицы
	kAxesMaster = 31,			//мастер секиры
	kLongsMaster = 32,			//мастер меча
	kShortsMaster = 33,			//мастер кинжала
	kNonstandartsMaster = 34,	//необычное оружие
	kTwohandsMaster = 35,		//мастер двуручника
	kPicksMaster = 36,			//мастер ножа
	kSpadesMaster = 37,			//мастер копья
	kBowsMaster = 38,			//мастер стрельбы
	kForestPath = 39,			//лесные тропы
	kMountainPath = 40,			//горные тропы
	kLuckyGuy = 41,				//счастливчик
	kWarriorSpirit = 42,		//боевой дух
	kReliableHealth = 43,		//крепкое здоровье
	kExcellentMemory = 44,		//превосходная память
	kAnimalDextery = 45,		//звериная прыть
	kLegibleWritting = 46,		//четкий почерк
	kIronMuscles = 47,			//стальные мышцы
	kMagicSign = 48,			//знак чародея
	kGreatEndurance = 49,		//двужильность
	kBestDestiny = 50,			//лучшая доля
	kHerbalist = 51,			//травник
	kJuggler = 52,				//жонглер
	kNimbleFingers = 53,		//ловкач
	kGreatPowerAttack = 54,		//улучшенная мощная атака
	kStrongImmunity = 55,		//привычка к яду
	kMobility = 56,				//подвижность
	kNaturalStr = 57,			//силач
	kNaturalDex = 58,			//проворство
	kNaturalInt = 59,			//природный ум
	kNaturalWis = 60,			//мудрец
	kNaturalCon = 61,			//здоровяк
	kNaturalCha = 62,			//природное обаяние
	kMnemonicEnhancer = 63,		//отличная память
	kMagneticPersonality = 64,	//предводитель
	kDamrollBonus = 65,			//тяжел на руку
	kHitrollBonus = 66,			//твердая рука
	kInjure = 67,				//ранить
	kPunchFocus = 68,			//любимое оружие: голые руки
	kClubsFocus = 69,			//любимое оружие: палица
	kAxesFocus = 70,			//любимое оружие: секира
	kLongsFocus = 71,			//любимое оружие: меч
	kShortsFocus = 72,			//любимое оружие: нож
	kNonstandartsFocus = 73,	//любимое оружие: необычное
	kTwohandsFocus = 74,		//любимое оружие: двуручник
	kPicksFocus = 75,			//любимое оружие: кинжал
	kSpadesFocus = 76,			//любимое оружие: копье
	kBowsFocus = 77,			//любимое оружие: лук
	kAimingAttack = 78,			//прицельная атака
	kGreatAimingAttack = 79,	//улучшенная прицельная атака
	kDoubleShot = 80,			//двойной выстрел
	kPorter = 81,				//тяжеловоз
	kSecretRunes = 82,			//тайные руны
/*
Удалены, номера можно использовать.
	UNUSED = 83,
	UNUSED = 84,
	UNUSED = 85,
*/
	kToFitItem = 86,			//подгонка
	kToFitClotches = 87,		//перешить
	kStrengthConcentration = 88,// концентрация силы
	kDarkReading = 89,			// кошачий глаз
	kSpellCapabler = 90,		// зачаровать
	kWearingLightArmor = 91,	// ношение легкого типа доспехов
	kWearingMediumArmor = 92,	// ношение среднего типа доспехов
	kWearingHeavyArmor = 93,	// ношение тяжелого типа доспехов
	kGemsInlay = 94,			// инкрустация камнями (TODO: не используется)
	kWarriorStrength = 95,		// богатырская сила
	kRelocate = 96,				// переместиться
	kSilverTongue = 97,			//сладкоречие
	kBully = 98,				//забияка
	kThieveStrike = 99,			//воровской удар
	kJeweller = 100,			//искусный ювелир
	kSkilledTrader = 101,		//торговая сметка
	kZombieDrover = 102,		//погонщик умертвий
	kEmployer = 103,			//навык найма
	kMagicUser = 104,			//использование амулетов
	kGoldTongue = 105,			//златоуст
	kCalmness = 106,			//хладнокровие
	kRetreat = 107,				//отступление
	kShadowStrike = 108,		//танцующая тень
	kThrifty = 109,				//запасливость
	kCynic = 110,				//циничность
	kPartner = 111,				//напарник
	kFavorOfDarkness = 112,		//помощь тьмы
	kFuryOfDarkness = 113,		//ярость тьмы
	kRegenOfDarkness = 114,		//темное восстановление
	kSoulLink = 115,			//родство душ
	kStrongClutch = 116,		//сильная хватка
	kMagicArrows = 117,			//магические стрелы
	kSoulsCollector = 118,		//коллекционер душ
	kDarkPact = 119,			//темная сделка
	kCorruption = 120,			//порча
	kHarvestOfLife = 121,		//жатва жизни
	kLoyalAssist = 122,			//верный помощник
	kHauntingSpirit = 123,		//блуждающий дух
	kSnakeRage = 124,			//ярость змеи

//	UNUSED = 125,

	kElderTaskmaster = 126,		//Старший надсмотрщик
	kLordOfUndeads = 127,		//Повелитель нежити
	kWarlock = 128,				//Темный маг
	kElderPriest = 129,			//Старший жрец
	kHighLich = 130,			//Верховный лич
	kDarkRitual = 131,			//Темный ритуал
	kTeamsterOfUndead = 132,	//Погонщик нежити
	kScirmisher = 133,			//Держать строй
	kTactician = 134,			//Атаман
	kLiveShield = 135,			//мультиреск

/*
новвоведения для татя

	RESERVED = 132,		//
	RESERVED = 133,		//
	RESERVED = 134,		//
	RESERVED = 135,		//
	RESERVED = 136,		//
*/
	kSerratedBlade = 137,		//воровская заточка
	kEvasion = 138,				//скользский тип
	kCutting = 139,				//порез
	kFInesseShot = 140,			//ловкий выстрел
	kObjectEnchanter = 141,		//зачаровывание предметов
	kDeftShooter = 142,			//ловкий стрелок
	kMagicShooter = 143,		//магический выстрел

	// UNUSED = 144,			//

	kShadowThrower = 145,		//змеево оружие
	kShadowDagger = 146,		//змеев кинжал
	kShadowSpear = 147,			//змеево копье
	kShadowClub = 148,			//змеева палица
	kDoubleThrower = 149,		//двойной бросок
	kTripleThrower = 150,		//тройной бросок
	kPowerThrow = 151,			//размах
	kDeadlyThrow = 152,			//широкий размах

	//UNUSED = 153,			//

	kMultipleCast = 154,		//уменьшение штрафа за число целей для масскастов
	kMagicalShield = 155,		//защита от директ спеллов щитом
	kAnimalMaster = 156,		//хозяин животных
	kSlashMaster = 157, 		//двойной удар двуручем
	kPhysicians = 158,
	kEmberTouch = 159,		// issue.perk-action-patching: pilot perk (ignite on Burning Hands)
	kEmberFury = 160,		// issue.perk-action-patching P2: manifestation-replace kBurningHands damage (x2)
	kCinderburst = 161,		// issue.perk-action-patching P2: block-replace kBurningHands (x3 damage)
	kPyromancer = 162,		// issue.perk-action-patching P1-selectors: kBurning on all fire damage spells
	kMaledictor = 163,		// issue.perk-action-patching P3-selectors: category="curse" pilot
	kBoneCommander = 164,	// issue #4000: костяной полководец -- открывает особые виды скелетов
	kInbornMagic = 165,		// ратный дар -- школы магии как врожденный базовый уровень умения
	kNavVeil = 166,			// issue.magus-veil: вуаль Нави -- часть урона платится маной (заряды, только на себя)
	kFirst = kBerserker,
	kLast = kNavVeil				// !!! Не забываем менять !!!
};

template<>
const std::string &NAME_BY_ITEM<EFeat>(EFeat item);
template<>
EFeat ITEM_BY_NAME<EFeat>(const std::string &name);
template<>
const std::map<EFeat, std::string> &NAMES_OF<EFeat>();  // issue.thing-names: Vedun enum registry

EFeat& operator++(EFeat &f);

const int kLastFeatSlotLvl = 28;		// На каком уровне появится последний слот под способность.
const int kMinBaseFeatsSlotsAmount = 1;	// Минимально возможное число слотов способностей на 0 морте
const int kMaxBaseFeatsSlotsAmount = 6;	// Максимально возможное число слотов способностей на 0 морте.

#endif //BYLINS_SRC_FEATS_CONSTANTS_H_

// vim: ts=4 sw=4 tw=0 noet syntax=cpp :
