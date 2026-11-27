#!/usr/bin/env bash
# Acha um no do cluster LASDPC que esteja respondendo, envia esta pasta para
# ~/Trabalho2_CAD nele e abre uma sessao ssh.
#
# Uso:  ./cluster.sh                (pergunta usuario e senha)
#       CLUSTER_USER=ssc903-tX-gYY ./cluster.sh
#       ./cluster.sh traz            (copia ~/Trabalho2_CAD/resultados de volta)
#
# A senha NUNCA fica no arquivo (o repositorio e publico): vem de
# CLUSTER_PASS ou e digitada na hora. Precisa do sshpass (sudo apt install sshpass).
set -u

HOST="andromeda.lasdpc.icmc.usp.br"
DESTINO="Trabalho2_CAD"
PASTA_LOCAL="$(cd "$(dirname "$0")" && pwd)"
PORTAS=(2210 2220 2230 2240 2250 2260 2270 2280 2290 22100 22130)
NOS=(hal01 hal02 hal03 hal04 hal05 hal06 hal07 hal08 hal09 hal10 hal13)

command -v sshpass >/dev/null 2>&1 || { echo "Erro: instale o sshpass (sudo apt install sshpass)"; exit 1; }

USUARIO=${CLUSTER_USER:-}
[ -z "$USUARIO" ] && read -rp "usuario (ssc903-tX-gYY): " USUARIO
if [ -z "${CLUSTER_PASS:-}" ]; then
    read -rsp "senha do grupo: " CLUSTER_PASS; echo
fi
export SSHPASS="$CLUSTER_PASS"   # sshpass -e le daqui, sem a senha aparecer no ps
SSH_OPTS="-o ConnectTimeout=5 -o StrictHostKeyChecking=accept-new"

PORTA_OK=""
for i in "${!PORTAS[@]}"; do
    echo "testando ${NOS[$i]} (porta ${PORTAS[$i]})..."
    if sshpass -e ssh $SSH_OPTS -p "${PORTAS[$i]}" "$USUARIO@$HOST" "echo conectado em \$(hostname)" 2>/dev/null; then
        PORTA_OK="${PORTAS[$i]}"; NO_OK="${NOS[$i]}"; break
    fi
done
[ -z "$PORTA_OK" ] && { echo "nenhum no respondeu. Confira usuario/senha."; exit 1; }
echo "==> usando $NO_OK (porta $PORTA_OK)"

if [ "${1:-}" = "traz" ]; then
    rsync -avz -e "sshpass -e ssh $SSH_OPTS -p $PORTA_OK" \
        "$USUARIO@$HOST:~/$DESTINO/resultados/" "$PASTA_LOCAL/resultados/"
    exit $?
fi

echo "==> enviando $PASTA_LOCAL para ~/$DESTINO ..."
rsync -avz --exclude .git --exclude resultados --exclude fire_mpi_omp --exclude fire_seq \
    -e "sshpass -e ssh $SSH_OPTS -p $PORTA_OK" "$PASTA_LOCAL/" "$USUARIO@$HOST:~/$DESTINO/"

echo "==> abrindo sessao em $NO_OK (para sair: exit)"
sshpass -e ssh $SSH_OPTS -p "$PORTA_OK" -t "$USUARIO@$HOST" "cd ~/$DESTINO && exec bash -l"
