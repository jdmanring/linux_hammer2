#!/bin/bash
# SPDX-License-Identifier: BSD-3-Clause
# After script/uninstall.sh of the BSD ports, Copyright (c) 2022-2025 Tomohiro Kusumi

set -e

DIR=$1
if [ "${DIR}" = "" ]; then
	DIR=/lib/modules/$(uname -r)/extra
fi

[ ! -f ${DIR}/hammer2.ko ] || /bin/rm ${DIR}/hammer2.ko
[ ! -f ${DIR}/hammer2.ko.zst ] || /bin/rm ${DIR}/hammer2.ko.zst
depmod -a

echo "uninstall success"
