# Обнуляет лед (kMagicIce) на руках у всех персонажей. Банк не трогает.
# Запуск из /home/mud/mud/lib:  python3 remove_ice.py        -- только показать
#                               python3 remove_ice.py --write -- записать
import glob, re, sys
write = "--write" in sys.argv
line = re.compile(r"^(Curr: kMagicIce )(-?\d+)( -?\d+)$", re.M)
changed = 0
total = 0
for f in glob.glob("userdata/chardata/characters/*/*.player"):
	with open(f, encoding="utf-8", errors="surrogateescape", newline="") as fp:
		text = fp.read()
	m = line.search(text)
	if not m or int(m.group(2)) <= 0:
		continue
	print(f, int(m.group(2)))
	changed += 1
	total += int(m.group(2))
	if write:
		text = line.sub(lambda m: m.group(1) + "0" + m.group(3), text, count=1)
		with open(f, "w", encoding="utf-8", errors="surrogateescape", newline="") as fp:
			fp.write(text)
print(("Обнулено" if write else "Будет обнулено") + ":", changed, "персонажей, льда", total)
