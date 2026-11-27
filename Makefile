CC      = gcc
MPICC   = mpicc
CFLAGS  = -O3 -Wall -Wextra -std=gnu99 -fopenmp
LDFLAGS = -fopenmp

PAR = fire_mpi_omp
SEQ = fire_seq

NP       ?= 4
HOSTFILE ?= hosts
ENTRADA  ?= testes/entrada_carga_media.txt

.PHONY: all run run_local run_seq testes bench clean

all: $(PAR) $(SEQ)

$(PAR): $(PAR).c
	$(MPICC) $(CFLAGS) $< -o $@ $(LDFLAGS)

# versao sequencial do Trabalho 1 (base do speedup); mesmas flags do Trab1
$(SEQ): $(SEQ).c
	$(CC) -O2 -Wall -Wextra -std=gnu99 -fopenmp $< -o $@ $(LDFLAGS)

# execucao como no enunciado: make run NP=8 HOSTFILE=hosts ENTRADA=...
run: $(PAR)
	mpirun --hostfile $(HOSTFILE) -np $(NP) ./$(PAR) $(ENTRADA)

# execucao numa maquina so (sem hostfile)
run_local: $(PAR)
	mpirun -np $(NP) ./$(PAR) $(ENTRADA)

run_seq: $(SEQ)
	./$(SEQ) $(ENTRADA)

# compara com a versao sequencial em varios NP x T
testes: all
	./testes/roda_testes.sh

# bateria de desempenho: make bench HOSTFILE=hosts
bench: all
	./testes/bench.sh $(HOSTFILE)

clean:
	rm -f $(PAR) $(SEQ)
