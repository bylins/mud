#!/bin/bash

DIRECTORY=$(dirname "${BASH_SOURCE[0]}")

# .git мира в архив не кладем: мир с историей лежит на GitHub, а уже сжатые паки
# bzip2 не ужимает -- они давали больше половины архива.
tar -cpjf ${DIRECTORY}/backup/lib.$(date +%d%m%y).tgz --exclude=worlddata/world/.git ${DIRECTORY}/lib
gdrive files upload ${DIRECTORY}/backup/lib.$(date +%d%m%y).tgz

# vim: set ts=4 sw=4 tw=0 noet :
