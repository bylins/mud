#!/usr/bin/env python3
"""Convert cfg/mob_classes.xml from the old parameter formula to the new one (issue #4362).

Old formula, by the mob's level L and remorts R, with the per-parameter remort threshold T:
    (base + low_increment * min(R, T) + increment * max(0, R - T)) * L / 30
New formula, with the global low_level_threshold (the last low level, 25):
    low = min(L, 25) - 1, high = max(0, L - 25)
    base + low_level_increment * low + high_level_increment * high
    + R * (remort_increment + low_level_remort_increment * low + high_level_remort_increment * high)

The old level part is base * L / 30, which is exactly base/30 at level 1 plus base/30 per level, low or
high. The old remort part is linear in R when it has one slope; then it maps exactly too. An entry with
two remort slopes (low_increment up to T remorts, increment above) gets the low slope: it is exact up to
T remorts and grows on above it. Such entries are listed on stderr so they can be retuned by hand.

Feats: threshold_mort (remorts) becomes min_level (effective level) = 30 + threshold_mort, the old
threshold being at least 1.

<global_vars>: low_level_threshold 25, remorts_per_dungeon_difficulty 1, boss_add_remorts takes the old
boss_add_lvl, remort_weight_in_levels 1.

Skills, the second stage: a skill is a share of the skill cap (cap_percent), the cap being the one of
cfg/skills.xml <skill_cap> without wisdom: (80 + 5 * R) * L / 30. The share is the skill's value at level
30 with 0 remorts divided by 80, so a mob without remorts gets the same skill as before at any level. The
remort growth of the old value is not kept: the cap grows by 5 per remort instead. The skills whose
remort growth changes are listed on stderr. A deviation becomes percentage points of the cap at level 30
with 0 remorts.

The third stage: MR, PR and AR (kMagicResist, kPhysicResist, kAffectResist) move from <resistances> to
their own <npc_resistances> section, right after it, and a file without <regular_zone_groups> gets the
shipped list after <global_vars>: resistances (floor), skills and spells (exact).

The fourth stage: the share for the mob's skills its class does not list moves from the
<skill id="kUndefined" cap_percent="..." deviation="..."/> line to attributes of <skills>:
<skills other_cap_percent="..." other_deviation="...">. The charges for the mob's spells its class does
not list move from <spell id="kUndefined" .../> to <other_spells .../> in the same place, the formula
attributes kept.

The fifth stage: the formula values (base and the increments) of stat, saving, resistance, param, spell
and other_spells are rounded to --decimals places (3 by default). The first stage writes thirtieths
(0.0333333333 is 1/30); with 3 places a parameter changes by at most 2 points at 150 remorts, and a value
that lands exactly on .5 may round the other way.

The sixth stage: the luck parameter is renamed from <param id="kMorale" .../> to <param id="kLuck" .../>
(issue #4383: the parameter is called luck in the game and in the code now; kMorale is no longer read).

The stages run as needed: a file in the oldest format goes through all six, a converted one only
through those it still needs.

The file is rewritten as text: comments and layout stay as they are.

Usage: convert_mob_classes.py <input> [-o <output>] [--decimals N]   (without -o the input is rewritten in place)
"""

import argparse
import re
import sys

PARAM_TAGS = ('stat', 'saving', 'resistance', 'param', 'skill', 'spell')
PARAM_RE = re.compile(r'<(%s)\b([^>]*?)\s*/>' % '|'.join(PARAM_TAGS))
FEAT_RE = re.compile(r'<feat\b([^>]*?)\s*/>')
ATTR_RE = re.compile(r'(\w+)="([^"]*)"')
LUCK_OLD_ID = 'id="kMorale"'
LUCK_NEW_ID = 'id="kLuck"'
GLOBAL_VARS_RE = re.compile(r'(?P<indent>[ \t]*)<global_vars>.*?</global_vars>', re.S)

# Remorts an old mob could have; the low slope is checked against it.
OLD_REMORT_MAX = 100

