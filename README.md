# Trabalho 2 — SSC0903 Computação de Alto Desempenho

Simulação paralela em **C/MPI/OpenMP** da propagação direcional de incêndio com zonas de contenção (ICMC/USP).

## Compilar e executar

```bash
make
mpirun --hostfile <arq_hosts> -np <NPrc> ./fire_mpi_omp <arq_entrada>
```

O número de threads OpenMP por processo é o `T` da primeira linha da entrada.
Com OpenMPI, use `--bind-to none` para que as threads não fiquem presas a um único núcleo.

## Estratégia de paralelização

- **MPI:** decomposição 1D por blocos de linhas. Cada processo guarda o seu bloco com uma moldura de células fantasmas (linhas dos vizinhos MPI em cima e embaixo, colunas não combustíveis nas laterais).
- **Comunicação:** a cada passo só a primeira e a última linha do bloco são trocadas (`MPI_Isend`/`MPI_Irecv`), sobrepostas ao cálculo das linhas internas. Contadores e condição de parada vão num único `MPI_Allreduce` por passo. A entrada é lida pelo processo 0 e distribuída com `MPI_Bcast`/`MPI_Scatterv`; o estado final volta com `MPI_Gatherv` para o checksum.
- **OpenMP:** uma região paralela persistente; `omp for` + `simd` na ativação das zonas e na atualização (laço sem desvios, vetorizável); as duas linhas de borda viram `omp task` quando as linhas fantasmas chegam; contadores por `reduction`, sem `critical`/`atomic`.

## Testes

```bash
make testes            # compara com a versão sequencial (testes/fire_seq.c, do Trabalho 1)
./testes/bench.sh hosts  # bateria de desempenho -> resultados/bench.csv
```

`roda_testes.sh` compara todas as linhas da saída (exceto `tempo`) para várias combinações de processos × threads e verifica que entradas inválidas são rejeitadas sem travar nenhum processo.
