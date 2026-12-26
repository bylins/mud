#!/usr/bin/env python3
"""Раздать роли мобам без ролей по имени, заклинаниям, умениям и расе.

Мир -- YAML в агрегатах zones/<N>/mobs.yaml. По умолчанию скрипт ничего не пишет (dry run): печатает
сводку и кладёт отчёт со всеми задуманными изменениями. С --apply правит файлы мира.

Кого трогаем: только мобов, у которых нет ни одной роли, и у которых нет флагов из skip_flags
(kProtect -- "!убить"). Роли, уже стоящие у моба, не меняются никогда.

Как выбираются роли (правила -- в mob_role_rules.yaml рядом):
  1. Имя: каждое слово именительного падежа, найденное в словаре names, даёт свои роли.
  2. Заклинания (enhanced.spells, заряды по группам heal / damage / support):
     * kHealer -- если лечение не меньше healer_share всех зарядов или есть групповое лечение;
     * только при spell_mage_roles: true -- kMageDmg, если боевых зарядов не меньше
       min_damage_charges, иначе kMageBuff, если контроля и баффов не меньше min_support_charges.
       По умолчанию выключено: у мобов, которых строители сделали бойцами, заклинаний столько же,
       сколько у их магов (см. --validate), и маг по зарядам от бойца не отличается.
  3. Умения: rogue -> kRogue, archer -> kArcher, не меньше min_melee_skills из melee -> kMeleeDmg.
  4. Боец с магией: если у моба есть боевая роль из имени или умений (kMeleeDmg) и магическая роль
     из заклинаний (kMageDmg/kMageBuff), они заменяются одной: kFighterMage, если зарядов магии
     меньше hybrid_spell_charges, иначе kMageFighter.
  0. Слабый моб (уровень ниже trash.below_level, перевоплощений не больше trash.max_remorts) --
     только kTrash, остальное не смотрится.
  5. Раса: если всё перечисленное ничего не дало, роль берётся по расе (races); не дала и она --
     роль fallback (kMeleeDmg).
  6. Поглощение (subsumes): лишние роли убираются -- у моба с kRogue не будет ещё и kMeleeDmg.
     Лишняя роль усиливала бы моба: по каждому параметру берётся лучшее из его ролей.
Без роли остаётся только моб с флагом из skip_flags (или любой неподошедший, если fallback пуст).

Запись -- правкой текста, а не перевыгрузкой YAML: меняется только строка role: внутри enhanced:
(или добавляется туда, где её поставил бы движок). Тексты мира не переформатируются, а файлы с
управляющими символами в строках (PyYAML их не читает) остаются как были.

Кроме отчёта, пишутся два списка: --assigned (мобы без ролей, которые роли получат) и
--unassigned (мобы без ролей, которые их не получат, с причиной: флаг или нет подходящего правила).

--validate прогоняет правила на мобах, у которых роли уже есть, будто ролей нет, и сравнивает с
ролями, которые поставили строители: так видно, какое правило ошибается, ещё до прода.

Примеры:
  tools/mob_roles/assign_mob_roles.py lib/worlddata/world                 # dry run, отчёт в mob_roles_report.tsv
  tools/mob_roles/assign_mob_roles.py lib/worlddata/world --validate
  tools/mob_roles/assign_mob_roles.py lib/worlddata/world --zones 100 101 --apply
"""

import argparse
import collections
import glob
import os
import re
import sys

import yaml

# Порядок -- номера бит в строке role (бит 0 справа), как EMobClass без kUndefined.
ROLES = ["kBoss", "kTrash", "kTank", "kMeleeDmg", "kArcher", "kRogue", "kMageDmg", "kMageBuff",
         "kHealer", "kFighterMage", "kMageFighter"]
ROLE_BIT = {name: bit for bit, name in enumerate(ROLES)}
SAVED_ROLE_WIDTH = 9  # CharData::kSavedRoleWidth

# Ключи enhanced, которые движок пишет после role (yaml_world_data_source.cpp): новая строка role
# встаёт перед первым из них.
ENHANCED_AFTER_ROLE = ("resistances", "saves", "feats", "spells", "helpers", "destinations")

