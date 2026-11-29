// Trabalho 2 - SSC0903 - simulacao de incendio em C/MPI/OMP
//
// Estrategia (resumo, detalhes no relatorio):
//  - decomposicao 1D por blocos de linhas: cada processo MPI fica com um bloco
//    contiguo de linhas da matriz (as primeiras L % NPrc recebem uma linha a mais)
//  - cada bloco local tem uma moldura: 1 linha fantasma em cima, 1 embaixo
//    (vindas dos vizinhos MPI) e 1 coluna fantasma de cada lado. A moldura
//    fica sempre "nao combustivel" na borda do dominio, entao o calculo do
//    potencial nunca precisa testar limites da matriz
//  - a cada passo so a linha de cima e a de baixo do bloco sao trocadas
//    (MPI_Isend/MPI_Irecv), sobrepostas ao calculo das linhas internas
//  - as linhas de borda (que dependem das fantasmas) viram omp tasks assim que
//    a troca termina
//  - contadores: reducao OpenMP dentro do processo + MPI_Allreduce entre os
//    processos; o Allreduce tambem entrega a todos a condicao de parada
//  - processo 0 le/valida a entrada e gera cobertura/umidade (rand_r e
//    sequencial), depois distribui com MPI_Scatterv; no fim junta estado e
//    tempo com MPI_Gatherv para o checksum
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <mpi.h>
#include <omp.h>

// cobertura da celula
#define COB_AGUA      0
#define COB_SOLO      1
#define COB_RASTEIRA  2//pega fogo
#define COB_FLORESTA  3//pega fogo

//estado
#define EST_NAO_COMB  0//nao queima
#define EST_INTACTA   1//pega fogo dos vizinhos
#define EST_CHAMAS    2//passa fogo para os vizinhos
#define EST_QUEIMADA  3//nao queima
#define EST_CONTENCAO 4//nao queima

// tempo de queima ao entrar em chamas
#define TEMPO_RASTEIRA 2
#define TEMPO_FLORESTA 4

// posicoes do vetor de contadores (o mesmo vetor vai no MPI_Allreduce)
#define CT_NAO_COMB  0
#define CT_INTACTAS  1
#define CT_CHAMAS    2
#define CT_QUEIMADAS 3
#define CT_CONTENCAO 4
#define CT_IGNICOES  5
#define N_CONT       6

// parametros que o processo 0 le e manda para todos com um unico MPI_Bcast
typedef struct {
    int L, C, P, T, limiar;
    int vento_linha, vento_coluna, intensidade;
    int F, Z;
    unsigned int seed;
} Config;

//derruba todos os processos
static void aborta(const char *msg)
{
    printf("Erro: %s\n", msg);
    fflush(stdout);
    MPI_Abort(MPI_COMM_WORLD, EXIT_FAILURE);
}

static int combustivel(int cob)
{
    return cob == COB_RASTEIRA || cob == COB_FLORESTA;
}

static int tempo_inicial(int cob)
{
    return cob == COB_RASTEIRA ? TEMPO_RASTEIRA : TEMPO_FLORESTA;
}

// -------------------------------------------------------------------------
// leitura e validacao (so o processo 0). Cada funcao devolve NULL se deu
// certo ou a mensagem de erro; assim o processo 0 nao sai sozinho e deixa os
// outros travados num MPI_Bcast
// -------------------------------------------------------------------------

//primeira linha: L C P T seed LIMIAR
static const char *le_config_geral(FILE *fp, Config *cfg)
{
    if (fscanf(fp, "%d %d %d %d %u %d", &cfg->L, &cfg->C, &cfg->P, &cfg->T,
               &cfg->seed, &cfg->limiar) != 6)
        return "primeira linha invalida (esperado: L C P T seed LIMIAR)";
    if (cfg->L <= 0) return "L deve ser maior que zero";
    if (cfg->C <= 0) return "C deve ser maior que zero";
    if (cfg->P < 0) return "P deve ser maior ou igual a zero";
    if (cfg->T <= 0) return "T deve ser maior que zero";
    if (cfg->limiar <= 0) return "LIMIAR deve ser maior que zero";
    return NULL;
}

