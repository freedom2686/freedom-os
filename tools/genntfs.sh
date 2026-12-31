#!/bin/sh
# Створює tests/ntfs.img.gz - маленький том NTFS для tests/test_disk.c. Потрібні root, ntfs-3g і python3:
#   sudo sh tools/genntfs.sh
# Том робить і наповнює ntfs-3g, тобто код, незалежний від нашого ntfs.c.
set -e
I=$(mktemp) M=$(mktemp -d)
truncate -s 6M "$I"
mkntfs -q -F -c 512 -L "Тестовий том" "$I" > /dev/null 2>&1
ntfs-3g -o compression,streams_interface=xattr "$I" "$M"
mkdir "$M/zip" "$M/many" "$M/Порожня тека"
setfattr -h -v 0x00000800 -n system.ntfs_attrib_be "$M/zip"
python3 - "$M" <<'E'
import sys, os
m = sys.argv[1]
def w(n, d): open(os.path.join(m, n), 'wb').write(d)
w('small.txt', b'hello ntfs\n'); w('empty', b'')
w('Українська назва з ґєії.txt', 'вміст українською'.encode())
w('big.bin', bytes((i * i >> 7 ^ i * 31) & 255 for i in range(40000)))
w('zip/text.txt', ''.join('рядок %d\n' % i for i in range(4000)).encode())
w('zip/tiny', b'abc')
f = open(os.path.join(m, 'sparse.bin'), 'wb'); f.seek(300000); f.write(b'S' * 100); f.truncate(500000); f.close()
f = open(os.path.join(m, 'frag.bin'), 'wb')          # тисяча шматків через один: опис не вміщається в один запис MFT
for i in range(1000): f.seek(i * 1024); f.write(bytes([i & 255]) * 512)
f.truncate(1000 * 1024); f.close()
for i in range(200): w('many/file %03d.txt' % i, b'%d' % i)
w('Case.TXT', b'upper'); w('case.txt', b'lower')
E
umount "$M"; rmdir "$M"
gzip -9nc "$I" > "$(dirname "$0")/../tests/ntfs.img.gz"
rm "$I"
