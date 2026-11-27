#!/usr/bin/env bash
# Bateria de desempenho do fire_mpi_omp (para rodar no cluster).
# Gera um CSV com: entrada,np,threads,rodada,tempo,checksum
# Inclui a versao sequencial do Trab1 (np=0, threads=0) como base do speedup.
#
# Uso (a partir da pasta trabalho2):
#   ./testes/bench.sh [hostfile]
# Variaveis opcionais:
#   NPS="1 2 4 8"   THREADS="1 2 4 8"   REPS=5
#   ENTRADAS="testes/entrada_carga_media.txt testes/entrada_carga_grande.txt"
#   SAIDA=resultados/bench.csv   (o sequencial e compilado de testes/fire_seq.c)
#   MPI_FLAGS="--map-by node"   (repassado ao mpirun)
set -u
cd "$(dirname "$0")/.."

HOSTFILE=${1:-}
NPS=${NPS:-"1 2 4 8"}
THREADS=${THREADS:-"1 2 4 8"}
REPS=${REPS:-5}
ENTRADAS=${ENTRADAS:-"testes/entrada_carga_pequena.txt testes/entrada_carga_media.txt testes/entrada_carga_grande.txt"}
SAIDA=${SAIDA:-resultados/bench.csv}
MPI_FLAGS=${MPI_FLAGS:-}
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

make -s fire_mpi_omp || exit 1
SEQ="$TMP/fire_seq"
gcc -O2 -std=gnu99 -fopenmp testes/fire_seq.c -o "$SEQ" || exit 1
mkdir -p "$(dirname "$SAIDA")"

MPIRUN="mpirun"
[ -n "$HOSTFILE" ] && MPIRUN="$MPIRUN --hostfile $HOSTFILE"
# OpenMPI prende cada processo a 1 nucleo por padrao, o que mataria as
# threads OpenMP; --bind-to none deixa o SO espalhar as threads
if mpirun --version 2>&1 | grep -qi "open mpi"; then
    MPIRUN="$MPIRUN --bind-to none --oversubscribe"
fi
MPIRUN="$MPIRUN $MPI_FLAGS"

echo "entrada,np,threads,rodada,tempo,checksum" > "$SAIDA"
campo() { grep "^$1:" "$2" | awk '{print $2}'; }

for entrada in $ENTRADAS; do
    nome=$(basename "$entrada" .txt)
    if [ -x "$SEQ" ]; then
        for r in $(seq 1 "$REPS"); do
            "$SEQ" "$entrada" > "$TMP/out"
            echo "$nome,0,0,$r,$(campo tempo "$TMP/out"),$(campo checksum "$TMP/out")" | tee -a "$SAIDA"
        done
    fi
    for t in $THREADS; do
        awk -v t="$t" 'NR==1{$4=t} {print}' "$entrada" > "$TMP/entrada_t.txt"
        for np in $NPS; do
            for r in $(seq 1 "$REPS"); do
                $MPIRUN -np "$np" ./fire_mpi_omp "$TMP/entrada_t.txt" > "$TMP/out" 2>&1
                echo "$nome,$np,$t,$r,$(campo tempo "$TMP/out"),$(campo checksum "$TMP/out")" | tee -a "$SAIDA"
            done
        done
    done
done
echo "resultados em $SAIDA"
