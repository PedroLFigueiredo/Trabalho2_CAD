# Trabalho 2 — SSC0903 Computação de Alto Desempenho

Simulação paralela em **C/MPI/OpenMP** da propagação direcional de incêndio com zonas de contenção (ICMC/USP).

## Compilar e executar

```bash
make                     # fire_mpi_omp (versão paralela)
make fire_seq            # sequencial do Trabalho 1 (base do speedup)
mpirun --hostfile <arq_hosts> -np <NPrc> ./fire_mpi_omp <arq_entrada>
./fire_seq <arq_entrada>
make zip                 # Trabalho2.zip da entrega: fire_mpi_omp.c, Makefile, relatorio.pdf
```

O número de threads OpenMP por processo é o `T` da primeira linha da entrada.
Com OpenMPI, use `--bind-to none` para que as threads não fiquem presas a um único núcleo.

## Estratégia de paralelização

- **MPI:** decomposição 1D por blocos de linhas. Cada processo guarda o seu bloco com uma moldura de células fantasmas (linhas dos vizinhos MPI em cima e embaixo, colunas não combustíveis nas laterais).
- **Comunicação:** a cada passo só a primeira e a última linha do bloco são trocadas (`MPI_Isend`/`MPI_Irecv`), sobrepostas ao cálculo das linhas internas. Contadores e condição de parada vão num único `MPI_Allreduce` por passo. A entrada é lida pelo processo 0 e distribuída com `MPI_Bcast`/`MPI_Scatterv`; o estado final volta com `MPI_Gatherv` para o checksum.
- **OpenMP:** uma região paralela persistente; `omp for` + `simd` na ativação das zonas e na atualização (laço sem desvios, vetorizável); as duas linhas de borda viram `omp task` quando as linhas fantasmas chegam; contadores por `reduction`, sem `critical`/`atomic`.

## Arquivos

| Arquivo | Conteúdo |
|---|---|
| `fire_mpi_omp.c` | versão paralela C/MPI/OpenMP (Trabalho 2) |
| `fire_seq.c` | versão sequencial do Trabalho 1, sem alterações (referência e base do speedup) |
| `Makefile` | `make`, `make run`, `make testes`, `make bench`, `make relatorio`, `make zip` |
| `relatorio/relatorio.tex` | relatório (PCAM, implementação, ambiente, resultados); lê tabelas e figuras de `resultados/` |
| `testes/roda_testes.sh` | corretude: compara com o sequencial em vários NP × T e testa entradas inválidas |
| `testes/bench.sh` | bateria de desempenho → `resultados/bench.csv` e `resultados/ambiente.txt` |
| `testes/entrada_*.txt` | cargas do Trabalho 1 e casos de borda |
| `analisa.py` | estatísticas, speedup/eficiência, gráficos e tabelas LaTeX a partir do CSV |
| `cluster.sh` | envia a pasta para o cluster LASDPC e abre o ssh (a senha não fica no arquivo) |
| `hosts.exemplo` | hostfile de exemplo para os nós `hal` |
| `PASSO_A_PASSO.md` | roteiro dos experimentos no cluster |

## Testes

```bash
make testes                  # compara com o fire_seq
./testes/bench.sh hosts      # desempenho
python3 analisa.py           # tabelas e gráficos
```

`roda_testes.sh` compara todas as linhas da saída (exceto `tempo`) para várias combinações de processos × threads e verifica que entradas inválidas são rejeitadas sem travar nenhum processo.
