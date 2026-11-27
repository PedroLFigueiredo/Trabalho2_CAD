#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <omp.h>

// cobertura da celula
#define COB_AGUA      0
#define COB_SOLO      1
#define COB_RASTEIRA  2//pega fogo
#define COB_FLORESTA  3//pega fogo

//estado 
#define EST_NAO_COMB  0//nao quiema
#define EST_INTACTA   1//pega fogo dos vizinhos
#define EST_CHAMAS    2//passa fogo para os vizinhos
#define EST_QUEIMADA  3//nao quiema
#define EST_CONTENCAO 4//nao quiema

//peso da cobertura para pegar fogo
static const int FATOR_COMB[4] = {0, 0, 8, 12};

// passos que a celula fica em chamas
static const int TEMPO_QUEIMA[4] = {0, 0, 2, 4};

static void erro(const char *msg)
{
    printf("Erro: %s\n", msg);
    exit(EXIT_FAILURE);
}

// Visualizacao (opcional): ativada em runtime pela variavel de ambiente
// VISUALIZAR (ex.: VISUALIZAR=1 ./fire_seq entrada.txt). Sem ela, a saida
// e exatamente a pedida no enunciado (secao 11).
static int visualizar = 0;
void carregar_visualizar(){
    const char *vis = getenv("VISUALIZAR");
    if (vis != NULL && strcmp(vis, "0") != 0){
        visualizar = 1;
    }
}

static const char *NOME_COBERTURA[4] = {
    "agua", "solo exposto", "vegetacao rasteira", "floresta"
};

//um char por atributo, pra caber a celula numa linha
static char char_cobertura(int cob)
{
    switch (cob) {
        case COB_AGUA:     return '~';
        case COB_SOLO:     return '.';
        case COB_RASTEIRA: return ',';
        case COB_FLORESTA: return '#';
        default:           return '?';
    }
}

static char char_estado(int est)
{
    switch (est) {
        case EST_NAO_COMB:  return '-';
        case EST_INTACTA:   return 'i';
        case EST_CHAMAS:    return '*';
        case EST_QUEIMADA:  return 'x';
        case EST_CONTENCAO: return 'C';
        default:            return '?';
    }
}

// umidade 0..100 vira um digito; 100 vira A 
static char char_umidade(int umid)
{
    int faixa = umid / 10;
    if (faixa >= 10) return 'A';
    return (char)('0' + faixa);
}

// tempo restante cabe num digito; queima vai no maximo ate 4
static char char_tempo(int tempo)
{
    if (tempo < 0)  return '?';
    if (tempo > 9)  return '+';
    return (char)('0' + tempo);
}

// '.' = celula fora de zona de contencao
static char char_ativacao(int passo)
{
    if (passo < 0)  return '.';
    if (passo < 10) return (char)('0' + passo);
    if (passo < 36) return (char)('a' + (passo - 10));
    return '+';
}

static void imprime_matriz(const char *titulo, int L, int C, int max_l, int max_c,
                           const unsigned char *cobertura,
                           const unsigned char *umidade,
                           const unsigned char *estado,
                           const unsigned char *tempo,
                           const int *ativacao)
{
    int l, c;
    int lin_imp = (max_l > 0 && max_l < L) ? max_l : L;
    int col_imp = (max_c > 0 && max_c < C) ? max_c : C;
    int larg_idx;
    int ult = col_imp - 1;

    // quantos digitos o indice da linha precisa
    larg_idx = 1;
    for (l = L - 1; l >= 10; l /= 10) larg_idx++;

    printf("=== %s (%d x %d)", titulo, L, C);
    if (lin_imp != L || col_imp != C)
        printf(" - exibindo janela %d x %d", lin_imp, col_imp);
    printf(" ===\n");
    printf("Cada celula ocupa 5 caracteres: [cobertura][estado][umidade][tempo][ativacao]\n\n");

    // cabecalho das colunas, uma linha por casa decimal
    {
        int casa = 1;
        while (ult / (casa * 10) > 0) casa *= 10;
        for (; casa >= 1; casa /= 10) {
            printf("%*s ", larg_idx, "");
            for (c = 0; c < col_imp; c++) {
                if (c / casa == 0 && casa > 1) printf("%-7s", " ");
                else printf("%-7c", (char)('0' + (c / casa) % 10));
            }
            printf("\n");
        }
    }

    for (l = 0; l < lin_imp; l++) {
        printf("%*d ", larg_idx, l);
        for (c = 0; c < col_imp; c++) {
            long long idx = (long long)l * C + c;
            printf("%c%c%c%c%c  ",
                   char_cobertura(cobertura[idx]),
                   char_estado(estado[idx]),
                   char_umidade(umidade[idx]),
                   char_tempo(tempo[idx]),
                   char_ativacao(ativacao[idx]));
        }
        printf("\n");
    }

    if (lin_imp != L || col_imp != C)
        printf("\n(janela truncada: use ./fire_seq entrada.txt <linhas> <colunas> para ajustar)\n");
}

