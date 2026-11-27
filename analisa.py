#!/usr/bin/env python3
# Estatisticas, graficos e tabelas LaTeX a partir do CSV do testes/bench.sh
# uso: python3 analisa.py [resultados/bench.csv] [pasta_saida]
#
# - confere se o checksum de cada entrada e o mesmo em todas as execucoes
# - media, desvio, CV e IC 95% (t de Student) de cada configuracao (NP, T)
# - speedup e eficiencia de duas formas:
#     relativo: fire_mpi_omp com NP=1,T=1 / fire_mpi_omp com NP,T
#     real:     fire_seq (Trab1)          / fire_mpi_omp com NP,T
#   eficiencia = speedup / (NP*T)
# - figuras fig1_tempo, fig2_speedup, fig3_eficiencia (pdf e png) e tabelas.tex
import csv, sys, os, math, statistics as st
from collections import defaultdict

ARQ = sys.argv[1] if len(sys.argv) > 1 else "resultados/bench.csv"
OUT = sys.argv[2] if len(sys.argv) > 2 else (os.path.dirname(ARQ) or ".")
os.makedirs(OUT, exist_ok=True)

# t de Student bicaudal 95% por graus de liberdade
T_975 = {1: 12.706, 2: 4.303, 3: 3.182, 4: 2.776, 5: 2.571, 6: 2.447, 7: 2.365, 8: 2.306,
         9: 2.262, 10: 2.228, 11: 2.201, 12: 2.179, 13: 2.160, 14: 2.145, 15: 2.131,
         19: 2.093, 29: 2.045}

def t975(gl):
    return T_975.get(gl, 1.96 if gl > 29 else T_975[max(k for k in T_975 if k <= gl)])

def resumo(v):
    m = st.mean(v)
    s = st.stdev(v) if len(v) > 1 else 0.0
    ic = t975(len(v) - 1) * s / math.sqrt(len(v)) if len(v) > 1 else 0.0
    return dict(n=len(v), media=m, desvio=s, cv=100 * s / m if m else 0.0, ic=ic)

def nome_curto(e):
    return e.replace("entrada_carga_", "").replace("entrada_", "")

# ---------------- leitura ----------------
tempos = defaultdict(list)          # (entrada, np, T) -> [tempo]
checks = defaultdict(set)           # entrada -> {checksum}
for r in csv.DictReader(open(ARQ)):
    e = nome_curto(r["entrada"])
    tempos[(e, int(r["np"]), int(r["threads"]))].append(float(r["tempo"]))
    checks[e].add(r["checksum"])

ORDEM = ["minuscula", "pequena", "media", "grande"]
entradas = sorted({k[0] for k in tempos}, key=lambda e: (ORDEM.index(e) if e in ORDEM else 99, e))
NPS = sorted({k[1] for k in tempos if k[1] > 0})
TS = sorted({k[2] for k in tempos if k[2] > 0})
R = {k: resumo(v) for k, v in tempos.items()}
M = {k: v["media"] for k, v in R.items()}

print("== checksum (deve ser unico por entrada, incluindo o sequencial)")
for e in entradas:
    c = checks[e]
    print(f"  {e:10} {'OK' if len(c) == 1 else 'DIVERGENTE ' + str(sorted(c))}")

def sp_rel(e, np_, t):
    base = M.get((e, 1, 1))
    return base / M[(e, np_, t)] if base and (e, np_, t) in M else None

def sp_real(e, np_, t):
    base = M.get((e, 0, 0))
    return base / M[(e, np_, t)] if base and (e, np_, t) in M else None

print("\n== tempos (s)")
print(f"{'entrada':10} {'NP':>3} {'T':>3} {'n':>3} {'media':>10} {'desvio':>9} {'CV%':>6} {'IC95 +-':>9} "
      f"{'Sp_rel':>7} {'Ef_rel':>7} {'Sp_real':>8} {'Ef_real':>8}")
for e in entradas:
    for k in sorted(k for k in R if k[0] == e):
        _, np_, t = k
        x = R[k]
        lin = f"{e:10} {np_:>3} {t:>3} {x['n']:>3} {x['media']:10.6f} {x['desvio']:9.6f} {x['cv']:6.2f} {x['ic']:9.6f}"
        if np_ > 0:
            sr, sq = sp_rel(e, np_, t), sp_real(e, np_, t)
            p = np_ * t
            lin += f" {sr:7.2f} {100 * sr / p:6.1f}%" if sr else f" {'-':>7} {'-':>7}"
            lin += f" {sq:8.2f} {100 * sq / p:7.1f}%" if sq else f" {'-':>8} {'-':>8}"
        else:
            lin += "   (sequencial)"
        print(lin)

# ---------------- tabelas LaTeX ----------------
def br(x, d):
    return f"{x:.{d}f}".replace(".", ",")

