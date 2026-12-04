import glob, re
total = 0
for f in glob.glob("userdata/chardata/characters/*/*.player"):
	text = open(f, encoding="utf-8", errors="replace").read()
	m = re.search(r"^Curr: kKuna (-?\d+) (-?\d+)", text, re.M)
	if not m:
		continue
	for label, amount in (("Gold", int(m.group(1))), ("Bank", int(m.group(2)))):
		if amount > 100000000 or amount < 0:
			print(label, f, amount)
			total += amount
print("All:", total)
