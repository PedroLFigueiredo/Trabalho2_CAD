MPICC   = mpicc
CFLAGS  = -O3 -Wall -Wextra -std=gnu99 -fopenmp
LDFLAGS = -fopenmp

BIN = fire_mpi_omp
SRC = fire_mpi_omp.c

NP       ?= 4
HOSTFILE ?= hosts
ENTRADA  ?= testes/entrada_carga_media.txt

.PHONY: all run run_local testes clean

all: $(BIN)

$(BIN): $(SRC)
	$(MPICC) $(CFLAGS) $(SRC) -o $(BIN) $(LDFLAGS)

# execucao como no enunciado: make run NP=8 HOSTFILE=hosts ENTRADA=...
run: $(BIN)
	mpirun --hostfile $(HOSTFILE) -np $(NP) ./$(BIN) $(ENTRADA)

# execucao numa maquina so (sem hostfile)
run_local: $(BIN)
	mpirun -np $(NP) ./$(BIN) $(ENTRADA)

# compara com a versao sequencial do Trabalho 1 em varios NP x T
testes: $(BIN)
	./testes/roda_testes.sh

clean:
	rm -f $(BIN)
