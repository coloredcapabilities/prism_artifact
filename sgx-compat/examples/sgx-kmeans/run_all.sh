MIN=100000
MAX=200001
INCR=10000

echo "MIN = ${MIN}, MAX = ${MAX}, INCR = ${INCR}"

DATA_PATH="../../baseline/sgx-kmeans/data"

for ((SIZE=MIN; SIZE<=MAX; SIZE+=INCR)); do
    echo "============ SIZE=${SIZE} ============"
    echo "Locating ${DATA_PATH}/input_${SIZE}.txt..."
    if [ -f "${DATA_PATH}/input_${SIZE}.txt" ]; then
	echo "Found"
    else
	echo "Generating input_${SIZE}.txt..."
	python3 gen_points.py "$SIZE" "${DATA_PATH}/input_${SIZE}.txt"
        echo "Done"
    fi
    for K in {2..8}; do
    	echo "Running kmeans for K=${K}..."
	for i in {1..10}; do
	    echo "${i}/10"
	    ./app "${DATA_PATH}/input_${SIZE}.txt" "${K}"
	done
    done
done

