CC      = gcc
MPICC   = mpicc
CFLAGS  = -O3 -Wall -Wextra -std=gnu99 -fopenmp
LDFLAGS = -fopenmp

PAR = fire_mpi_omp
SEQ = fire_seq

NP       ?= 4
HOSTFILE ?= hosts
ENTRADA  ?= testes/entrada_carga_media.txt

.PHONY: all run run_local run_seq testes bench relatorio zip clean

# "make" so compila a versao paralela: o .zip da entrega nao leva o fire_seq.c
all: $(PAR)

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
testes: $(PAR) $(SEQ)
	./testes/roda_testes.sh

# bateria de desempenho: make bench HOSTFILE=hosts
bench: $(PAR) $(SEQ)
	./testes/bench.sh $(HOSTFILE)

# relatorio.pdf a partir de relatorio/relatorio.tex (usa resultados/ do analisa.py)
relatorio:
	cd relatorio && latexmk -pdf -interaction=nonstopmode relatorio.tex && cp relatorio.pdf ..

# pacote da entrega (secao 14): fire_mpi_omp.c, Makefile e relatorio.pdf
zip: relatorio
	rm -f Trabalho2.zip
	zip Trabalho2.zip $(PAR).c Makefile relatorio.pdf

clean:
	rm -f $(PAR) $(SEQ)