// vento_linha vento_coluna intensidade
static const char *le_vento(FILE *fp, Config *cfg)
{
    if (fscanf(fp, "%d %d %d", &cfg->vento_linha, &cfg->vento_coluna,
               &cfg->intensidade) != 3)
        return "segunda linha invalida (esperado: vento_linha vento_coluna intensidade)";
    if (cfg->vento_linha < -1 || cfg->vento_linha > 1)
        return "vento_linha deve ser -1, 0 ou 1";
    if (cfg->vento_coluna < -1 || cfg->vento_coluna > 1)
        return "vento_coluna deve ser -1, 0 ou 1";
    if (cfg->vento_linha == 0 && cfg->vento_coluna == 0)
        return "a direcao do vento nao pode ser (0,0)";
    if (cfg->intensidade < 0 || cfg->intensidade > 5)
        return "a intensidade do vento deve estar entre 0 e 5";
    return NULL;
}

//  quantos focos e quantas zonas
static const char *le_quantidades(FILE *fp, Config *cfg)
{
    if (fscanf(fp, "%d %d", &cfg->F, &cfg->Z) != 2)
        return "terceira linha invalida (esperado: F Z)";
    if (cfg->F < 0) return "F deve ser maior ou igual a zero";
    if (cfg->Z < 0) return "Z deve ser maior ou igual a zero";
    return NULL;
}

// gera cobertura e umidade da matriz inteira, na ordem linear (rand_r e
// sequencial: a semente de uma celula depende de todas as anteriores)
static long long gera_matriz(Config *cfg, unsigned char *cobertura,
                             unsigned char *umidade)
{
    long long total = (long long)cfg->L * cfg->C;
    long long idx, comb_iniciais = 0;
    unsigned int seed = cfg->seed;

    for (idx = 0; idx < total; idx++) {
        int valor = (int)(rand_r(&seed) % 100);
        int cob;
        if (valor <= 9) cob = COB_AGUA;
        else if (valor <= 19) cob = COB_SOLO;
        else if (valor <= 54) cob = COB_RASTEIRA;
        else cob = COB_FLORESTA;

        cobertura[idx] = (unsigned char)cob;
        umidade[idx] = (unsigned char)(rand_r(&seed) % 101);
        if (combustivel(cob)) comb_iniciais++;
    }
    return comb_iniciais;
}

// cada foco e "linha coluna"; guarda em focos[2*i], focos[2*i+1]
static const char *le_focos(FILE *fp, const Config *cfg,
                            const unsigned char *cobertura, int *focos)
{
    int i, j, l, c;

    for (i = 0; i < cfg->F; i++) {
        if (fscanf(fp, "%d %d", &l, &c) != 2)
            return "linha de foco invalida (esperado: linha coluna)";
        if (l < 0 || l >= cfg->L || c < 0 || c >= cfg->C)
            return "foco fora dos limites da matriz";
        for (j = 0; j < i; j++)
            if (focos[2 * j] == l && focos[2 * j + 1] == c)
                return "foco repetido";
        if (!combustivel(cobertura[(long long)l * cfg->C + c]))
            return "foco posicionado sobre celula nao combustivel";
        focos[2 * i] = l;
        focos[2 * i + 1] = c;
    }
    return NULL;
}

// cada zona e "passo li ci lf cf"; guarda em zonas[5*i .. 5*i+4]
static const char *le_zonas(FILE *fp, const Config *cfg, int *zonas)
{
    int i;

    for (i = 0; i < cfg->Z; i++) {
        int *z = zonas + 5 * i;
        if (fscanf(fp, "%d %d %d %d %d", &z[0], &z[1], &z[2], &z[3], &z[4]) != 5)
            return "linha de zona invalida (esperado: passo linha_ini coluna_ini linha_fim coluna_fim)";
        if (z[0] < 0 || z[0] >= cfg->P)
            return "passo de mapa_contencao fora do intervalo [0, P-1]";
        if (z[1] > z[3] || z[2] > z[4])
            return "limites iniciais da zona nao podem ser maiores que os finais";
        // "completamente interna": mesma regra do Trab1, a zona nao pode
        // encostar na borda da matriz
        if (z[1] <= 0 || z[2] <= 0 || z[3] >= cfg->L - 1 || z[4] >= cfg->C - 1)
            return "a zona de contencao deve ser completamente interna a matriz";
    }
    return NULL;
}