CONTROL_CHARS = re.compile(r"[\x00-\x08\x0b\x0c\x0e-\x1f]")
RECORD_KEY = re.compile(r"^(\d+):\s*$")
WORD = re.compile(r"[^\W\d_]+(?:-[^\W\d_]+)*")

Loader = getattr(yaml, "CSafeLoader", yaml.SafeLoader)


def role_bits_to_names(role_str):
    if role_str.strip("01"):
        sys.exit(f"роль '{role_str}' -- не строка бит")
    return {ROLES[bit] for bit, c in enumerate(reversed(role_str)) if c == "1" and bit < len(ROLES)}


def role_names_to_string(names):
    bits = ["0"] * len(ROLES)
    for name in names:
        bits[len(ROLES) - 1 - ROLE_BIT[name]] = "1"
    full = "".join(bits)
    first_one = full.find("1")
    keep = 0 if first_one < 0 else len(full) - first_one
    return full[len(full) - max(keep, SAVED_ROLE_WIDTH):]


class Rules:
    def __init__(self, path):
        with open(path, encoding="utf-8") as f:
            data = yaml.load(f, Loader=Loader)
        self.skip_flags = set(data.get("skip_flags", []))
        self.names = collections.defaultdict(set)
        for role, words in (data.get("names") or {}).items():
            self._check_role(role, "names")
            for word in words:
                self.names[str(word).lower()].add(role)
        self.races = collections.defaultdict(set)
        for role, races in (data.get("races") or {}).items():
            self._check_role(role, "races")
            for race in races:
                self.races[int(race)].add(role)
        spells = data.get("spells") or {}
        self.heal = set(map(int, spells.get("heal", [])))
        self.group_heal = set(map(int, spells.get("group_heal", [])))
        self.damage = set(map(int, spells.get("damage", [])))
        self.support = set(map(int, spells.get("support", [])))
        skills = data.get("skills") or {}
        self.rogue = set(map(int, skills.get("rogue", [])))
        self.archer = set(map(int, skills.get("archer", [])))
        self.melee = set(map(int, skills.get("melee", [])))
        t = data.get("thresholds") or {}
        self.healer_share = float(t.get("healer_share", 0.4))
        self.min_damage_charges = int(t.get("min_damage_charges", 2))
        self.min_support_charges = int(t.get("min_support_charges", 2))
        self.min_melee_skills = int(t.get("min_melee_skills", 2))
        self.hybrid_spell_charges = int(t.get("hybrid_spell_charges", 6))
        self.spell_mage_roles = bool(data.get("spell_mage_roles", False))
        self.fallback = data.get("fallback") or None
        if self.fallback:
            self._check_role(self.fallback, "fallback")
        trash = data.get("trash") or {}
        self.trash_below_level = trash.get("below_level")
        self.trash_max_remorts = int(trash.get("max_remorts", 0))
        self.subsumes = {}
        for role, others in (data.get("subsumes") or {}).items():
            self._check_role(role, "subsumes")
            for other in others:
                self._check_role(other, "subsumes")
            self.subsumes[role] = set(others)

    @staticmethod
    def _check_role(role, section):
        if role not in ROLE_BIT:
            sys.exit(f"mob_role_rules.yaml, {section}: неизвестная роль {role}")


