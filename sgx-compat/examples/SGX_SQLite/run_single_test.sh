#!/bin/sh
set -e
cp /mnt/test_sqlite/sqllite_app /mnt/test_sqlite/sqllite_enclave.so /root/test_sqlite/
rm -f /root/test_sqlite/test.db
cd /root/test_sqlite && ./sqllite_app test.db < "./sqllogicscripts/$1"