static void imprime_legenda(void)
{
    printf("\n=== LEGENDA DOS ATRIBUTOS DA CELULA ===\n");
    printf("1) cobertura : ~ agua(0)   . solo exposto(1)   , veg. rasteira(2)   # floresta(3)\n");
    printf("2) estado    : - nao combustivel(0)   i intacta(1)   * em chamas(2)   "
           "x queimada(3)   C contencao(4)\n");
    printf("3) umidade   : digito = umidade/10 (0 = 0..9 seca ... 9 = 90..99, A = 100)\n");
    printf("4) tempo     : passos restantes de queima (0 se a celula nao esta em chamas)\n");
    printf("5) ativacao  : . = fora de zona de contencao; digito/letra = passo de ativacao\n");
    printf("               (0-9 = passos 0..9, a-z = passos 10..35, + = passo >= 36)\n");
}

static void imprime_fatores(int L, int C, int P, int T, unsigned int seed_inicial,
                            int limiar, int vento_linha, int vento_coluna,
                            int intensidade, int F, int Z,
                            long long comb_iniciais)
{
    const char *direcao = "indefinida";
    int dl, dc;

    if (vento_linha == -1 && vento_coluna ==  0) direcao = "norte";
    if (vento_linha == -1 && vento_coluna ==  1) direcao = "nordeste";
    if (vento_linha ==  0 && vento_coluna ==  1) direcao = "leste";
    if (vento_linha ==  1 && vento_coluna ==  1) direcao = "sudeste";
    if (vento_linha ==  1 && vento_coluna ==  0) direcao = "sul";
    if (vento_linha ==  1 && vento_coluna == -1) direcao = "sudoeste";
    if (vento_linha ==  0 && vento_coluna == -1) direcao = "oeste";
    if (vento_linha == -1 && vento_coluna == -1) direcao = "noroeste";

    printf("\n=== FATORES QUE AFETAM AS CELULAS ===\n");
    printf("Matriz            : %d linhas x %d colunas (%lld celulas)\n",
           L, C, (long long)L * C);
    printf("Passos maximos    : %d (numerados de 0 a %d)\n", P, P - 1);
    printf("Threads (OpenMP)  : %d\n", T);
    printf("Semente           : %u\n", seed_inicial);
    printf("Limiar de ignicao : %d  (celula intacta pega fogo quando I >= %d)\n",
           limiar, limiar);
    printf("Focos iniciais    : %d\n", F);
    printf("Zonas de contencao: %d\n", Z);
    printf("Celulas combustiveis iniciais (rasteira + floresta): %lld\n", comb_iniciais);

    printf("\n-- Vento --\n");
    printf("vento_linha = %d, vento_coluna = %d  -> direcao: %s\n",
           vento_linha, vento_coluna, direcao);
    printf("intensidade V = %d  (0 anula a influencia direcional)\n", intensidade);

    printf("\n-- Fator de combustivel por cobertura (Quadro 6.2.2) --\n");
    printf("  %-20s codigo  char  fator\n", "cobertura");
    for (dl = 0; dl < 4; dl++)
        printf("  %-20s   %d      %c     %2d\n",
               NOME_COBERTURA[dl], dl, char_cobertura(dl), FATOR_COMB[dl]);

    printf("\n-- Tempo de queima ao entrar em chamas --\n");
    printf("  vegetacao rasteira: %d passos | floresta: %d passos\n",
           TEMPO_QUEIMA[COB_RASTEIRA], TEMPO_QUEIMA[COB_FLORESTA]);

    printf("\n-- Peso de cada vizinho de Moore em chamas, com o vento atual --\n");
    printf("P_basico = 10 (ortogonal) / 7 (diagonal); "
           "A = prop_linha*vento_linha + prop_coluna*vento_coluna\n");
    printf("P_v = max(1, P_basico + intensidade * A). "
           "O vizinho ocupa a posicao mostrada em relacao a celula avaliada (centro X).\n\n");

    // dl, dc = vizinho em relacao a celula; prop = celula - vizinho
    printf("        %-14s %-14s %-14s\n", "coluna -1", "coluna 0", "coluna +1");
    for (dl = -1; dl <= 1; dl++) {
        printf("linha %+d ", dl);
        for (dc = -1; dc <= 1; dc++) {
            int prop_linha, prop_coluna, basico, A, peso;
            if (dl == 0 && dc == 0) {
                printf("%-14s ", "      X");
                continue;
            }
            prop_linha  = -dl;
            prop_coluna = -dc;
            basico = (abs(prop_linha) + abs(prop_coluna) == 1) ? 10 : 7;
            A = prop_linha * vento_linha + prop_coluna * vento_coluna;
            peso = basico + intensidade * A;
            if (peso < 1) peso = 1;
            printf("A=%+d P_v=%-6d ", A, peso);
        }
        printf("\n");
    }

    printf("\n-- Potencial de ignicao de uma celula intacta --\n");
    printf("S = soma dos P_v dos vizinhos em chamas\n");
    printf("I = (S * fator_combustivel * (100 - umidade)) / 100   (aritmetica inteira)\n");
    printf("Entra em chamas quando I >= %d\n", limiar);
}

