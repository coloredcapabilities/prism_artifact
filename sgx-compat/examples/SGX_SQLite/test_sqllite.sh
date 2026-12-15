echo "rm sqllite_*"
rm sqllite_*
echo "cp /mnt/cheribsd/tests_programs/sqllite_app  ."
cp /mnt/cheribsd/tests_programs/sqllite_app  .
echo "cp /mnt/cheribsd/tests_programs/sqllite_enclave.so ."
cp /mnt/cheribsd/tests_programs/sqllite_enclave.so .
echo "mv sqllite_enclave.so sqllite_enclave.signed.so"
mv sqllite_enclave.so sqllite_enclave.signed.so
echo "LD_LIBRARY_PATH=. ./sqllite_app temp.db"
LD_LIBRARY_PATH=. ./sqllite_app temp.db
