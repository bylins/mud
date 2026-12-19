#!/bin/bash

DIRECTORY=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)
PLRS_BACKUP_PREFIX=plrs
KEEP_MINUTES=2880

# С userdata в памяти (tmpfs) архив -- единственная копия на диске, см. restore_plrs.sh.
# Поэтому: пустое userdata не архивируем, недописанный архив под рабочим именем не появляется,
# старые удаляем только после удачного нового.
exec 9>"${DIRECTORY}/backup/.${PLRS_BACKUP_PREFIX}.lock"
flock 9

if [ -z "$(find "${DIRECTORY}/lib/userdata/chardata/characters" -name '*.player' -print -quit 2>/dev/null)" ]; then
	echo "backup_plrs: в lib/userdata нет ни одного игрока, архив не делаю" >&2
	exit 1
fi

# Player/account/clan data all lives under userdata/ now; state/ holds the
# server-state bits the old backup caught via etc/ and plrstuff/ (bans, name
# moderation, titles, registered emails). Both were plrs/plrobjs/plrstuff/
# plrvars/etc/plralias before issue.playerdata-migration.
NAME=${PLRS_BACKUP_PREFIX}.$(date +%d%m%y-%H%M%S).tgz
PART=${DIRECTORY}/backup/.${NAME}.part
nice -n 19 ionice -c2 -n7 tar -cpzf "$PART" "${DIRECTORY}"/lib/{userdata,state}
# Код 1 -- файл изменился во время чтения, для живого мада это обычное дело. 2 и выше -- настоящая ошибка.
if [ $? -gt 1 ] || ! gzip -t "$PART"; then
	echo "backup_plrs: архив не записался, старые не трогаю" >&2
	rm -f "$PART"
	exit 1
fi
mv "$PART" "${DIRECTORY}/backup/${NAME}"
find "${DIRECTORY}/backup/" -name "${PLRS_BACKUP_PREFIX}.*" -mmin +${KEEP_MINUTES} -delete

# Копия на второй диск. Если он не подключен, не пишем: иначе архивы легли бы на тот же диск.
MIRROR=${DIRECTORY}/backup2
if findmnt -n "$MIRROR" >/dev/null; then
	if nice -n 19 ionice -c2 -n7 cp -p "${DIRECTORY}/backup/${NAME}" "${MIRROR}/.${NAME}.part" \
		&& mv "${MIRROR}/.${NAME}.part" "${MIRROR}/${NAME}"; then
		find "${MIRROR}/" -maxdepth 1 -name "${PLRS_BACKUP_PREFIX}.*" -mmin +${KEEP_MINUTES} -delete
	else
		echo "backup_plrs: копия в $MIRROR не записалась" >&2
		rm -f "${MIRROR}/.${NAME}.part"
	fi
fi

# vim: set ts=4 sw=4 tw=0 noet :