//primeira linha: L C P T seed LIMIAR
static void le_config_geral(FILE *fp, int *L, int *C, int *P, int *T,
                            unsigned int *seed, int *limiar)
{
    if (fscanf(fp, "%d %d %d %d %u %d", L, C, P, T, seed, limiar) != 6){
        erro("primeira linha invalida (esperado: L C P T seed LIMIAR)");
    }
    if (*L <= 0) erro("L deve ser maior que zero");
    if (*C <= 0) erro("C deve ser maior que zero");
    if (*P < 0) erro("P deve ser maior ou igual a zero");
    if (*T <= 0) erro("T deve ser maior que zero");
    if (*limiar <= 0) erro("LIMIAR deve ser maior que zero");
}

// vento_linha vento_coluna intensidade
static void le_vento(FILE *fp, int *vento_linha, int *vento_coluna,
                     int *intensidade)
{
    if (fscanf(fp, "%d %d %d", vento_linha, vento_coluna, intensidade) != 3){
        erro("segunda linha invalida (esperado: vento_linha vento_coluna intensidade)");
    }
    if (*vento_linha < -1 || *vento_linha > 1){
        erro("vento_linha deve ser -1, 0 ou 1");
    }
    if (*vento_coluna < -1 || *vento_coluna > 1){
        erro("vento_coluna deve ser -1, 0 ou 1");
    }
    if (*vento_linha == 0 && *vento_coluna == 0){
        erro("a direcao do vento nao pode ser (0,0)");
    }
    if (*intensidade < 0 || *intensidade > 5){
        erro("a intensidade do vento deve estar entre 0 e 5");
    }
}

