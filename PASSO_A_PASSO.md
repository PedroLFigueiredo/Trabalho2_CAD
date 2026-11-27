# Passo a passo no cluster (LASDPC)

Cada nó `hal` tem 4 núcleos físicos (i7-4790, 8 threads com HT) e gcc 5.3.
Nunca rode dois experimentos ao mesmo tempo nos mesmos nós (os tempos se contaminam).
O cluster apaga arquivos de tempos em tempos: traga os resultados assim que terminar.

## 1. Enviar a pasta e entrar
```bash
CLUSTER_USER=ssc903-tX-gYY ./cluster.sh      # pede a senha, envia para ~/Trabalho2_CAD e abre o ssh
```

## 2. Compilar e conferir o MPI
```bash
make                      # gera fire_mpi_omp (mpicc) e fire_seq (gcc)
mpirun --version          # anote: OpenMPI ou MPICH (muda o formato do hostfile)
```

## 3. Montar o hostfile
```bash
cp hosts.exemplo hosts    # deixe só os nós livres; formato MPICH: "hal01:4"
for h in $(grep -v '^#' hosts | awk '{print $1}'); do ssh -o BatchMode=yes $h hostname; done
```
Todos os nós do `hosts` precisam responder sem pedir senha (na primeira vez, responda `yes`).
A pasta `~/Trabalho2_CAD` precisa existir no mesmo caminho em todos os nós (normalmente o home é compartilhado; confira com `ssh hal02 ls ~/Trabalho2_CAD`).

## 4. Testes de corretude (rápido, ~2 min)
```bash
make testes               # compara com o fire_seq em vários NP x T; precisa dar "0 falha(s)"
make run NP=4 HOSTFILE=hosts ENTRADA=testes/entrada_carga_grande.txt   # 1 execução multi-nó
```

## 5. Bateria de desempenho
```bash
NPS="1 2 4 8" THREADS="1 2 4" REPS=10 ./testes/bench.sh hosts 2>&1 | tee bench.log
```
Gera `resultados/bench.csv` (cada linha = uma execução) e `resultados/ambiente.txt`.
Com OpenMPI o script já usa `--bind-to none --map-by node` (1 processo por nó antes de repetir nó).
Para ir mais rápido, reduza `REPS` ou rode só a carga grande:
`ENTRADAS=testes/entrada_carga_grande.txt`.

## 6. Trazer os resultados (na máquina local)
```bash
CLUSTER_USER=ssc903-tX-gYY ./cluster.sh traz   # copia ~/Trabalho2_CAD/resultados para ./resultados
```

## 7. Estatísticas, gráficos e tabelas (local)
```bash
python3 analisa.py resultados/bench.csv        # precisa de matplotlib para as figuras
```
Saídas em `resultados/`: tabela no terminal (média, desvio, CV, IC 95%, speedup e eficiência),
`tabelas.tex` e `fig1_tempo`, `fig2_speedup`, `fig3_eficiencia` (.pdf/.png).
O speedup "relativo" usa o próprio `fire_mpi_omp` com NP=1, T=1; o "real" usa o `fire_seq`.

## 8. Relatório e entrega (local)
1. Em `relatorio/relatorio.tex`, troque cada `\PREENCHER{...}` (aparece em vermelho no PDF) pelo valor medido:
   nomes do grupo, ambiente (de `resultados/ambiente.txt`), saída do `make testes`, a tabela de saídas
   (`make run_seq ENTRADA=testes/entrada_carga_grande.txt` etc.) e a análise com os números de `analisa.py`.
   As tabelas e figuras de `resultados/` já entram sozinhas.
2. `make zip` compila o relatório (latexmk) e gera `Trabalho2.zip` com `fire_mpi_omp.c`, `Makefile` e `relatorio.pdf`.
3. Confira que não sobrou `PREENCHER`: `pdftotext relatorio.pdf - | grep PREENCHER` não deve imprimir nada.