// -------------------------------------------------------------------------
// nucleo
// -------------------------------------------------------------------------

// calcula o proximo estado de uma linha local r (1..nl) e devolve os
// contadores da linha em cont[]. Le as linhas r-1, r e r+1 do estado atual
// (com moldura), entao a linha 1 e a nl dependem das linhas fantasmas.
// Tudo sem desvio: o potencial e calculado para toda celula (so vale para as
// intactas) e as escolhas viram selecoes, o que deixa o laco vetorizar.
static void processa_linha(int r, int C, int limiar, const int *peso,
                           const unsigned char *cobertura,
                           const unsigned char *umidade,
                           const unsigned char *estado,
                           const unsigned char *tempo,
                           unsigned char *proximo_estado,
                           unsigned char *proximo_tempo,
                           long long *cont)
{
    const int W = C + 2;
    const unsigned char *cima  = estado + (long long)(r - 1) * W;
    const unsigned char *meio  = estado + (long long)r * W;
    const unsigned char *baixo = estado + (long long)(r + 1) * W;
    const unsigned char *t_lin = tempo + (long long)r * W;
    const unsigned char *cob   = cobertura + (long long)(r - 1) * C; // sem moldura: coluna c -> cob[c-1]
    const unsigned char *umid  = umidade + (long long)(r - 1) * C;
    unsigned char *pe = proximo_estado + (long long)r * W;
    unsigned char *pt = proximo_tempo + (long long)r * W;
    // contadores int dentro da linha (cabem: no maximo C celulas) deixam o
    // vetor com mais elementos que contadores de 64 bits
    int n_nao = 0, n_int = 0, n_cha = 0, n_que = 0, n_con = 0, n_ign = 0;
    int c;

    #pragma omp simd reduction(+:n_nao, n_int, n_cha, n_que, n_con, n_ign)
    for (c = 1; c <= C; c++) {
        int e = meio[c];
        int k = cob[c - 1];

        // S = soma dos pesos dos vizinhos de Moore em chamas
        int S = peso[0] * (cima[c - 1]  == EST_CHAMAS)
              + peso[1] * (cima[c]      == EST_CHAMAS)
              + peso[2] * (cima[c + 1]  == EST_CHAMAS)
              + peso[3] * (meio[c - 1]  == EST_CHAMAS)
              + peso[5] * (meio[c + 1]  == EST_CHAMAS)
              + peso[6] * (baixo[c - 1] == EST_CHAMAS)
              + peso[7] * (baixo[c]     == EST_CHAMAS)
              + peso[8] * (baixo[c + 1] == EST_CHAMAS);

        int fator = (k == COB_RASTEIRA) * 8 + (k == COB_FLORESTA) * 12;
        int I = (S * fator * (100 - (int)umid[c - 1])) / 100;

        int acende = (e == EST_INTACTA) & (I >= limiar);
        int t = (int)t_lin[c] - 1;
        int segue_queimando = (e == EST_CHAMAS) & (t > 0);
        int apaga = (e == EST_CHAMAS) & (t <= 0);

        int ne = acende ? EST_CHAMAS : (apaga ? EST_QUEIMADA : e);
        int nt = acende ? ((k == COB_RASTEIRA) * TEMPO_RASTEIRA + (k == COB_FLORESTA) * TEMPO_FLORESTA)
                        : (segue_queimando ? t : 0);

        pe[c] = (unsigned char)ne;
        pt[c] = (unsigned char)nt;

        n_nao += (ne == EST_NAO_COMB);
        n_int += (ne == EST_INTACTA);
        n_cha += (ne == EST_CHAMAS);
        n_que += (ne == EST_QUEIMADA);
        n_con += (ne == EST_CONTENCAO);
        n_ign += acende;
    }

    cont[CT_NAO_COMB]  = n_nao;
    cont[CT_INTACTAS]  = n_int;
    cont[CT_CHAMAS]    = n_cha;
    cont[CT_QUEIMADAS] = n_que;
    cont[CT_CONTENCAO] = n_con;
    cont[CT_IGNICOES]  = n_ign;
}