def classify(mob, rules):
    """Роли для моба и причины, по которым они выбраны (для отчёта)."""
    roles = set()
    reasons = []

    if rules.trash_below_level is not None:
        try:
            level = int((mob.get("stats") or {}).get("level") or 0)
            remorts = int((mob.get("enhanced") or {}).get("mob_remort") or 0)
        except (TypeError, ValueError):
            level, remorts = None, None
        if level is not None and level < rules.trash_below_level and remorts <= rules.trash_max_remorts:
            return {"kTrash"}, [f"слабый:ур{level}:перев{remorts}"]

    nominative = str(((mob.get("names") or {}).get("nominative")) or "").lower()
    for word in WORD.findall(nominative):
        candidates = [word] + (word.split("-") if "-" in word else [])
        for w in candidates:
            if w in rules.names:
                roles |= rules.names[w]
                reasons.append(f"имя:{w}")

    enhanced = mob.get("enhanced") or {}
    # Как в движке: карта "номер: заряды" или старый список, где номер повторяется по разу на заряд.
    raw_spells = enhanced.get("spells") or {}
    pairs = raw_spells.items() if isinstance(raw_spells, dict) else ((s, 1) for s in raw_spells)
    spells = collections.Counter()
    for k, v in pairs:
        try:
            spells[int(k)] += int(v)
        except (TypeError, ValueError):
            pass
    heal = sum(n for s, n in spells.items() if s in rules.heal)
    damage = sum(n for s, n in spells.items() if s in rules.damage)
    support = sum(n for s, n in spells.items() if s in rules.support)
    total = sum(spells.values())
    spell_roles = set()
    if heal and (heal >= rules.healer_share * total or any(s in rules.group_heal for s in spells)):
        spell_roles.add("kHealer")
        reasons.append(f"лечение:{heal}/{total}")
    if rules.spell_mage_roles:
        if damage >= rules.min_damage_charges:
            spell_roles.add("kMageDmg")
            reasons.append(f"боевые:{damage}")
        elif support >= rules.min_support_charges:
            spell_roles.add("kMageBuff")
            reasons.append(f"контроль:{support}")

    skill_ids = set()
    for entry in mob.get("skills") or []:
        if isinstance(entry, dict) and entry.get("skill_id") is not None and (entry.get("value") or 0) > 0:
            skill_ids.add(int(entry["skill_id"]))
    if skill_ids & rules.rogue:
        roles.add("kRogue")
        reasons.append("умения:тать")
    if skill_ids & rules.archer:
        roles.add("kArcher")
        reasons.append("умения:лук")
    melee = len(skill_ids & rules.melee)
    if melee >= rules.min_melee_skills:
        roles.add("kMeleeDmg")
        reasons.append(f"умения:бой:{melee}")

    mage_from_spells = spell_roles & {"kMageDmg", "kMageBuff"}
    if "kMeleeDmg" in roles and mage_from_spells:
        roles.discard("kMeleeDmg")
        spell_roles -= mage_from_spells
        hybrid = "kFighterMage" if damage + support < rules.hybrid_spell_charges else "kMageFighter"
        roles.add(hybrid)
        reasons.append(f"боец+магия:{damage + support}")
    roles |= spell_roles

    if not roles:
        race = mob.get("race")
        try:
            race = int(race)
        except (TypeError, ValueError):
            race = None
        if race in rules.races:
            roles |= rules.races[race]
            reasons.append(f"раса:{race}")

    if not roles and rules.fallback:
        roles.add(rules.fallback)
        reasons.append("по умолчанию")

    for role, others in rules.subsumes.items():
        if role in roles:
            roles -= others
    return roles, reasons


def split_records(lines):
    """[(ключ, начало, конец)] -- записи верхнего уровня файла по строкам 'N:'."""
    starts = [(int(m.group(1)), i) for i, line in enumerate(lines) if (m := RECORD_KEY.match(line))]
    records = []
    for n, (key, start) in enumerate(starts):
        end = starts[n + 1][1] if n + 1 < len(starts) else len(lines)
        # Комментарий '# Mob #...' и пустые строки перед следующей записью -- не часть этой.
        while end - 1 > start and (not lines[end - 1].strip() or lines[end - 1].startswith("#")):
            end -= 1
        records.append((key, start, end))
    return records


def indent_of(line):
    return len(line) - len(line.lstrip(" "))


def set_role_line(lines, start, end, role_str, newline):
    """Вписать role в запись lines[start:end]; вернуть новые строки записи."""
    rec = lines[start:end]
    role_line = f"    role: {role_str}{newline}"
    enh = next((i for i, l in enumerate(rec) if l.rstrip("\r\n") == "  enhanced:"), None)
    if enh is None:
        # Блока нет: движок ставит enhanced перед dead_load, иначе в конец записи.
        pos = next((i for i, l in enumerate(rec) if l.startswith("  dead_load:")), len(rec))
        return rec[:pos] + [f"  enhanced:{newline}", role_line] + rec[pos:]
    block_end = len(rec)
    for i in range(enh + 1, len(rec)):
        if rec[i].strip() and indent_of(rec[i]) <= 2:
            block_end = i
            break
    insert_at = None
    for i in range(enh + 1, block_end):
        line = rec[i]
        if indent_of(line) != 4:
            continue
        key = line.strip().split(":", 1)[0]
        if key == "role":
            return rec[:i] + [role_line] + rec[i + 1:]
        if insert_at is None and key in ENHANCED_AFTER_ROLE:
            insert_at = i
    if insert_at is None:
        insert_at = block_end
        while insert_at - 1 > enh and not rec[insert_at - 1].strip():
            insert_at -= 1
    return rec[:insert_at] + [role_line] + rec[insert_at:]


