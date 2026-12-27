#!/bin/bash

# Поднимает lib/userdata из последнего целого архива, если userdata лежит в памяти (tmpfs)
# и после перезагрузки машины пустое. Зовет autorun перед каждым стартом мада.
# Ненулевой код -- маду стартовать нельзя: он завел бы пустую базу игроков.

DIRECTORY=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)
USERDATA=${DIRECTORY}/lib/userdata
# Эту метку кладут на диск под точку монтирования: видно ее, только если tmpfs не подключился.
NOT_MOUNTED=${USERDATA}/.tmpfs-not-mounted

if [ -e "$NOT_MOUNTED" ]; then
	echo "restore_plrs: tmpfs не подключен к $USERDATA, старт запрещен"
	exit 1
fi
if [ "$(findmnt -no FSTYPE "$USERDATA")" != tmpfs ]; then
	exit 0
fi

exec 9>"${DIRECTORY}/backup/.plrs.lock"
flock 9

has_players() {
	[ -n "$(find "${USERDATA}/chardata/characters" -name '*.player' -print -quit 2>/dev/null)" ]
}

# Метка лежит, пока распаковка не закончена: оборванную распаковку начинаем заново.
UNFINISHED=${USERDATA}/.restoring
if [ ! -e "$UNFINISHED" ] && has_players; then
	exit 0
fi

while read -r archive; do
	if ! gzip -t "$archive"; then
		echo "restore_plrs: $archive битый, беру предыдущий"
		continue
	fi
	find "$USERDATA" -mindepth 1 -delete
	touch "$UNFINISHED"
	if tar -xzpf "$archive" -C / "${USERDATA#/}" && has_players; then
		rm "$UNFINISHED"
		echo "restore_plrs: userdata поднято из $archive"
		exit 0
	fi
	echo "restore_plrs: $archive не распаковался, беру предыдущий"
done < <(ls -t "${DIRECTORY}"/backup{,2}/plrs.*.tgz 2>/dev/null)

echo "restore_plrs: целого архива нет, старт запрещен"
exit 1

# vim: set ts=4 sw=4 tw=0 noet :