# The shipped <skill_cap> of cfg/skills.xml: start, remort_increment, full_level.
SKILL_CAP_START = 80
SKILL_CAP_REMORT_INCREMENT = 5
SKILL_CAP_FULL_LEVEL = 30
LOW_LEVEL_THRESHOLD = 25
SKILL_RE = re.compile(r'<skill\b([^>]*?)\s*/>')
NPC_RESISTS = ('kMagicResist', 'kPhysicResist', 'kAffectResist')
NPC_RESIST_LINE_RE = re.compile(r'[ \t]*<resistance\b[^>]*\bid="(%s)"[^>]*/>[ \t]*\n' % '|'.join(NPC_RESISTS))
OTHER_SKILL_LINE_RE = re.compile(r'[ \t]*<skill\b([^>]*\bid="kUndefined"[^>]*?)\s*/>[ \t]*\n')
SKILLS_OPEN_RE = re.compile(r'<skills>')
FORMULA_KEYS = ('base', 'low_level_increment', 'high_level_increment', 'remort_increment',
                'low_level_remort_increment', 'high_level_remort_increment')
FORMULA_TAG_RE = re.compile(r'<(?:stat|saving|resistance|param|spell|other_spells)\b[^>]*?/>')
FORMULA_ATTR_RE = re.compile(r'\b(%s)="(-?\d+\.\d+)"' % '|'.join(FORMULA_KEYS))
DEFAULT_DECIMALS = 3
OTHER_SPELL_RE = re.compile(r'<spell\b(?P<before>[^>]*?)\s+id="kUndefined"(?P<after>[^>]*?)\s*/>')
RESISTANCES_RE = re.compile(r'(?P<indent>[ \t]*)<resistances>.*?</resistances>[ \t]*\n', re.S)
REGULAR_ZONE_GROUPS = '''<!-- Группы параметров, которые пересчёт по классам трогает в обычной зоне (автобаланс). Группа —
     раздел <mobclass> с тем же именем: base_stats, savings, resistances, npc_resistances, combat_stats,
     skills, spells, feats. mode="floor" (по умолчанию) — не хуже таблицы: своё значение моба остаётся,
     если оно лучше; mode="exact" — ровно по таблице. Ничего не убирается: умения, заклинания и
     способности автора остаются. Группы, которой здесь нет, пересчёт в обычной зоне не трогает. В данже
     пересчитываются все группы, ровно по таблице. -->
<regular_zone_groups>
    <group id="resistances"/>
    <group id="skills" mode="exact"/>
    <group id="spells" mode="exact"/>
</regular_zone_groups>'''


def fmt(value):
    # 10 decimals: base / 30 is rarely a short decimal, and the engine rounds the sum once at the end.
    text = ('%.10f' % value).rstrip('0').rstrip('.')
    return '0' if text in ('', '-0') else text


def attrs_of(text):
    return dict(ATTR_RE.findall(text))


def short(value, decimals):
    text = ('%.*f' % (decimals, value)).rstrip('0').rstrip('.')
    return '0' if text in ('', '-0') else text