NOME = {"minuscula": "Minúscula", "pequena": "Pequena", "media": "Média", "grande": "Grande"}
tex = []
for e in entradas:
    tex.append(f"% {NOME.get(e, e)}: tempo medio (desvio), speedup e eficiencia")
    tex.append(r"\begin{table}[H]" "\n" r"\centering")
    tex.append(f"\\caption{{Carga {NOME.get(e, e).lower()}: tempo médio de {R[next(k for k in R if k[0] == e)]['n']} execuções, "
               r"speedup e eficiência (relativos a NP=1, T=1 e ao sequencial).}")
    tex.append(r"\begin{tabular}{|c|c|r|r|r|r|r|}" "\n" r"\hline")
    tex.append(r"\textbf{NP} & \textbf{T} & \textbf{Tempo (s)} & \textbf{Sp rel.} & \textbf{Ef rel.} & "
               r"\textbf{Sp real} & \textbf{Ef real} \\" "\n" r"\hline")
    if (e, 0, 0) in R:
        x = R[(e, 0, 0)]
        tex.append(f"\\multicolumn{{2}}{{|c|}}{{sequencial}} & {br(x['media'], 4)} ({br(x['desvio'], 4)}) & -- & -- & 1,00 & -- \\\\ \\hline")
    for np_ in NPS:
        for t in TS:
            if (e, np_, t) not in R:
                continue
            x = R[(e, np_, t)]
            sr, sq = sp_rel(e, np_, t), sp_real(e, np_, t)
            p = np_ * t
            c_sr = f"{br(sr, 2)} & {br(100 * sr / p, 1)}\\%" if sr else "-- & --"
            c_sq = f"{br(sq, 2)} & {br(100 * sq / p, 1)}\\%" if sq else "-- & --"
            tex.append(f"{np_} & {t} & {br(x['media'], 4)} ({br(x['desvio'], 4)}) & {c_sr} & {c_sq} \\\\")
        tex.append(r"\hline")
    tex.append(r"\end{tabular}" "\n" r"\end{table}" "\n")
open(os.path.join(OUT, "tabelas.tex"), "w").write("\n".join(tex))
print(f"\ntabelas LaTeX em {os.path.join(OUT, 'tabelas.tex')}")

# ---------------- figuras ----------------
try:
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
except ImportError:
    print("matplotlib nao instalado: figuras nao geradas (pip install matplotlib)")
    sys.exit(0)

# mesma paleta/estilo do Trab1; marcador e traco diferentes por serie
CORES = ["#2a78d6", "#eb6834", "#1baf7a", "#8a5cd6", "#c9a227"]
MARC = ["o", "s", "^", "D", "v"]
TRACO = ["-", "-", "--", "-.", ":"]
INK2, MUTED, GRID, BASE = "#52514e", "#898781", "#e1e0d9", "#c3c2b7"
plt.rcParams.update({
    "font.size": 9, "axes.edgecolor": BASE, "axes.labelcolor": INK2,
    "xtick.color": MUTED, "ytick.color": MUTED, "axes.titlesize": 10,
    "axes.titlecolor": "#0b0b0b", "legend.frameon": False,
    "axes.spines.top": False, "axes.spines.right": False,
})

def figura(nome, fy, ylabel, logy=False, ideal=None, err=None):
    n = len(entradas)
    fig, axs = plt.subplots(1, n, figsize=(3.4 * n, 3.4), squeeze=False)
    axs = axs[0]
    fig.subplots_adjust(left=0.07, right=0.99, top=0.9, bottom=0.27, wspace=0.28)
    for ax, e in zip(axs, entradas):
        ax.set_xscale("log", base=2)
        ax.set_xticks(NPS); ax.set_xticklabels([str(p) for p in NPS])
        ax.set_xlabel("Processos MPI (NP)")
        ax.grid(True, color=GRID, lw=0.6); ax.set_axisbelow(True)
        for i, t in enumerate(TS):
            xs = [p for p in NPS if (e, p, t) in M]
            ys = [fy(e, p, t) for p in xs]
            if not xs or any(y is None for y in ys):
                continue
            es = [err(e, p, t) for p in xs] if err else None
            if ideal is not None:
                ax.plot(xs, [ideal(p, t) for p in xs], color=CORES[i % 5], lw=0.8, ls=":", alpha=0.6)
            ax.errorbar(xs, ys, yerr=es, color=CORES[i % 5], marker=MARC[i % 5], ls=TRACO[i % 5],
                        lw=1.6, ms=5.5, capsize=2.5, elinewidth=0.8,
                        markeredgecolor="white", markeredgewidth=0.8, label=f"T = {t}")
        if logy:
            ax.set_yscale("log")
        ax.set_title(f"Carga {NOME.get(e, e).lower()}"); ax.set_ylabel(ylabel)
    h, l = axs[0].get_legend_handles_labels()
    if ideal is not None:
        h.append(plt.Line2D([], [], color=MUTED, ls=":")); l.append("ideal (NP·T)")
    fig.legend(h, l, loc="lower center", ncol=len(l), fontsize=8.5, bbox_to_anchor=(0.5, 0.0))
    for ext in ("pdf", "png"):
        fig.savefig(os.path.join(OUT, f"{nome}.{ext}"), dpi=200)
    plt.close(fig)

def sp_err(e, p, t):  # incerteza do speedup relativo (propagacao dos CVs)
    s = sp_rel(e, p, t)
    return s * math.hypot(R[(e, 1, 1)]["cv"], R[(e, p, t)]["cv"]) / 100 if s else 0

figura("fig1_tempo", lambda e, p, t: M[(e, p, t)], "Tempo médio (s)", logy=True,
       err=lambda e, p, t: R[(e, p, t)]["desvio"])
figura("fig2_speedup", sp_rel, "Speedup (vs. NP=1, T=1)", ideal=lambda p, t: p * t, err=sp_err)
figura("fig3_eficiencia", lambda e, p, t: 100 * sp_rel(e, p, t) / (p * t), "Eficiência (%)",
       ideal=lambda p, t: 100, err=lambda e, p, t: 100 * sp_err(e, p, t) / (p * t))
print(f"figuras em {OUT}/fig1_tempo, fig2_speedup, fig3_eficiencia (.pdf/.png)")
