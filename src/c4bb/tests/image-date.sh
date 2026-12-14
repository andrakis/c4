#!/bin/bash
# image-date.sh: the image's date, seconds since 1970 -- when what the root
# archive (c4ix-root.tgz: build-images.sh, disk64.sh) holds last changed:
# $SOURCE_DATE_EPOCH where it is set, else the time of the last commit
# that touched the archive's sources, else 0 (not a git checkout: no date,
# as before). Not HEAD's time: a commit elsewhere would change the
# archive's bytes, and with them its id (c4ix-root.tgz.id), which persist
# compares with the copy it keeps on drive 1. The same paths as the
# archive's git ls-files.
if [ -n "${SOURCE_DATE_EPOCH:-}" ]; then echo "$SOURCE_DATE_EPOCH"; exit 0; fi
d=$(git log -1 --format=%ct -- src docs include libjs README.md LICENSE Makefile BUILD.B4K INSTALL.B4K \
    c4.c c4m.c c4m_float.c c4l.c load-c4r.c \
    ':!src/c4bb/images' ':!src/c4or1k/images' ':!libjs/vendor' 2>/dev/null)
echo "${d:-0}"