def raw_role(lines, start, end):
    """Строка role записи как она лежит в файле. Не через YAML: PyYAML читает 000000100 как
    восьмеричное число 64, и роль молча теряется."""
    in_enhanced = False
    for line in lines[start:end]:
        stripped = line.rstrip("\r\n")
        if stripped == "  enhanced:":
            in_enhanced = True
            continue
        if in_enhanced and stripped.strip() and indent_of(stripped) <= 2:
            break
        if in_enhanced and indent_of(stripped) == 4 and stripped.lstrip().startswith("role:"):
            return stripped.split(":", 1)[1].strip().strip("'\"")
    return ""


def load_record(lines, start, end):
    text = CONTROL_CHARS.sub("", "".join(lines[start:end]))
    try:
        data = yaml.load(text, Loader=Loader)
    except yaml.YAMLError as e:
        return None, str(e).splitlines()[0]
    if not isinstance(data, dict) or len(data) != 1:
        return None, "не запись"
    mob = next(iter(data.values()))
    return (mob if isinstance(mob, dict) else None), None


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("world", help="каталог мира (с zones/)")
    ap.add_argument("--rules", default=os.path.join(here, "mob_role_rules.yaml"))
    ap.add_argument("--zones", nargs="*", type=int, help="только эти зоны")
    ap.add_argument("--report", default="mob_roles_report.tsv", help="отчёт: каждая задуманная правка")
    ap.add_argument("--assigned", default="mob_roles_assigned.tsv",
                    help="список мобов без ролей, которые роли получат")
    ap.add_argument("--unassigned", default="mob_roles_unassigned.tsv",
                    help="список мобов без ролей, которые их так и не получат, с причиной")
    ap.add_argument("--apply", action="store_true", help="записать изменения в файлы мира")
    ap.add_argument("--validate", action="store_true",
                    help="сверить правила с ролями, которые уже стоят у мобов (ничего не пишет)")
    args = ap.parse_args()
    if args.apply and args.validate:
        ap.error("--apply и --validate вместе не имеют смысла")

    rules = Rules(args.rules)
    files = sorted(glob.glob(os.path.join(args.world, "zones", "*", "mobs.yaml")),
                   key=lambda p: int(os.path.basename(os.path.dirname(p))))
    if args.zones:
        wanted = set(args.zones)
        files = [p for p in files if int(os.path.basename(os.path.dirname(p))) in wanted]
    if not files:
        sys.exit("не найдено ни одного zones/*/mobs.yaml")

    stats = collections.Counter()
    role_counts = collections.Counter()
    reason_counts = collections.Counter()
    unmatched_words = collections.Counter()
    validate = collections.defaultdict(collections.Counter)   # роль -> tp/fp/fn
    report_rows = []
    assigned_rows = []
    unassigned_rows = []
    changed_files = 0

    for path in files:
        zone = int(os.path.basename(os.path.dirname(path)))
        with open(path, encoding="utf-8", newline="") as f:
            lines = f.readlines()
        newline = "\r\n" if lines and lines[0].endswith("\r\n") else "\n"
        edits = []
        for key, start, end in split_records(lines):
            vnum = zone * 100 + key
            mob, error = load_record(lines, start, end)
            if mob is None:
                stats["не разобрано"] += 1
                print(f"  {path}: запись {key} (#{vnum}) не разобрана: {error}", file=sys.stderr)
                continue
            stats["мобов"] += 1
            existing = role_bits_to_names(raw_role(lines, start, end))
            flags = set(mob.get("action_flags") or [])
            name = str(((mob.get("names") or {}).get("nominative")) or "")
            level = (mob.get("stats") or {}).get("level", "")
            if args.validate:
                if not existing:
                    continue
                stats["сверено"] += 1
                guessed, reasons = classify(mob, rules)
                if guessed == existing:
                    stats["совпало целиком"] += 1
                elif guessed & existing:
                    stats["совпало частично"] += 1
                elif not guessed:
                    stats["правила молчат"] += 1
                else:
                    stats["не совпало"] += 1
                for role in ROLES:
                    if role in guessed and role in existing:
                        validate[role]["tp"] += 1
                    elif role in guessed:
                        validate[role]["fp"] += 1
                    elif role in existing:
                        validate[role]["fn"] += 1
                if guessed != existing:
                    report_rows.append((zone, vnum, name, level, ",".join(sorted(existing)),
                                        ",".join(sorted(guessed)), " ".join(reasons)))
                continue
            if existing:
                stats["уже с ролью"] += 1
                continue
            race = mob.get("race", "")
            if flags & rules.skip_flags:
                stats["пропущено по флагу"] += 1
                unassigned_rows.append((zone, vnum, name, level, race,
                                        "флаг:" + ",".join(sorted(flags & rules.skip_flags))))
                continue
            roles, reasons = classify(mob, rules)
            if not roles:
                stats["без подходящего правила"] += 1
                unassigned_rows.append((zone, vnum, name, level, race, "нет подходящего правила"))
                for w in WORD.findall(name.lower()):
                    unmatched_words[w] += 1
                continue
            stats["получат роль"] += 1
            role_counts.update(roles)
            reason_counts.update(r.split(":")[0] + ":" + r.split(":")[1] if r.startswith("имя:") else r.split(":")[0]
                                 for r in reasons)
            role_str = role_names_to_string(roles)
            report_rows.append((zone, vnum, name, level, "", ",".join(sorted(roles)), " ".join(reasons)))
            assigned_rows.append((zone, vnum, name, level, race, ",".join(sorted(roles)), role_str, " ".join(reasons)))
            edits.append((start, end, role_str))
        if args.apply and edits:
            for start, end, role_str in reversed(edits):
                lines[start:end] = set_role_line(lines, start, end, role_str, newline)
            with open(path, "w", encoding="utf-8", newline="") as f:
                f.writelines(lines)
            changed_files += 1

    with open(args.report, "w", encoding="utf-8") as f:
        if args.validate:
            f.write("zone\tvnum\tname\tlevel\tbuilders\trules\treasons\n")
        else:
            f.write("zone\tvnum\tname\tlevel\twas\troles\treasons\n")
        for row in report_rows:
            f.write("\t".join(str(c) for c in row) + "\n")

    if not args.validate:
        lists = ((args.assigned, "zone\tvnum\tname\tlevel\trace\troles\trole_bits\treasons\n", assigned_rows),
                 (args.unassigned, "zone\tvnum\tname\tlevel\trace\twhy\n", unassigned_rows))
        for path, header, rows in lists:
            with open(path, "w", encoding="utf-8") as f:
                f.write(header)
                for row in rows:
                    f.write("\t".join(str(c) for c in row) + "\n")

    print("Итого:")
    for k, v in stats.items():
        print(f"  {k}: {v}")
    if args.validate:
        print("По ролям (совпало / лишняя у правил / пропущена правилами):")
        for role in ROLES:
            c = validate[role]
            if c:
                print(f"  {role:13} {c['tp']:6} {c['fp']:6} {c['fn']:6}")
    else:
        print("Роли:")
        for role, n in role_counts.most_common():
            print(f"  {role:13} {n}")
        print("Чем сработало (топ 40):")
        for reason, n in reason_counts.most_common(40):
            print(f"  {reason:24} {n}")
        print("Частые слова в именах мобов, которым ничего не подошло (топ 60):")
        print("  " + ", ".join(f"{w} {n}" for w, n in unmatched_words.most_common(60)))
        if args.apply:
            print(f"Записано файлов: {changed_files}")
        else:
            print("Dry run: файлы мира не менялись.")
    print(f"Отчёт: {args.report} ({len(report_rows)} строк)")
    if not args.validate:
        print(f"Получат роли: {args.assigned} ({len(assigned_rows)} строк)")
        print(f"Останутся без ролей: {args.unassigned} ({len(unassigned_rows)} строк)")


if __name__ == "__main__":
    main()
