#!/usr/bin/env bash
# Testes de corretude do fire_mpi_omp.
#  1) compara a saida (menos a linha "tempo") com a versao sequencial do
#     Trabalho 1 para varias combinacoes de processos MPI x threads OMP
#  2) confere que entradas invalidas geram "Erro:" sem travar nenhum processo
#
# Uso (a partir da pasta trabalho2):  ./testes/roda_testes.sh
# Variaveis opcionais: NPS="1 2 3 4"  THREADS="1 2 4"  SEQ_SRC=testes/fire_seq.c
set -u
cd "$(dirname "$0")/.."

NPS=${NPS:-"1 2 3 4"}
THREADS=${THREADS:-"1 2 4"}
SEQ_SRC=${SEQ_SRC:-testes/fire_seq.c}
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

make -s fire_mpi_omp || exit 1

# OpenMPI recusa mais processos que nucleos sem --oversubscribe
MPIRUN="mpirun"
if mpirun --version 2>&1 | grep -qi "open mpi"; then
    MPIRUN="mpirun --oversubscribe"
fi

# referencia: o sequencial do Trab1, sem nenhuma alteracao
gcc -O2 -std=gnu99 -fopenmp "$SEQ_SRC" -o "$TMP/fire_seq_ref" || exit 1

ok=0; falhas=0

echo "=== 1) mesma saida que o sequencial (NP: $NPS | T: $THREADS) ==="
for entrada in testes/entrada_*.txt; do
    "$TMP/fire_seq_ref" "$entrada" | grep -v '^tempo:' > "$TMP/esperado"
    for t in $THREADS; do
        # troca o T (4o campo da 1a linha) para testar varias quantidades de threads
        awk -v t="$t" 'NR==1{$4=t} {print}' "$entrada" > "$TMP/entrada_t.txt"
        for np in $NPS; do
            timeout 300 $MPIRUN -np "$np" ./fire_mpi_omp "$TMP/entrada_t.txt" 2>&1 \
                | grep -v '^tempo:' > "$TMP/obtido"
            if cmp -s "$TMP/esperado" "$TMP/obtido"; then
                ok=$((ok + 1))
            else
                falhas=$((falhas + 1))
                echo "FALHOU: $entrada np=$np T=$t"
                diff "$TMP/esperado" "$TMP/obtido" | head -10
            fi
        done
    done
    echo "ok: $entrada ($(head -1 "$TMP/esperado"))"
done

echo
echo "=== 2) entradas invalidas (todas devem dar 'Erro:' e terminar) ==="
invalida() { # $1 = descricao, $2 = conteudo do arquivo
    printf '%s\n' "$2" > "$TMP/inv.txt"
    saida=$(timeout 30 $MPIRUN -np 3 ./fire_mpi_omp "$TMP/inv.txt" 2>&1)
    cod=$?
    if [ $cod -ne 124 ] && echo "$saida" | grep -q '^Erro:'; then
        ok=$((ok + 1)); printf '  ok  %-28s -> %s\n' "$1" "$(echo "$saida" | grep '^Erro:' | head -1)"
    else
        falhas=$((falhas + 1)); printf '  FALHOU %-25s (codigo %d)\n%s\n' "$1" "$cod" "$saida"
    fi
}
invalida "L zero"              $'0 10 5 2 1 10\n0 1 1\n0 0'
invalida "C negativo"          $'10 -1 5 2 1 10\n0 1 1\n0 0'
invalida "P negativo"          $'10 10 -1 2 1 10\n0 1 1\n0 0'
invalida "T zero"              $'10 10 5 0 1 10\n0 1 1\n0 0'
invalida "LIMIAR zero"         $'10 10 5 2 1 0\n0 1 1\n0 0'
invalida "vento (0,0)"         $'10 10 5 2 1 10\n0 0 1\n0 0'
invalida "vento_linha 2"       $'10 10 5 2 1 10\n2 0 1\n0 0'
invalida "intensidade 6"       $'10 10 5 2 1 10\n0 1 6\n0 0'
invalida "F negativo"          $'10 10 5 2 1 10\n0 1 1\n-1 0'
invalida "foco fora"           $'10 10 5 2 1 10\n0 1 1\n1 0\n10 3'
invalida "foco repetido"       $'5 6 10 4 2026 100\n0 1 3\n2 0\n3 1\n3 1'
invalida "foco nao combustivel" $'5 6 10 4 2026 100\n0 1 3\n1 0\n2 2'
invalida "zona fora"           $'10 10 5 2 1 10\n0 1 1\n0 1\n1 0 0 10 5'
invalida "zona na linha 0"      $'10 10 5 2 1 10\n0 1 1\n0 1\n1 0 2 3 5'
invalida "zona na ultima coluna" $'10 10 5 2 1 10\n0 1 1\n0 1\n1 2 2 3 9'
invalida "zona invertida"      $'10 10 5 2 1 10\n0 1 1\n0 1\n1 5 5 2 6'
invalida "passo ativacao = P"  $'10 10 5 2 1 10\n0 1 1\n0 1\n5 1 1 2 2'
invalida "linha incompleta"    $'10 10 5'
printf '%s\n' "5 5 5 1 1 10" > "$TMP/x.txt"
saida=$(timeout 30 $MPIRUN -np 2 ./fire_mpi_omp 2>&1)
echo "$saida" | grep -q '^Erro:' && { ok=$((ok+1)); echo "  ok  sem argumento"; } || { falhas=$((falhas+1)); echo "  FALHOU sem argumento"; }
saida=$(timeout 30 $MPIRUN -np 2 ./fire_mpi_omp "$TMP/nao_existe.txt" 2>&1)
echo "$saida" | grep -q '^Erro:' && { ok=$((ok+1)); echo "  ok  arquivo inexistente"; } || { falhas=$((falhas+1)); echo "  FALHOU arquivo inexistente"; }

echo
echo "=== resumo: $ok ok, $falhas falha(s) ==="
[ $falhas -eq 0 ]
