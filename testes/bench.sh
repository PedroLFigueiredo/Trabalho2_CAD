#!/usr/bin/env bash
# Bateria de desempenho (para rodar no cluster).
# Gera:
#   resultados/bench.csv     entrada,np,threads,rodada,tempo,checksum
#                            (np=0, threads=0 = versao sequencial, base do speedup)
#   resultados/ambiente.txt  maquina, gcc, MPI, lscpu e hostfile usados
#
# Uso (a partir da pasta do trabalho):
#   ./testes/bench.sh [hostfile]
# Variaveis opcionais:
#   NPS="1 2 4 8"   THREADS="1 2 4"   REPS=10
#   ENTRADAS="testes/entrada_carga_media.txt testes/entrada_carga_grande.txt"
#   SAIDA=resultados   MPI_FLAGS="..." (repassado ao mpirun)
set -u
cd "$(dirname "$0")/.."

HOSTFILE=${1:-}
NPS=${NPS:-"1 2 4 8"}
THREADS=${THREADS:-"1 2 4"}
REPS=${REPS:-10}
ENTRADAS=${ENTRADAS:-"testes/entrada_carga_pequena.txt testes/entrada_carga_media.txt testes/entrada_carga_grande.txt"}
SAIDA=${SAIDA:-resultados}
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

make -s fire_mpi_omp fire_seq || exit 1
mkdir -p "$SAIDA"
CSV="$SAIDA/bench.csv"

MPIRUN="mpirun"
[ -n "$HOSTFILE" ] && MPIRUN="$MPIRUN --hostfile $HOSTFILE"
if mpirun --version 2>&1 | grep -qi "open mpi"; then
    # OpenMPI prende cada processo a 1 nucleo por padrao, o que mataria as
    # threads OpenMP: --bind-to none. Com hostfile, --map-by node espalha
    # 1 processo por no antes de repetir no
    MPIRUN="$MPIRUN --bind-to none --oversubscribe"
    [ -n "$HOSTFILE" ] && MPIRUN="$MPIRUN --map-by node"
fi
MPIRUN="$MPIRUN ${MPI_FLAGS:-}"

{
    echo "data: $(date)"
    echo "host: $(hostname)"
    echo "comando: $MPIRUN -np <NP> ./fire_mpi_omp <entrada>"
    echo "NPS=$NPS THREADS=$THREADS REPS=$REPS"
    echo; gcc --version | head -1
    echo; mpirun --version 2>&1 | head -2
    echo; [ -n "$HOSTFILE" ] && { echo "hostfile ($HOSTFILE):"; cat "$HOSTFILE"; echo; }
    lscpu
} > "$SAIDA/ambiente.txt"

echo "entrada,np,threads,rodada,tempo,checksum" > "$CSV"
campo() { grep "^$1:" "$2" | awk '{print $2}'; }

for entrada in $ENTRADAS; do
    nome=$(basename "$entrada" .txt)
    for r in $(seq 1 "$REPS"); do
        ./fire_seq "$entrada" > "$TMP/out"
        echo "$nome,0,0,$r,$(campo tempo "$TMP/out"),$(campo checksum "$TMP/out")" | tee -a "$CSV"
    done
    for t in $THREADS; do
        # o numero de threads vem da entrada: troca o 4o campo da 1a linha
        awk -v t="$t" 'NR==1{$4=t} {print}' "$entrada" > "$TMP/entrada_t.txt"
        for np in $NPS; do
            for r in $(seq 1 "$REPS"); do
                $MPIRUN -np "$np" ./fire_mpi_omp "$TMP/entrada_t.txt" > "$TMP/out" 2>&1
                if ! grep -q '^tempo:' "$TMP/out"; then
                    echo "falhou: $nome np=$np T=$t"; cat "$TMP/out"; exit 1
                fi
                echo "$nome,$np,$t,$r,$(campo tempo "$TMP/out"),$(campo checksum "$TMP/out")" | tee -a "$CSV"
            done
        done
    done
done
echo "resultados em $CSV (ambiente em $SAIDA/ambiente.txt)"
