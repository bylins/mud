import glob, re
total = 0
for f in glob.glob("userdata/chardata/characters/*/*.player"):
	text = open(f, encoding="utf-8", errors="replace").read()
	m = re.search(r"^Curr: kMagicIce (-?\d+) (-?\d+)", text, re.M)
	if not m:
		continue
	hand = int(m.group(1))
	if hand > 50 or hand < 0:
		print(f, hand)
		total += hand
print("All:", total)
