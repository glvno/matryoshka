#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Host tests of the screen reader (#1716, D-1381): fm1-base's own tests of announce.c and gen_words.py (both unchanged
# copies, MPL-2.0), and that the words file and its link are current with firmware/words.tsv. speak() itself is checked in
# tools/fm1live_test.sh.
#   tools/reader_test.sh
set -e
cd "$(dirname "$0")/.."
mkdir -p build
${CC:-cc} -std=c99 -Wall -Wextra -Werror -o build/announce_test firmware/test/announce_test.c
build/announce_test
python3 tools/gen_words_test.py
rm -rf build/words_check
python3 tools/gen_words.py firmware/words.tsv build/words_check/words build/words_check/ann_words.h > /dev/null
id=$(cd build/words_check/words && ls)
cmp -s build/words_check/ann_words.h firmware/src/ann_words.h ||
    { echo "firmware/src/ann_words.h is not current: python3 tools/gen_words.py firmware/words.tsv web/public/words firmware/src/ann_words.h"; exit 1; }
cmp -s "build/words_check/words/$id" "web/public/words/$id" ||
    { echo "web/public/words/$id is missing: python3 tools/gen_words.py firmware/words.tsv web/public/words firmware/src/ann_words.h"; exit 1; }
echo "words: firmware/src/ann_words.h and web/public/words/$id current with firmware/words.tsv"
