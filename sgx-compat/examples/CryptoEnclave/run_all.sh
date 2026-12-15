### pulled from the repo: https://github.com/hmofrad/CryptoEnclave
echo "======= SHA256 ======+"
echo "-- Input text"
 LD_LIBRARY_PATH=. ./crypto_app -a sha256 -intext "the quick brown fox jumps over the lazy dog"

echo "-- Input file"
 LD_LIBRARY_PATH=. ./crypto_app -a sha256 -infile gutenberg/out.txt

echo "======= HMAC256 ======="
echo "-- Input text + input key"
 LD_LIBRARY_PATH=. ./crypto_app -a hmac_sha256 -userkey "password" -intext "the quick brown fox jumps over the lazy dog"

echo "-- Input text + random key"
LD_LIBRARY_PATH=. ./crypto_app -a hmac_sha256 -randomkey 8 -intext "the quick brown fox jumps over the lazy dog"

echo "-- Input file + input key"
LD_LIBRARY_PATH=. ./crypto_app -a hmac_sha256 -userkey "password" -infile gutenberg/out.txt

echo "-- Input file + random key"
LD_LIBRARY_PATH=. ./crypto_app -a hmac_sha256 -randomkey 8 -infile gutenberg/out.txt

echo "======= AES ECB ======"
echo "-- Input text + random key"
LD_LIBRARY_PATH=. ./crypto_app -a aes_ecb -randomkey 16 -intext "the quick brown fox jumps over the lazy dog"

echo "-- Input file + random key"
LD_LIBRARY_PATH=. ./crypto_app -a aes_ecb -randomkey 16 -infile gutenberg/4300-0.txt

echo "======= AES CBC ======="
echo "-- Input text + random key"
LD_LIBRARY_PATH=. ./crypto_app -a aes_cbc -randomkey 16 -intext "the quick brown fox jumps over the lazy dog"

echo "-- Input file + random key"
LD_LIBRARY_PATH=. ./crypto_app -a aes_cbc -randomkey 16 -infile gutenberg/4300-0.txt