//  quantos focos e quantas zonas
static void le_quantidades(FILE *fp, int *F, int *Z)
{
    if (fscanf(fp, "%d %d", F, Z) != 2){
        erro("terceira linha invalida (esperado: F Z)");
    }
    if (*F < 0) erro("F deve ser maior ou igual a zero");
    if (*Z < 0) erro("Z deve ser maior ou igual a zero");
}

// cada foco e "linha coluna"
static void le_focos(FILE *fp, int F, int L, int C,
                     const unsigned char *cobertura,
                     unsigned char *estado, unsigned char *tempo,
                     int *foco_linha, int *foco_coluna)
{
    int i, j, l, c;
    long long idx;

    for (i = 0; i < F; i++) {
        if (fscanf(fp, "%d %d", &l, &c) != 2){
            erro("linha de foco invalida (esperado: linha coluna)");
        }
        if (l < 0 || l >= L || c < 0 || c >= C){
            erro("foco fora dos limites da matriz");
        }
        for (j = 0; j < i; j++){
            if (foco_linha[j] == l && foco_coluna[j] == c){
                erro("foco repetido");
            }
        }
        idx = (long long)l * C + c;
        if (cobertura[idx] != COB_RASTEIRA && cobertura[idx] != COB_FLORESTA){
            erro("foco posicionado sobre celula nao combustivel");
        }

        foco_linha[i] = l;
        foco_coluna[i] = c;
        estado[idx] = EST_CHAMAS;
        tempo[idx]  = (unsigned char)TEMPO_QUEIMA[cobertura[idx]];
    }
}

//monta o mapa de ativacao. se a zona sobrepor, fica o menor passo
static void le_zonas(FILE *fp, int Z, int L, int C, int P, int *ativacao)
{
    int i, l, c;
    long long idx;

    for (i = 0; i < Z; i++) {
        int passo, li, ci, lf, cf;
        if (fscanf(fp, "%d %d %d %d %d", &passo, &li, &ci, &lf, &cf) != 5){
            erro("linha de zona invalida (esperado: passo linha_ini coluna_ini linha_fim coluna_fim)");
        }
        if (passo < 0 || passo >= P){
            erro("passo de ativacao fora do intervalo [0, P-1]");
        }
        if (li > lf || ci > cf){
            erro("limites iniciais da zona nao podem ser maiores que os finais");
        }
        if (li <= 0 || ci <= 0 || lf >= L - 1 || cf >= C - 1){
            erro("a zona de contencao deve ser completamente interna a matriz");
        }

        for (l = li; l <= lf; l++) {
            for (c = ci; c <= cf; c++) {
                idx = (long long)l * C + c;
                if (ativacao[idx] < 0 || passo < ativacao[idx])
                    ativacao[idx] = passo;
            }
        }
    }
}

// Simulacao 

typedef struct {
    long long nao_combustiveis;
    long long intactas;
    long long em_chamas;
    long long queimadas;
    long long contencao;
    long long ignicoes;   // novas ignicoes (intacta -> em chamas) neste passo
} Estatisticas;

//conta os estados de uma matriz. Usado antes do primeiro passo, depois é só atualizar quando mudar um estado.
static void calcula_primeiro_estado(const unsigned char *estado, long long qtd_celulas, Estatisticas *est)
{
    long long idx;

    est->nao_combustiveis = 0;
    est->intactas = 0;
    est->em_chamas = 0;
    est->queimadas = 0;
    est->contencao = 0;
    est->ignicoes = 0;

    for (idx = 0; idx < qtd_celulas; idx++) {
        switch (estado[idx]) {
            case EST_NAO_COMB: est->nao_combustiveis++; break;
            case EST_INTACTA: est->intactas++; break;
            case EST_CHAMAS: est->em_chamas++; break;
            case EST_QUEIMADA: est->queimadas++; break;
            case EST_CONTENCAO: est->contencao++; break;
        }
    }
}