int main(int argc, char *argv[])
{
    int rank, nprocs, provided;
    Config cfg;
    int ok = 1;
    int *focos = NULL, *zonas = NULL;
    unsigned char *cob_global = NULL, *umid_global = NULL;
    long long comb_iniciais = 0;

    MPI_Init_thread(&argc, &argv, MPI_THREAD_FUNNELED, &provided);
    MPI_Comm_rank(MPI_COMM_WORLD, &rank);
    MPI_Comm_size(MPI_COMM_WORLD, &nprocs);

    // ---------------- leitura e validacao (processo 0) ----------------
    if (rank == 0) {
        const char *msg = NULL;
        FILE *fp = NULL;

        // as chamadas MPI dentro da regiao paralela ficam todas na thread
        // mestre (omp master), entao basta o nivel MPI_THREAD_FUNNELED
        if (provided < MPI_THREAD_FUNNELED)
            msg = "a biblioteca MPI nao oferece MPI_THREAD_FUNNELED";
        else if (argc != 2)
            msg = "uso: mpirun -np <NPrc> ./fire_mpi_omp entrada.txt";
        else if ((fp = fopen(argv[1], "r")) == NULL)
            msg = "nao foi possivel abrir o arquivo de entrada";

        if (msg == NULL) msg = le_config_geral(fp, &cfg);
        if (msg == NULL) msg = le_vento(fp, &cfg);
        if (msg == NULL) msg = le_quantidades(fp, &cfg);
        if (msg == NULL) {
            long long total = (long long)cfg.L * cfg.C;
            cob_global = malloc((size_t)total);
            umid_global = malloc((size_t)total);
            focos = malloc((size_t)(cfg.F > 0 ? cfg.F : 1) * 2 * sizeof(int));
            zonas = malloc((size_t)(cfg.Z > 0 ? cfg.Z : 1) * 5 * sizeof(int));
            if (!cob_global || !umid_global || !focos || !zonas)
                msg = "falha na alocacao de memoria";
        }
        if (msg == NULL) comb_iniciais = gera_matriz(&cfg, cob_global, umid_global);
        if (msg == NULL) msg = le_focos(fp, &cfg, cob_global, focos);
        if (msg == NULL) msg = le_zonas(fp, &cfg, zonas);
        if (fp != NULL) fclose(fp);

        if (msg != NULL) {
            printf("Erro: %s\n", msg);
            fflush(stdout);
            ok = 0;
        }
    }

    // todo mundo fica sabendo se a entrada e valida e sai junto se nao for
    MPI_Bcast(&ok, 1, MPI_INT, 0, MPI_COMM_WORLD);
    if (!ok) {
        free(cob_global); free(umid_global); free(focos); free(zonas);
        MPI_Finalize();
        return EXIT_FAILURE;
    }

    // configuracao, focos e zonas para todos os processos (sao pequenos)
    MPI_Bcast(&cfg, (int)sizeof(Config), MPI_BYTE, 0, MPI_COMM_WORLD);
    if (rank != 0) {
        focos = malloc((size_t)(cfg.F > 0 ? cfg.F : 1) * 2 * sizeof(int));
        zonas = malloc((size_t)(cfg.Z > 0 ? cfg.Z : 1) * 5 * sizeof(int));
        if (!focos || !zonas) aborta("falha na alocacao de memoria");
    }
    if (cfg.F > 0) MPI_Bcast(focos, 2 * cfg.F, MPI_INT, 0, MPI_COMM_WORLD);
    if (cfg.Z > 0) MPI_Bcast(zonas, 5 * cfg.Z, MPI_INT, 0, MPI_COMM_WORLD);

    
    int L = cfg.L, C = cfg.C, P = cfg.P, T = cfg.T, limiar = cfg.limiar;
    int W = C + 2; //com as colunas fantasmas

    
    int *qtd_cel_cada_proc = malloc((size_t)nprocs * sizeof(int)); // celulas por processo (para usar no Scatterv/Gatherv)
    int *desl_cel_cada_proc = malloc((size_t)nprocs * sizeof(int));// onde comecam as celulas de cada processo
    if (!qtd_cel_cada_proc || !desl_cel_cada_proc) aborta("falha na alocacao de memoria");

    int base = L / nprocs, resto = L % nprocs;
    int nl = base + (rank < resto ? 1 : 0);                        // numero de linhas de cada processo
    int linha_ini = rank * base + (rank < resto ? rank : resto);   // 1a linha (global) de cada processo
    int ativos = nprocs < L ? nprocs : L;                          // processos com linhas (deveriam ser todos, so nao sao todos quando tem mais processos do que linhas)
    for (int q = 0; q < nprocs; q++) {
        int nlq = base + (q < resto ? 1 : 0);
        int iniq = q * base + (q < resto ? q : resto);
        qtd_cel_cada_proc[q] = nlq * C;
        desl_cel_cada_proc[q] = iniq * C;
    }
    // se nao tiver vizinho: MPI_PROC_NULL, isso faz com que nao haja troca de mensagens
    int viz_cima  = (rank > 0 && nl > 0) ? rank - 1 : MPI_PROC_NULL;
    int viz_baixo = (rank + 1 < ativos) ? rank + 1 : MPI_PROC_NULL;

    long long celulas_deste_proc = (long long)nl * C;
    long long celulas_deste_proc_com_moldura = (long long)(nl + 2) * W;

    unsigned char *cobertura = malloc((size_t)(celulas_deste_proc > 0 ? celulas_deste_proc : 1));// operador ternairo pra evitar alocacoes nulas
    unsigned char *umidade = malloc((size_t)(celulas_deste_proc > 0 ? celulas_deste_proc : 1));// operador ternairo pra evitar alocacoes nulas
    int *mapa_contencao = malloc((size_t)(celulas_deste_proc > 0 ? celulas_deste_proc : 1) * sizeof(int));// operador ternairo pra evitar alocacoes nulas
    // calloc: moldura comeca zerada = nao combustivel, tempo 0
    unsigned char *estado = calloc((size_t)celulas_deste_proc_com_moldura, 1);
    unsigned char *tempo = calloc((size_t)celulas_deste_proc_com_moldura, 1);
    unsigned char *proximo_estado = calloc((size_t)celulas_deste_proc_com_moldura, 1);
    unsigned char *proximo_tempo = calloc((size_t)celulas_deste_proc_com_moldura, 1);
    char *tem_zona = calloc((size_t)(P > 0 ? P : 1), 1); // operador ternairo pra evitar alocacoes nulas
    if (!cobertura || !umidade || !mapa_contencao || !estado || !tempo ||
        !proximo_estado || !proximo_tempo || !tem_zona)
        aborta("falha na alocacao de memoria");

    // cobertura e umidade: cada processo recebe so o seu bloco
    MPI_Scatterv(cob_global, qtd_cel_cada_proc, desl_cel_cada_proc, MPI_UNSIGNED_CHAR,
                 cobertura, (int)celulas_deste_proc, MPI_UNSIGNED_CHAR, 0, MPI_COMM_WORLD);
    MPI_Scatterv(umid_global, qtd_cel_cada_proc, desl_cel_cada_proc, MPI_UNSIGNED_CHAR,
                 umidade, (int)celulas_deste_proc, MPI_UNSIGNED_CHAR, 0, MPI_COMM_WORLD);
    free(cob_global);
    free(umid_global);

    for (int z = 0; z < cfg.Z; z++) tem_zona[zonas[5 * z]] = 1;//vetor binario diz se tem zona ativando em cada passo

    // estado inicial, focos e mapa de mapa_contencao do bloco local (fora do tempo)
    #pragma omp parallel for num_threads(T) schedule(static)
    for (int r = 1; r <= nl; r++) {//cada linha eh de uma thread
        int lg = linha_ini + r - 1; // indice global da linha
        long long u = (long long)(r - 1) * C;//indice da linha r em vetores sem moldura
        unsigned char *e = estado + (long long)r * W;//indice da linha r em vetores com moldura

        for (int c = 0; c < C; c++) {
            e[c + 1] = combustivel(cobertura[u + c]) ? EST_INTACTA : EST_NAO_COMB;
            mapa_contencao[u + c] = -1;
        }
        // zonas sobrepostas: vale o menor passo
        for (int z = 0; z < cfg.Z; z++) {
            const int *zz = zonas + 5 * z;
            if (lg < zz[1] || lg > zz[3]) continue;
            for (int c = zz[2]; c <= zz[4]; c++)
                if (mapa_contencao[u + c] < 0 || zz[0] < mapa_contencao[u + c])
                    mapa_contencao[u + c] = zz[0];
        }
    }
    for (int f = 0; f < cfg.F; f++) {
        int lg = focos[2 * f], c = focos[2 * f + 1];
        if (lg < linha_ini || lg >= linha_ini + nl) continue;
        int r = lg - linha_ini + 1;
        estado[(long long)r * W + c + 1] = EST_CHAMAS;
        tempo[(long long)r * W + c + 1] = (unsigned char)tempo_inicial(cobertura[(long long)(r - 1) * C + c]);
    }

    // peso de cada vizinho de Moore com o vento, indice (dl+1)*3 + (dc+1),
    // onde (dl, dc) e a posicao do vizinho em relacao a celula
    int peso[9];
    for (int dl = -1; dl <= 1; dl++) {
        for (int dc = -1; dc <= 1; dc++) {
            int prop_l = -dl, prop_c = -dc; // sentido vizinho -> celula
            int basico = (abs(prop_l) + abs(prop_c) == 1) ? 10 : 7;
            int A = prop_l * cfg.vento_linha + prop_c * cfg.vento_coluna;
            int pv = basico + cfg.intensidade * A;
            peso[(dl + 1) * 3 + (dc + 1)] = (dl == 0 && dc == 0) ? 0 : (pv < 1 ? 1 : pv);
        }
    }

    // ---------------- nucleo cronometrado ----------------
    long long glob[N_CONT] = {0};      // contadores globais do ultimo estado
    long long s_nao = 0, s_int = 0, s_cha = 0, s_que = 0, s_con = 0, s_ign = 0;
    long long borda[2][N_CONT];        // contadores das 2 linhas de borda (tasks)
    MPI_Request req[4];
    int passos = 0, parar = 0, pico_passo = -1;
    long long pico_qtd = 0, total_ignicoes = 0;
    double t_inicio, t_fim, tempo_local, tempo_nucleo;

    memset(borda, 0, sizeof(borda));
    MPI_Barrier(MPI_COMM_WORLD); // todos largam juntos
    t_inicio = omp_get_wtime();

    // regiao paralela persistente: as threads sao criadas uma vez so
    #pragma omp parallel default(none) num_threads(T) \
        firstprivate(cobertura, umidade, mapa_contencao, L, C, W, P, nl, limiar, \
                     viz_cima, viz_baixo, tem_zona, peso) \
        shared(estado, tempo, proximo_estado, proximo_tempo, glob, borda, req, \
               s_nao, s_int, s_cha, s_que, s_con, s_ign, \
               passos, parar, pico_passo, pico_qtd, total_ignicoes)
    {
        // contagem do estado inicial (define se algum passo sera executado)
        #pragma omp for schedule(static) reduction(+:s_nao, s_int, s_cha, s_que, s_con)
        for (int r = 1; r <= nl; r++) {
            const unsigned char *e = estado + (long long)r * W;
            #pragma omp simd reduction(+:s_nao, s_int, s_cha, s_que, s_con)
            for (int c = 1; c <= C; c++) {
                s_nao += (e[c] == EST_NAO_COMB);
                s_int += (e[c] == EST_INTACTA);
                s_cha += (e[c] == EST_CHAMAS);
                s_que += (e[c] == EST_QUEIMADA);
                s_con += (e[c] == EST_CONTENCAO);
            }
        }
        #pragma omp master
        {
            long long loc[N_CONT] = {s_nao, s_int, s_cha, s_que, s_con, 0};
            MPI_Allreduce(loc, glob, N_CONT, MPI_LONG_LONG, MPI_SUM, MPI_COMM_WORLD);
            parar = (glob[CT_CHAMAS] == 0); // sem fogo: nenhum passo
            s_nao = s_int = s_cha = s_que = s_con = 0;
        }
        #pragma omp barrier

        for (int p = 0; p < P && !parar; p++) {
            // 1) mapa_contencao das zonas do passo p (so intacta vira contencao).
            // tem_zona[p] e igual para todas as threads, entao ou todas entram
            // no omp for ou nenhuma
            if (tem_zona[p]) {
                #pragma omp for schedule(static)
                for (int r = 1; r <= nl; r++) {
                    unsigned char *e = estado + (long long)r * W;
                    const int *at = mapa_contencao + (long long)(r - 1) * C;
                    #pragma omp simd
                    for (int c = 1; c <= C; c++)
                        e[c] = (at[c - 1] == p && e[c] == EST_INTACTA) ? EST_CONTENCAO : e[c];
                }
            }

            // 2a) troca das linhas fantasmas, sem bloquear: a mestre so dispara
            #pragma omp master
            {
                MPI_Irecv(estado, W, MPI_UNSIGNED_CHAR, viz_cima, 1, MPI_COMM_WORLD, &req[0]);
                MPI_Irecv(estado + (long long)(nl + 1) * W, W, MPI_UNSIGNED_CHAR, viz_baixo, 0, MPI_COMM_WORLD, &req[1]);
                MPI_Isend(estado + W, W, MPI_UNSIGNED_CHAR, viz_cima, 0, MPI_COMM_WORLD, &req[2]);
                MPI_Isend(estado + (long long)nl * W, W, MPI_UNSIGNED_CHAR, viz_baixo, 1, MPI_COMM_WORLD, &req[3]);
            }

            // 2b) linhas internas (2..nl-1) nao dependem das fantasmas: calcula
            // enquanto as mensagens viajam. nowait: a mestre segue para o Waitall
            #pragma omp for schedule(static) nowait \
                reduction(+:s_nao, s_int, s_cha, s_que, s_con, s_ign)
            for (int r = 2; r <= nl - 1; r++) {
                long long v[N_CONT];
                processa_linha(r, C, limiar, peso, cobertura, umidade, estado, tempo,
                               proximo_estado, proximo_tempo, v);
                s_nao += v[CT_NAO_COMB];
                s_int += v[CT_INTACTAS];
                s_cha += v[CT_CHAMAS];
                s_que += v[CT_QUEIMADAS];
                s_con += v[CT_CONTENCAO];
                s_ign += v[CT_IGNICOES];
            }

            // 2c) quando as fantasmas chegam, as linhas de borda viram tasks;
            // quem terminar as internas primeiro pega essas tasks na barreira
            #pragma omp master
            {
                MPI_Waitall(4, req, MPI_STATUSES_IGNORE);
                if (nl >= 1) {
                    #pragma omp task default(none) firstprivate(C, limiar, peso, cobertura, umidade, estado, tempo, proximo_estado, proximo_tempo) shared(borda)
                    processa_linha(1, C, limiar, peso, cobertura, umidade, estado, tempo,
                                   proximo_estado, proximo_tempo, borda[0]);
                }
                if (nl >= 2) {
                    #pragma omp task default(none) firstprivate(C, limiar, peso, cobertura, umidade, estado, tempo, proximo_estado, proximo_tempo, nl) shared(borda)
                    processa_linha(nl, C, limiar, peso, cobertura, umidade, estado, tempo,
                                   proximo_estado, proximo_tempo, borda[1]);
                }
            }
            #pragma omp barrier // tasks concluidas e reducao das internas pronta

            // 3) estatisticas globais, 4) troca das matrizes, 5) parada
            #pragma omp master
            {
                long long loc[N_CONT] = {
                    s_nao + borda[0][CT_NAO_COMB]  + borda[1][CT_NAO_COMB],
                    s_int + borda[0][CT_INTACTAS]  + borda[1][CT_INTACTAS],
                    s_cha + borda[0][CT_CHAMAS]    + borda[1][CT_CHAMAS],
                    s_que + borda[0][CT_QUEIMADAS] + borda[1][CT_QUEIMADAS],
                    s_con + borda[0][CT_CONTENCAO] + borda[1][CT_CONTENCAO],
                    s_ign + borda[0][CT_IGNICOES]  + borda[1][CT_IGNICOES]
                };
                unsigned char *aux;

                // um Allreduce soma os contadores e espalha a condicao de parada
                MPI_Allreduce(loc, glob, N_CONT, MPI_LONG_LONG, MPI_SUM, MPI_COMM_WORLD);

                passos++;
                total_ignicoes += glob[CT_IGNICOES];
                if (glob[CT_IGNICOES] > pico_qtd) { // empate fica com o primeiro passo
                    pico_qtd = glob[CT_IGNICOES];
                    pico_passo = p;
                }

                aux = estado; estado = proximo_estado; proximo_estado = aux;
                aux = tempo;  tempo  = proximo_tempo;  proximo_tempo  = aux;

                parar = (glob[CT_CHAMAS] == 0);

                // a reducao soma no valor que ja esta na variavel: zera aqui
                s_nao = s_int = s_cha = s_que = s_con = s_ign = 0;
                memset(borda, 0, sizeof(borda));
            }
            #pragma omp barrier // todas veem a troca e o parar
        }
    }
    t_fim = omp_get_wtime();
    tempo_local = t_fim - t_inicio;
    // tempo do nucleo = o do processo mais lento
    MPI_Reduce(&tempo_local, &tempo_nucleo, 1, MPI_DOUBLE, MPI_MAX, 0, MPI_COMM_WORLD);

    // ---------------- checksum (fora do tempo) ----------------
    // junta estado e tempo (sem moldura) no processo 0
    unsigned char *est_bloco = malloc((size_t)(celulas_deste_proc > 0 ? celulas_deste_proc : 1));
    unsigned char *tem_bloco = malloc((size_t)(celulas_deste_proc > 0 ? celulas_deste_proc : 1));
    unsigned char *est_global = NULL, *tem_global = NULL;
    if (!est_bloco || !tem_bloco) aborta("falha na alocacao de memoria");
    for (int r = 1; r <= nl; r++) {
        memcpy(est_bloco + (long long)(r - 1) * C, estado + (long long)r * W + 1, (size_t)C);
        memcpy(tem_bloco + (long long)(r - 1) * C, tempo + (long long)r * W + 1, (size_t)C);
    }
    if (rank == 0) {
        est_global = malloc((size_t)L * C);
        tem_global = malloc((size_t)L * C);
        if (!est_global || !tem_global) aborta("falha na alocacao de memoria");
    }
    MPI_Gatherv(est_bloco, (int)celulas_deste_proc, MPI_UNSIGNED_CHAR,
                est_global, qtd_cel_cada_proc, desl_cel_cada_proc, MPI_UNSIGNED_CHAR, 0, MPI_COMM_WORLD);
    MPI_Gatherv(tem_bloco, (int)celulas_deste_proc, MPI_UNSIGNED_CHAR,
                tem_global, qtd_cel_cada_proc, desl_cel_cada_proc, MPI_UNSIGNED_CHAR, 0, MPI_COMM_WORLD);

    if (rank == 0) {
        unsigned long long checksum = 0;
        double percentual_queimado = 0.0, percentual_protegido = 0.0;
        long long total = (long long)L * C;

        // sequencial e na ordem linear, como pede o enunciado
        for (long long i = 0; i < total; i++) {
            checksum = checksum * 31ULL + (unsigned long long)est_global[i];
            checksum = checksum * 31ULL + (unsigned long long)tem_global[i];
        }

        if (comb_iniciais > 0) {
            percentual_queimado = 100.0 * (double)(glob[CT_QUEIMADAS] + glob[CT_CHAMAS])
                                        / (double)comb_iniciais;
            percentual_protegido = 100.0 * (double)glob[CT_CONTENCAO] / (double)comb_iniciais;
        }

        printf("passos: %d\n", passos);
        printf("nao_combustiveis: %lld\n", glob[CT_NAO_COMB]);
        printf("intactas: %lld\n", glob[CT_INTACTAS]);
        printf("em_chamas: %lld\n", glob[CT_CHAMAS]);
        printf("queimadas: %lld\n", glob[CT_QUEIMADAS]);
        printf("contencao: %lld\n", glob[CT_CONTENCAO]);
        printf("total_ignicoes: %lld\n", total_ignicoes);
        if (pico_qtd > 0) printf("pico_ignicoes: %d %lld\n", pico_passo, pico_qtd);
        else printf("pico_ignicoes: -1 0\n");
        printf("percentual_queimado: %.2f\n", percentual_queimado);
        printf("percentual_protegido: %.2f\n", percentual_protegido);
        printf("checksum: %llu\n", checksum);
        printf("tempo: %.6f\n", tempo_nucleo);
    }

    free(est_global); free(tem_global); free(est_bloco); free(tem_bloco);
    free(cobertura); free(umidade); free(mapa_contencao);
    free(estado); free(tempo); free(proximo_estado); free(proximo_tempo);
    free(tem_zona); free(focos); free(zonas); free(qtd_cel_cada_proc); free(desl_cel_cada_proc);

    MPI_Finalize();
    return 0;
}
