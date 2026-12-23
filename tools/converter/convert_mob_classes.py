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

The file is rewritten as text: comments and layout stay as they are.

Usage: convert_mob_classes.py <input> [-o <output>]   (without -o the input is rewritten in place)
"""

import argparse
import re
import sys

PARAM_TAGS = ('stat', 'saving', 'resistance', 'param', 'skill', 'spell')
PARAM_RE = re.compile(r'<(%s)\b([^>]*?)\s*/>' % '|'.join(PARAM_TAGS))
FEAT_RE = re.compile(r'<feat\b([^>]*?)\s*/>')
ATTR_RE = re.compile(r'(\w+)="([^"]*)"')
GLOBAL_VARS_RE = re.compile(r'(?P<indent>[ \t]*)<global_vars>.*?</global_vars>', re.S)

# Remorts an old mob could have; the low slope is checked against it.
OLD_REMORT_MAX = 100


def fmt(value):
    # 10 decimals: base / 30 is rarely a short decimal, and the engine rounds the sum once at the end.
    text = ('%.10f' % value).rstrip('0').rstrip('.')
    return '0' if text in ('', '-0') else text


def attrs_of(text):
    return dict(ATTR_RE.findall(text))


class Converter:
    def __init__(self):
        self.params = 0
        self.feats = 0
        self.approximated = []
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

    def convert(self, text):
        if 'low_increment=' not in text and 'threshold_mort=' not in text:
            sys.exit('the file is already in the new format')
        text = self.convert_global_vars(text)
        # Class by class, to name the class in the report.
        out = []
        pos = 0
        for match in re.finditer(r'<mobclass\b[^>]*\bid="(\w+)"[^>]*>.*?</mobclass>', text, re.S):
            out.append(text[pos:match.start()])
            self.mob_class = match.group(1)
            block = PARAM_RE.sub(self.convert_param, match.group(0))
            out.append(FEAT_RE.sub(self.convert_feat, block))
            pos = match.end()
        out.append(text[pos:])
        return ''.join(out)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('input')
    parser.add_argument('-o', '--output')
    args = parser.parse_args()

    with open(args.input, encoding='utf-8') as f:
        text = f.read()
    converter = Converter()
    result = converter.convert(text)
    with open(args.output or args.input, 'w', encoding='utf-8') as f:
        f.write(result)

    print('%d parameters, %d feats converted.' % (converter.params, converter.feats), file=sys.stderr)
    if converter.approximated:
        print('%d parameters had two remort slopes; the low slope is kept, exact up to the threshold:'
              % len(converter.approximated), file=sys.stderr)
        for line in converter.approximated:
            print('  ' + line, file=sys.stderr)


if __name__ == '__main__':
    main()