//retorna o potencial de ignicao de uma celula intacta, olhando os vizinhos.
static int potencial_ignicao(int l, int c, int L, int C, int vento_linha, int vento_coluna, int intensidade, const unsigned char *cobertura, const unsigned char *umidade, const unsigned char *estado)
{
    long long idx = (long long)l * C + c;
    long long S = 0;
    int dl, dc;

    for (dl = -1; dl <= 1; dl++) {// percorrendo os vizinhos
        for (dc = -1; dc <= 1; dc++) {
            int lv = l + dl;
            int cv = c + dc;
            int propagacao_l, propagacao_c, basico, A, peso;

            if (dl == 0 && dc == 0) continue;// é ele mesmo
            if (lv < 0 || lv >= L || cv < 0 || cv >= C) continue; //passou dos limites
            if (estado[(long long)lv * C + cv] != EST_CHAMAS) continue; //se o vizinho não pega fogo, pula

            //sentido de propagacao: do vizinho para a celula avaliada
            propagacao_l= l- lv;
            propagacao_c= c - cv;

            basico = (abs(propagacao_l) + abs(propagacao_c) == 1) ? 10 : 7;
            A = propagacao_l * vento_linha + propagacao_c * vento_coluna;

            peso = basico + intensidade * A;
            if (peso < 1) peso = 1;// P_v = max(1, ...)

            S += peso;
        }
    }

    // I = (S * fator_combustivel * (100 - umidade)) / 100, aritmetica inteira
    return (int)((S * FATOR_COMB[cobertura[idx]] * (100 - (int)umidade[idx])) / 100);
}

// um passo: ativa a zona do passo p e calcula o proximo estado
// a troca dos buffers fica em main
static void executa_passo(int p, int L, int C, int limiar,
                          int vento_linha, int vento_coluna, int intensidade,
                          const unsigned char *cobertura,
                          const unsigned char *umidade,
                          unsigned char *estado_atual, unsigned char *tempo_atual,
                          unsigned char *proximo_estado, unsigned char *proximo_tempo,
                          const int *ativacao, Estatisticas *est)
{
    long long total = (long long)L * C;
    long long idx;
    int l, c;

    // so intacta vira contencao; celula ja em chamas nao apaga
    for (idx = 0; idx < total; idx++) {
        if (ativacao[idx] == p && estado_atual[idx] == EST_INTACTA){
            estado_atual[idx] = EST_CONTENCAO;
        }
    }

    //no pdf mandou recontar no lugar de apenas mudar quando houver diferença
    est->nao_combustiveis = 0;
    est->intactas = 0;
    est->em_chamas = 0;
    est->queimadas = 0;
    est->contencao = 0;
    est->ignicoes = 0;

    //proximo estado de cada celula
    for (l = 0; l < L; l++) {
        for (c = 0; c < C; c++) {
            idx = (long long)l * C + c;

            switch (estado_atual[idx]) {
                case EST_NAO_COMB:
                    proximo_estado[idx] = EST_NAO_COMB;
                    proximo_tempo[idx]  = 0;
                    est->nao_combustiveis++;
                    break;

                case EST_INTACTA: {
                    int I = potencial_ignicao(l, c, L, C, vento_linha, vento_coluna, intensidade, cobertura, umidade, estado_atual);
                    if (I >= limiar) {
                        proximo_estado[idx] = EST_CHAMAS;
                        proximo_tempo[idx]  = (unsigned char)TEMPO_QUEIMA[cobertura[idx]];
                        est->em_chamas++;
                        est->ignicoes++;
                    } else {
                        proximo_estado[idx] = EST_INTACTA;
                        proximo_tempo[idx]  = 0;
                        est->intactas++;
                    }
                    break;
                }

                case EST_CHAMAS: {
                    int novo_tempo = (int)tempo_atual[idx] - 1;
                    if (novo_tempo <= 0) {
                        proximo_estado[idx] = EST_QUEIMADA;
                        proximo_tempo[idx]  = 0;
                        est->queimadas++;
                    } else {
                        proximo_estado[idx] = EST_CHAMAS;
                        proximo_tempo[idx]  = (unsigned char)novo_tempo;
                        est->em_chamas++;
                    }
                    break;
                }

                case EST_QUEIMADA:
                    proximo_estado[idx] = EST_QUEIMADA;
                    proximo_tempo[idx]  = 0;
                    est->queimadas++;
                    break;

                case EST_CONTENCAO:
                    proximo_estado[idx] = EST_CONTENCAO;
                    proximo_tempo[idx]  = 0;
                    est->contencao++;
                    break;
            }
        }
    }
}