class Converter:
    def __init__(self, decimals=DEFAULT_DECIMALS):
        self.decimals = decimals
        self.rounded = 0
        self.params = 0
        self.feats = 0
        self.approximated = []
        self.skills = 0
        self.skill_growth = []
        self.npc_resists = 0
        self.other_skills = 0
        self.other_spells = 0
        self.luck_renamed = 0
        self.added_groups = False
        self.mob_class = '?'

    def convert_param(self, match):
        tag, body = match.group(1), match.group(2)
        attrs = attrs_of(body)
        if 'base' not in attrs or 'low_increment' not in attrs:
            return match.group(0)
        base = float(attrs['base'])
        low_increment = float(attrs['low_increment'])
        increment = float(attrs['increment'])
        threshold = int(attrs['threshold_mort'])
        if threshold <= 0:
            slope = increment
        else:
            slope = low_increment
            if threshold < OLD_REMORT_MAX and increment != low_increment:
                self.approximated.append('%s %s %s: %s per remort up to %d remorts, %s above; kept %s'
                                         % (self.mob_class, tag, attrs.get('id', '?'), fmt(low_increment),
                                            threshold, fmt(increment), fmt(low_increment)))
        per_level = base / 30
        per_remort = slope / 30
        new = [('id', attrs.get('id')), ('base', fmt(per_level)),
               ('low_level_increment', fmt(per_level)), ('high_level_increment', fmt(per_level)),
               ('remort_increment', fmt(per_remort)),
               ('low_level_remort_increment', fmt(per_remort)), ('high_level_remort_increment', fmt(per_remort))]
        deviation = attrs.get('deviation', '0')
        if float(deviation) != 0:
            new += [('deviation_type', attrs.get('deviation_type', '0')), ('deviation', deviation)]
        text = ' '.join('%s="%s"' % (key, value) for key, value in new
                        if value is not None and (key in ('id', 'base') or value != '0'))
        self.params += 1
        return '<%s %s/>' % (tag, text)

    def convert_feat(self, match):
        attrs = attrs_of(match.group(1))
        if 'threshold_mort' not in attrs:
            return match.group(0)
        self.feats += 1
        min_level = 30 + max(1, int(attrs['threshold_mort']))
        return '<feat id="%s" min_level="%d"/>' % (attrs['id'], min_level)

    def convert_skill(self, match):
        attrs = attrs_of(match.group(1))
        if 'base' not in attrs:
            return match.group(0)
        value = lambda key: float(attrs.get(key, 0))
        low = LOW_LEVEL_THRESHOLD - 1
        high = SKILL_CAP_FULL_LEVEL - LOW_LEVEL_THRESHOLD
        # The first stage writes base / 30 with 10 decimals; the sums are rounded back to whole values.
        at_full_level = round(value('base') + value('low_level_increment') * low
                              + value('high_level_increment') * high, 6)
        per_remort = round(value('remort_increment') + value('low_level_remort_increment') * low
                           + value('high_level_remort_increment') * high, 6)
        percent = round(at_full_level * 100 / SKILL_CAP_START, 4)
        new_per_remort = SKILL_CAP_REMORT_INCREMENT * percent / 100
        if abs(per_remort - new_per_remort) > 1e-6:
            self.skill_growth.append('%s skill %s: %s at level 30, %s per remort, now %s per remort'
                                     % (self.mob_class, attrs.get('id', '?'), fmt(at_full_level),
                                        fmt(per_remort), fmt(new_per_remort)))
        text = 'id="%s" cap_percent="%s"' % (attrs.get('id'), fmt(percent))
        deviation = value('deviation')
        if deviation != 0:
            # 0 -- skill points, 1 -- percent of the value
            points = deviation if int(value('deviation_type')) == 0 else at_full_level * deviation / 100
            text += ' deviation="%d"' % round(points * 100 / SKILL_CAP_START)
        self.skills += 1
        return '<skill %s/>' % text

    def convert_global_vars(self, text):
        match = GLOBAL_VARS_RE.search(text)
        if not match:
            sys.exit('no <global_vars> section')
        boss = re.search(r'<boss_add_lvl val="(\d+)"', match.group(0))
        indent = match.group('indent')
        inner = indent + '    '
        block = (f'{indent}<global_vars>\n'
                 f'{inner}<low_level_threshold val="25"/>\n'
                 f'{inner}<remorts_per_dungeon_difficulty val="1"/>\n'
                 f'{inner}<boss_add_remorts val="{boss.group(1) if boss else 0}"/>\n'
                 f'{inner}<remort_weight_in_levels val="1"/>\n'
                 f'{indent}</global_vars>')
        return text[:match.start()] + block + text[match.end():]

    def move_npc_resists(self, block):
        match = RESISTANCES_RE.search(block)
        if not match:
            return block
        moved = [line.group(0) for line in NPC_RESIST_LINE_RE.finditer(match.group(0))]
        if not moved:
            return block
        self.npc_resists += len(moved)
        rest = NPC_RESIST_LINE_RE.sub('', match.group(0))
        indent = match.group('indent')
        section = '%s<npc_resistances>\n%s%s</npc_resistances>\n' % (indent, ''.join(moved), indent)
        return block[:match.start()] + rest + section + block[match.end():]

    def move_other_skills(self, block):
        line = OTHER_SKILL_LINE_RE.search(block)
        if not line:
            return block
        opening = SKILLS_OPEN_RE.search(block)
        if not opening or opening.start() > line.start():
            sys.exit('%s: <skill id="kUndefined"> outside a plain <skills> tag' % self.mob_class)
        attrs = attrs_of(line.group(1))
        text = 'other_cap_percent="%s"' % attrs['cap_percent']
        if attrs.get('deviation', '0') not in ('', '0'):
            text += ' other_deviation="%s"' % attrs['deviation']
        self.other_skills += 1
        block = block[:line.start()] + block[line.end():]
        return block[:opening.start()] + '<skills %s>' % text + block[opening.end():]

    def move_other_spells(self, block):
        def replace(match):
            self.other_spells += 1
            return '<other_spells%s%s/>' % (match.group('before'), match.group('after'))
        return OTHER_SPELL_RE.sub(replace, block)

    def long_values(self, text):
        return any(len(value.split('.')[1]) > self.decimals
                   for tag in FORMULA_TAG_RE.finditer(text) for _, value in FORMULA_ATTR_RE.findall(tag.group(0)))

    def round_formula(self, text):
        def attr(match):
            value = match.group(2)
            if len(value.split('.')[1]) <= self.decimals:
                return match.group(0)
            self.rounded += 1
            return '%s="%s"' % (match.group(1), short(float(value), self.decimals))
        return FORMULA_TAG_RE.sub(lambda tag: FORMULA_ATTR_RE.sub(attr, tag.group(0)), text)

    def add_regular_zone_groups(self, text):
        if '<regular_zone_groups>' in text:
            return text
        match = GLOBAL_VARS_RE.search(text)
        indent = match.group('indent')
        block = '\n'.join(indent + line if line else line for line in REGULAR_ZONE_GROUPS.split('\n'))
        self.added_groups = True
        return text[:match.end()] + '\n' + block + text[match.end():]

    def by_class(self, text, convert_block):
        # Class by class, to name the class in the report.
        out = []
        pos = 0
        for match in re.finditer(r'<mobclass\b[^>]*\bid="(\w+)"[^>]*>.*?</mobclass>', text, re.S):
            out.append(text[pos:match.start()])
            self.mob_class = match.group(1)
            out.append(convert_block(match.group(0)))
            pos = match.end()
        out.append(text[pos:])
        return ''.join(out)

    def convert(self, text):
        old_params = 'low_increment=' in text or 'threshold_mort=' in text
        old_skills = any('base' in attrs_of(m.group(1)) for m in SKILL_RE.finditer(text))
        old_resists = any(NPC_RESIST_LINE_RE.search(m.group(0)) for m in RESISTANCES_RE.finditer(text))
        no_groups = '<regular_zone_groups>' not in text
        old_other = OTHER_SKILL_LINE_RE.search(text) is not None or OTHER_SPELL_RE.search(text) is not None
        long_values = self.long_values(text)
        old_luck = LUCK_OLD_ID in text
        if not old_params and not old_skills and not old_resists and not no_groups and not old_other \
                and not long_values and not old_luck:
            sys.exit('the file is already in the new format')
        if old_params:
            text = self.convert_global_vars(text)
            text = self.by_class(text, lambda block: FEAT_RE.sub(self.convert_feat,
                                                                 PARAM_RE.sub(self.convert_param, block)))
        text = self.by_class(text, lambda block: self.move_other_spells(self.move_other_skills(
            self.move_npc_resists(SKILL_RE.sub(self.convert_skill, block)))))
        return self.rename_luck(self.round_formula(self.add_regular_zone_groups(text)))

    def rename_luck(self, text):
        self.luck_renamed = text.count(LUCK_OLD_ID)
        return text.replace(LUCK_OLD_ID, LUCK_NEW_ID)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('input')
    parser.add_argument('-o', '--output')
    parser.add_argument('--decimals', type=int, default=DEFAULT_DECIMALS,
                        help='decimal places of the formula values (default %(default)s)')
    args = parser.parse_args()

    with open(args.input, encoding='utf-8') as f:
        text = f.read()
    converter = Converter(args.decimals)
    result = converter.convert(text)
    with open(args.output or args.input, 'w', encoding='utf-8') as f:
        f.write(result)

    print('%d parameters, %d feats, %d skills converted, %d npc resistances moved, %d other-skill shares and '
          '%d other-spell charges moved, %d formula values rounded to %d decimals, %d kMorale renamed to kLuck%s.'
          % (converter.params, converter.feats, converter.skills, converter.npc_resists, converter.other_skills,
             converter.other_spells, converter.rounded, converter.decimals, converter.luck_renamed,
             ', <regular_zone_groups> added' if converter.added_groups else ''), file=sys.stderr)
    if converter.approximated:
        print('%d parameters had two remort slopes; the low slope is kept, exact up to the threshold:'
              % len(converter.approximated), file=sys.stderr)
        for line in converter.approximated:
            print('  ' + line, file=sys.stderr)
    if converter.skill_growth:
        print('%d skills grow per remort differently now (by the skill cap):' % len(converter.skill_growth),
              file=sys.stderr)
        for line in converter.skill_growth:
            print('  ' + line, file=sys.stderr)


if __name__ == '__main__':
    main()