int main(int argc, char *argv[])
{
    FILE *fp;
    int L, C, P, T, limiar;
    unsigned int seed;
    int vento_linha, vento_coluna, intensidade;
    int F, Z;
    unsigned int seed_inicial = 0;
    int max_l = 0, max_c = 0;
    long long total, idx, comb_iniciais = 0;

    unsigned char *cobertura, *umidade, *estado, *tempo;
    unsigned char *proximo_estado, *proximo_tempo;
    int *ativacao;
    int *foco_linha, *foco_coluna;

    Estatisticas est;
    int passos = 0, p;
    int pico_passo = -1;
    long long pico_qtd = 0, total_ignicoes = 0;
    unsigned long long checksum = 0;
    double percentual_queimado = 0.0, percentual_protegido = 0.0;
    double t_inicio, t_fim, tempo_nucleo;

// visualizacao opcional: ativada por VISUALIZAR no ambiente
    carregar_visualizar();  

    if (visualizar) {
        if (argc < 2 || argc > 4)
            erro("uso: ./fire_seq entrada.txt [max_linhas_impressas] [max_colunas_impressas]");

        if (argc >= 3) max_l = atoi(argv[2]);
        if (argc >= 4) max_c = atoi(argv[3]);
    } else {
        // o enunciado pede um unico argumento: o arquivo de entrada
        if (argc != 2)
            erro("uso: ./fire_seq entrada.txt");
    }

    fp = fopen(argv[1], "r");
    if (fp == NULL)
        erro("nao foi possivel abrir o arquivo de entrada");

    // cabecalho da entrada
    le_config_geral(fp, &L, &C, &P, &T, &seed, &limiar);
    if (visualizar)
        seed_inicial = seed;
    le_vento(fp, &vento_linha, &vento_coluna, &intensidade);
    le_quantidades(fp, &F, &Z);

    //alocacao 
    total = (long long)L * C;
    cobertura = malloc((size_t)total * sizeof(unsigned char));
    umidade = malloc((size_t)total * sizeof(unsigned char));
    estado = malloc((size_t)total * sizeof(unsigned char));
    tempo = malloc((size_t)total * sizeof(unsigned char));
    proximo_estado = malloc((size_t)total * sizeof(unsigned char));
    proximo_tempo = malloc((size_t)total * sizeof(unsigned char));
    ativacao = malloc((size_t)total * sizeof(int));
    foco_linha = malloc((size_t)(F==0 ? 1 : F) * sizeof(int)); // linha do foco i
    foco_coluna = malloc((size_t)(F==0 ? 1 : F) * sizeof(int)); // coluna do foco i
    if (!cobertura || !umidade || !estado || !tempo || !proximo_estado || !proximo_tempo ||
        !ativacao || !foco_linha || !foco_coluna)
        erro("falha na alocacao de memoria");

    //criação da matriz
    for (idx = 0; idx < total; idx++) {
        int valor = (int)(rand_r(&seed) % 100);
        int cob;
        if (valor <= 9){
            cob = COB_AGUA;
        }
        else if (valor <= 19){
            cob = COB_SOLO;
        }
        else if (valor <= 54){
            cob = COB_RASTEIRA;
        }
        else {
            cob = COB_FLORESTA;
        }

        cobertura[idx] = (unsigned char)cob;
        umidade[idx]= (unsigned char)(rand_r(&seed) % 101);

        // agua e solo nao queimam; o resto comeca intacto 
        estado[idx] = (unsigned char)((cob == COB_RASTEIRA || cob == COB_FLORESTA)
                                      ? EST_INTACTA : EST_NAO_COMB);
        tempo[idx] = 0;
        ativacao[idx] = -1;
        if (cob == COB_RASTEIRA || cob == COB_FLORESTA) comb_iniciais++;
    }

    //focos 
    le_focos(fp, F, L, C, cobertura, estado, tempo, foco_linha, foco_coluna);

    // mapa de ativacao das zonas 
    le_zonas(fp, Z, L, C, P, ativacao);

    fclose(fp);

    if (visualizar) {
        // estado inicial: matriz e fatores
        imprime_matriz("MATRIZ INICIAL", L, C, max_l, max_c, cobertura, umidade, estado, tempo, ativacao);
        imprime_legenda();
        imprime_fatores(L, C, P, T, seed_inicial, limiar, vento_linha, vento_coluna,
                        intensidade, F, Z, comb_iniciais);
    }

    // nucleo cronometrado: parada, zonas, propagacao, estatisticas e troca
    t_inicio = omp_get_wtime();
    calcula_primeiro_estado(estado, total, &est);

    //se nao tem fogo depois da inicializacao, nao roda passo nenhum
    if (est.em_chamas > 0) {
        for (p = 0; p < P; p++) {
            unsigned char *aux;

            executa_passo(p, L, C, limiar, vento_linha, vento_coluna, intensidade, cobertura, umidade, estado, tempo, proximo_estado, proximo_tempo, ativacao, &est);

            passos++;
            total_ignicoes += est.ignicoes;

            // empate fica com o primeiro passo
            if (est.ignicoes > pico_qtd) {
                pico_qtd   = est.ignicoes;
                pico_passo = p;
            }

            // troca das matrizes
            aux = estado;
            estado = proximo_estado;
            proximo_estado = aux;
            aux = tempo;
            tempo  = proximo_tempo;
            proximo_tempo  = aux;

            // condicao de parada
            if (est.em_chamas == 0) break;
        }
    }
    t_fim = omp_get_wtime();
    tempo_nucleo = t_fim - t_inicio;

    // resultados
    if (comb_iniciais > 0) {
        percentual_queimado  = 100.0 * (double)(est.queimadas + est.em_chamas) / (double)comb_iniciais;
        percentual_protegido = 100.0 * (double)est.contencao / (double)comb_iniciais;
    }

    for (idx = 0; idx < total; idx++) {
        checksum = checksum * 31ULL + (unsigned long long)estado[idx];
        checksum = checksum * 31ULL + (unsigned long long)tempo[idx];
    }

    if (visualizar) {
        printf("\n");
        imprime_matriz("MATRIZ FINAL", L, C, max_l, max_c, cobertura, umidade, estado, tempo, ativacao);
        printf("\n");
    }

    // saida: exatamente as 12 linhas do enunciado
    printf("passos: %d\n", passos);
    printf("nao_combustiveis: %lld\n", est.nao_combustiveis);
    printf("intactas: %lld\n", est.intactas);
    printf("em_chamas: %lld\n", est.em_chamas);
    printf("queimadas: %lld\n", est.queimadas);
    printf("contencao: %lld\n", est.contencao);
    printf("total_ignicoes: %lld\n", total_ignicoes);
    if (pico_qtd > 0){
        printf("pico_ignicoes: %d %lld\n", pico_passo, pico_qtd);
    } else {
        printf("pico_ignicoes: -1 0\n");
    }
    printf("percentual_queimado: %.2f\n", percentual_queimado);
    printf("percentual_protegido: %.2f\n", percentual_protegido);
    printf("checksum: %llu\n", checksum);
    printf("tempo: %.6f\n", tempo_nucleo);

    free(cobertura);
    free(umidade);
    free(estado);
    free(tempo);
    free(proximo_estado);
    free(proximo_tempo);
    free(ativacao);
    free(foco_linha);
    free(foco_coluna);
    
    return 0;
}
