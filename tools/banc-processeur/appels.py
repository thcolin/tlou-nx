#!/usr/bin/env python3
"""Fait passer les arguments et les résultats du code traduit dans les registres de l'ARM.

Usage : appels.py <code traduit> <sortie> [--preuve]   après traduire.py, sur tous les fichiers à la fois

Dans OlympusPort une fonction reçoit tout par X64Ctx : l'appelant écrit chaque registre x86 en mémoire, l'appelée le
relit. Ici f_0x... garde cette forme pour les appels indirects, et délègue à g_0x..., qui prend rsp et les registres
d'arguments en paramètres et rend rax (et rdx) ou xmm0. Règles, toutes tirées de la convention d'appel System V que le
compilateur du jeu suit :
  - rdi, rsi, rdx, rcx, r8, r9, rax et xmm0-7 portent des arguments ; rax, rdx, xmm0 et xmm1 des résultats ;
  - les autres registres sauvés par l'appelant et les drapeaux ne survivent pas à un appel ; rsp revient à +8 ;
  - rbx, rbp et r12-r15 sont rendus intacts : leur valeur d'entrée ne sert qu'à être sauvée, elle n'est plus écrite.
L'adresse de retour n'est plus écrite sur la pile du jeu, sauf par une fonction qui lit la sienne, et les compteurs de préemption d'OlympusPort (coroutines de
God of War III) disparaissent, ceux des boucles compris : The Last of Us a ses propres fibres et de vrais threads, et
ses attentes actives passent par PAUSE, le seul point que PS4Recomp surveille.
--preuve : garde l'adresse de retour et écrit une marque à la place de chaque registre sauvé. Le banc change la marque et
écarte les octets qui la suivent : ce qui reste doit être identique à la version d'OlympusPort.
Une fonction qui lit le contexte autrement, ou dans laquelle on entre par un saut, garde l'ancienne forme.
"""
import collections, re, sys
from pathlib import Path

GPR = ['rax', 'rcx', 'rdx', 'rbx', 'rsp', 'rbp', 'rsi', 'rdi', 'r8', 'r9', 'r10', 'r11', 'r12', 'r13', 'r14', 'r15']
DRAPEAUX = ['cf', 'pf', 'af', 'zf', 'sf', 'of', 'df']
ARG_G = ['rdi', 'rsi', 'rdx', 'rcx', 'r8', 'r9']
ARG_V = [f'V{i}' for i in range(8)]
ARGS = set(ARG_G) | set(ARG_V) | {'rax'}
PRESERVES = {'rbx', 'rbp', 'r12', 'r13', 'r14', 'r15'}
RESULTATS = {'rax', 'rdx', 'V0', 'V1'}
CHAMP = '|'.join(GPR + DRAPEAUX)

DEF = re.compile(r'^(static inline __attribute__\(\(always_inline\)\) )?void (fi?)_(0x[0-9a-f]+)\(X64Ctx \*ctx\) \{\n(.*?)^\}\n', re.M | re.S)
PRO = re.compile(r'^    (?:uint64_t|uint8_t|xv128) (?:[RF]_(\w+)|(V\d+)) = (?:ctx->\w+|xv_ctx_ld\(&ctx->vec\[\d+\]\));$')
ECR = r'(?:ctx->(?:' + CHAMP + r') = [RF]_\w+; ?|xv_ctx_st\(&ctx->vec\[\d+\], V\d+\); ?)'
LEC = r'(?:[RF]_\w+ = ctx->(?:' + CHAMP + r'); ?|V\d+ = xv_ctx_ld\(&ctx->vec\[\d+\]\); ?)'
CIBLE = r'(?:X64_CALL_DIRECT\(ctx, (?P<d>0x[0-9a-f]+)ULL, f_0x[0-9a-f]+\)|fi_(?P<i>0x[0-9a-f]+)\(ctx\)|x64_dispatch\(ctx, (?P<x>(?:[^();]|\((?:[^();]|\((?:[^();]|\([^();]*\))*\))*\))*)\)|x64_unimpl\(ctx, (?P<u>[^;]*?)\))'
APPEL = re.compile(r'\(\{ (?:X64_LEAF_TICK\(ctx\); )?(?P<pre>' + ECR + '*)' + CIBLE + r'; (?P<post>' + LEC + r'*)\}\);')
SAUT = re.compile(r'\{ (?:X64_LEAF_TICK\(ctx\); )?(?P<pre>' + ECR + '*)' + CIBLE + r'; return; \}')
RETOUR = re.compile(r'\{ (?P<pre>' + ECR + r'*)return; \}')
SPIN = re.compile(r'\{ spin_n = 0x1000; ' + ECR + r'*x64_spin_yield\(ctx\); ?' + LEC + r'*\}')
BOUCLE = re.compile(r'do \{ if \(__builtin_expect\(--spin_n == 0, 0\)\) \{[^\n]*?x64_spin_yield\(ctx\);[^\n]*?\} \} while \(0\);')
FIN = re.compile(r'^    (?:' + ECR + r')+$', re.M)
UN_ECR = re.compile(r'ctx->(\w+) = [RF]_\w+;|xv_ctx_st\(&ctx->vec\[(\d+)\], V\d+\);')
UN_LEC = re.compile(r'[RF]_\w+ = ctx->(\w+);|(V\d+) = xv_ctx_ld')
RESTE = re.compile(r'ctx->(?:' + CHAMP + r')\b|ctx->vec|xv_ctx_|x64_dispatch|x64_unimpl|X64_CALL|\bfi_|\breturn;')
ADRESSE_RETOUR = re.compile(r'^(\s*)R_rsp -= 8; \*\(uint64_t\*\)X64_HOTE\(R_rsp\) = IMG \+ 0x[0-9a-f]+ULL;$', re.M)
LIT_RETOUR = re.compile(r'(?<!= )\*\(uint64_t\*\)\(X64_ADDR\(R_rbp \+ 0x8ULL,|= \(uint64_t\)\(\*\(uint64_t\*\)\(X64_ADDR\(R_rbp \+ 0x8ULL,')
DEF_LIGNE = re.compile(r'^\S.*\(X64Ctx \*ctx.*\{$')
EMPILE = re.compile(r'^(\s*)\{ uint64_t v = R_(rbx|rbp|r12|r13|r14|r15); R_rsp -= 8; \*\(uint64_t\*\)X64_HOTE\(R_rsp\) = v; \}$')

champs = lambda t: {m[1] or f'V{m[2]}' for m in UN_ECR.finditer(t)}  # noqa: E731
lus = lambda t: {m[1] or m[2] for m in UN_LEC.finditer(t)}  # noqa: E731
local = lambda f: f if f[0] == 'V' else ('F_' if f in DRAPEAUX else 'R_') + f  # noqa: E731
lire = lambda f: f'xv_ctx_ld(&ctx->vec[{f[1:]}])' if f[0] == 'V' else f'ctx->{f}'  # noqa: E731
ecrire = lambda f, v: f'xv_ctx_st(&ctx->vec[{f[1:]}], {v}); ' if f[0] == 'V' else f'ctx->{f} = {v}; '  # noqa: E731
ordre = lambda s: sorted(s, key=lambda f: ((ARG_G + ['rax']).index(f) if f in ARG_G + ['rax'] else 50, f))  # noqa: E731


class F:
    pass


def ordinaire(corps):
    """Vrai si rbx, rbp et r12-r15 ne servent, à l'entrée, qu'à être empilés : une fonction entière, même atteinte par un
    saut, et non un morceau détaché qui continue avec les registres du sauteur."""
    vus = set()
    for l in corps.split('\n'):
        if PRO.match(l) or 'not read before written' in l:
            continue
        e = EMPILE.match(l)
        if e:
            vus.add(e[2])
            continue
        l = SAUT.sub('', RETOUR.sub('', SPIN.sub('', l)))
        if any(r not in vus for r in re.findall(r'R_(rbx|rbp|r12|r13|r14|r15)\b', l)):
            return False
        if 'goto ' in l and len(vus) == 0:
            break
    return True


def analyser(nom, corps):
    f = F()
    f.nom, f.corps, f.converti = nom, corps, 'registers promoted' in corps
    lignes = corps.split('\n')
    f.charge, f.locaux = set(), set(m[1] or m[2] for m in re.finditer(r'^    (?:uint64_t|uint8_t|xv128) (?:[RF]_(\w+)|(V\d+)) = ', corps, re.M))
    for l in lignes:
        m = PRO.match(l)
        if m:
            f.charge.add(m[1] or m[2])
    f.appels = []  # (cible directe ou None, champs écrits avant)
    for r in (APPEL, SAUT):
        for m in r.finditer(corps):
            f.appels.append((m['d'] or m['i'], champs(m['pre'])))
    f.retours = set()
    for m in RETOUR.finditer(corps):
        f.retours |= champs(m['pre'])
    reste = corps
    for r in (APPEL, SAUT, RETOUR, SPIN, FIN):
        reste = r.sub('', reste)
    reste = '\n'.join(l for l in reste.split('\n') if not PRO.match(l))
    f.pourquoi = '' if f.converti else 'registres dans le contexte'
    m = RESTE.search(reste)
    if m and f.converti:
        f.converti, f.pourquoi = False, 'lit ' + m[0]
    f.fin = lignes[-2] if len(lignes) > 1 and FIN.fullmatch(lignes[-2]) else ''
    f.retours |= champs(f.fin)
    f.ordinaire = ordinaire(corps)
    if f.ordinaire:
        f.retours -= PRESERVES
    # un résultat que la fonction ne fait que relayer : l'appelée l'a laissé dans le contexte, aucun retour ne l'écrit
    f.relayes = (RESULTATS & f.locaux) - f.retours if f.appels else set()
    f.retours |= f.relayes
    if f.retours & PRESERVES:
        f.converti, f.pourquoi = False, f.pourquoi or 'rend rbx, rbp ou r12-r15'
    return f


AFF = re.compile(r'^\s*(?:[RF]_(\w+)|(V\d+)) = ')
ETI = re.compile(r'^(L_0x[0-9a-f]+):')
ALLER = re.compile(r'goto (L_0x[0-9a-f]+);')


def definis(corps):
    """Par ligne d'appel : les registres d'arguments qui peuvent tenir une valeur voulue (écrits depuis l'entrée ou le
    dernier appel). Les autres ne portent que des restes."""
    L = corps.split('\n')
    unites, cur = [(None, [])], None
    for i, l in enumerate(L):
        m = ETI.match(l)
        if m:
            unites.append((m[1], []))
        else:
            unites[-1][1].append(i)
    index = {n: k for k, (n, _) in enumerate(unites)}
    entree = [None] * len(unites)
    entree[0] = frozenset(ARGS)
    file, vu = [0], {}
    while file:
        k = file.pop()
        s = set(entree[k])
        fini = False
        for i in unites[k][1]:
            l = L[i]
            a = APPEL.search(l)
            for t in ALLER.findall(l):
                propager(index[t], s, entree, file)
            if a:
                vu[i] = vu.get(i, set()) | s
                s = {'rax', 'rdx', 'V0', 'V1'}
                continue
            if SAUT.search(l):
                vu[i] = vu.get(i, set()) | s
            for m in re.finditer(r'(?:[RF]_(\w+)|\b(V\d+)) = ', l):
                x = m[1] or m[2]
                if x in ARGS:
                    s.add(x)
            t = l.strip()
            if t.startswith('goto ') or t.startswith('{') and t.endswith('return; }'):
                fini = True
                break
        if not fini and k + 1 < len(unites):
            propager(k + 1, s, entree, file)
    return vu


def propager(k, s, entree, file):
    n = frozenset(s) | (entree[k] or frozenset())
    if n != entree[k]:
        entree[k] = n
        file.append(k)


ECRIT_MEM = re.compile(r'^\s*(?:\{ )?(?:[^=]*; )?\*\(\w+ ?\*\)(?:\(uintptr_t\))?\(?X64_(?:ADDR|HOTE)\(')
AGIT = ('xv_st(', 'memcpy', 'memset', 'memmove', '__atomic_', 'x64_cas', '(ctx', '= v;')


def attentes(t, st):
    """Le compilateur ignore que d'autres fils changent la mémoire : d'une boucle qui ne fait que lire, il sort la lecture, et
    un verrou du jeu attendu sans PAUSE ne finit jamais. Une telle boucle relit à chaque tour (X64_RELIRE) ; si ses
    adresses ne changent pas, c'est une attente, et elle passe la main comme sur PAUSE (X64_ATTENDRE)."""
    L, place = t.split('\n'), {}
    for i, l in enumerate(L):
        m = ETI.match(l)
        if m:
            place[m[1]] = i
        elif DEF_LIGNE.match(l):
            place = {}
        if 'x64_spin_yield' not in l:
            # retour en arrière d'une boucle qui contient un appel : le chemin sans appel peut attendre lui aussi
            if 'goto L_' in l:
                L[i] = ALLER.sub(lambda m: ('X64_RELIRE(); ' if m[1] in place else '') + m[0], l)
                if L[i] != l and re.match(r'\s*(if \(.*\)|else) X64_RELIRE\(\); goto L_0x[0-9a-f]+;$', L[i]):
                    L[i] = re.sub(r'X64_RELIRE\(\); (goto L_0x[0-9a-f]+;)$', r'{ X64_RELIRE(); \1 }', L[i])
            continue
        cible = ALLER.search(l)
        d = place.get(cible[1]) if cible else None
        r = ''
        if d is not None and i - d > 1500:  # trop long pour une attente : une barrière du compilateur ne coûte rien
            r = 'X64_RELIRE(); '
        elif d is not None:
            corps = L[d:i]
            if not any(any(x in c for x in AGIT) or ECRIT_MEM.match(c) for c in corps):
                ecrits, lus = set(), []
                for c in corps:
                    ecrits |= {m[1] for m in re.finditer(r'(R_\w+) = ', c)}
                    if 'X64_ADDR(' in c:
                        lus += [set(re.findall(r'R_\w+', c[m.start():c.find(', 0x', m.start())])) for m in re.finditer(r'X64_ADDR\(', c)]
                attente = bool(lus) and not any(x & ecrits for x in lus)
                # aucune lecture, aucun appel : le jeu s'arrête là exprès, après une assertion
                r = 'X64_ATTENDRE(ctx); ' if attente else 'X64_RELIRE(); ' if lus else 'X64_FIGE(); '
                st['attentes' if attente else 'boucles de lecture' if lus else 'boucles sans lecture'] += 1
            else:
                r = 'X64_RELIRE(); '
        L[i] = BOUCLE.sub(r, l)
    return '\n'.join(L)


def main():
    entree, sortie = Path(sys.argv[1]), Path(sys.argv[2])
    preuve = '--preuve' in sys.argv
    textes = {p: p.read_text() for p in sorted(entree.iterdir())}
    fns = {}
    for p, t in textes.items():
        if not p.name.startswith('game_') or p.suffix != '.c':
            continue
        for m in DEF.finditer(t):
            if m[2] == 'f' or 'i' + m[3] not in fns:
                fns[('i' if m[2] == 'fi' else '') + m[3]] = analyser(m[3], m[4])
    # entrées par un saut : le sauteur donne ses propres registres
    for f in list(fns.values()):
        for m in SAUT.finditer(f.corps):
            if m['d'] and m['d'] in fns and champs(m['pre']) & PRESERVES and not fns[m['d']].ordinaire:
                fns[m['d']].converti = False
    for n, f in fns.items():
        f.params = [x for x in ordre(f.charge & (set(ARG_G) | set(ARG_V)))] if f.converti else []
        f.valeur = ('double' if 'rdx' in f.retours else 'rax') if 'rax' in f.retours else 'V0' if 'V0' in f.retours else ''
        f.valeur = f.valeur if f.converti else ''
        f.rendus = {'double': {'rax', 'rdx'}, 'rax': {'rax'}, 'V0': {'V0'}, '': set()}[f.valeur]
    # ce qu'une fonction peut lire de ce que son appelant laisse, appelées comprises
    lit = {n: f.charge & ARGS if f.converti else set(ARGS) for n, f in fns.items()}
    change = True
    while change:
        change = False
        for n, f in fns.items():
            s = set(lit[n])
            for c, pre in f.appels:
                s |= (lit.get(c, ARGS) if c else ARGS) - pre
            if s != lit[n]:
                lit[n] = s
                change = True
    st = collections.Counter()
    TYPE = {'double': 'X64Paire', 'rax': 'uint64_t', 'V0': 'xv128', '': 'void'}

    def signature(f):
        return f'{TYPE[f.valeur]} g_{f.nom}(X64Ctx *ctx, uint64_t R_rsp' + ''.join(f", {'xv128' if x[0] == 'V' else 'uint64_t'} {local(x)}" for x in f.params) + ')'

    def rendre(f, dispo=None):
        """Le « return » de f : valeurs prises dans dispo (ou les locaux qu'elle écrivait à ses retours)."""
        v = lambda x: (dispo or {}).get(x) or (local(x) if dispo is None else lire(x))  # noqa: E731
        return {'double': f"return (X64Paire){{{v('rax')}, {v('rdx')}}};", 'rax': f"return {v('rax')};", 'V0': f"return {v('V0')};", '': 'return;'}[f.valeur]

    def corps_neuf(f):
        L = f.corps.split('\n')
        vu = definis(f.corps)

        def appel(l, i, m, saut):
            c = m['d'] or m['i']
            g = fns.get(('i' if m['i'] else '') + c) if c else None
            pre, bons = champs(m['pre']), vu.get(i, set(ARGS))
            besoin = lit[('i' if m['i'] else '') + c] if g else set(ARGS)
            params = g.params if g else []
            o = ''
            for x in ordre(besoin - set(params)):
                if x not in bons:
                    continue
                if x in pre or x in f.params:
                    o += ecrire(x, local(x))
            conv = g and g.converti
            if conv:
                st['directs'] += 1
                a = ''.join(', ' + ('0' if x[0] != 'V' else '(xv128){0}') if x not in bons else
                            f', {local(x)}' if x in pre or x in f.params else f', {lire(x)}' for x in params)
                e = f"{'gi' if m['i'] else 'g'}_{c}(ctx, R_rsp{a})"
                o += {'double': f'const X64Paire r_ = {e}; ', 'rax': f'const uint64_t r_ = {e}; ', 'V0': f'const xv128 r_ = {e}; ', '': e + '; '}[g.valeur]
                val = {'double': {'rax': 'r_.a', 'rdx': 'r_.d'}, 'rax': {'rax': 'r_'}, 'V0': {'V0': 'r_'}, '': {}}[g.valeur]
            else:
                st['par le contexte'] += 1
                o += 'ctx->rsp = R_rsp; '
                if saut and pre & PRESERVES:
                    o += ''.join(ecrire(x, local(x)) for x in sorted(pre & PRESERVES))
                o += (f"x64_dispatch(ctx, {m['x']}); " if m['x'] else f"x64_unimpl(ctx, {m['u']}); " if m['u'] else
                      f'fi_{c}(ctx); ' if m['i'] else f'f_{c}(ctx); ')
                val = {}
            if saut:
                # les résultats de la cible deviennent les nôtres
                for x, v in val.items():
                    if x not in f.rendus:
                        o += ecrire(x, v)
                return '{ ' + o + rendre(f, val) + ' }'
            post = lus(m['post']) | f.relayes
            for x in sorted(RESULTATS):
                if x in post:
                    o += f'{local(x)} = {val.get(x) or lire(x)}; '
                elif x in val and x not in f.retours:
                    o += ecrire(x, val[x])  # rendu tel quel à notre appelant
            return '({ ' + o + 'R_rsp += 8; });'

        entree = True
        ecrits = set()
        for i, l in enumerate(L):
            m = PRO.match(l)
            if m:
                x = m[1] or m[2]
                if x == 'rsp' or x in f.params:
                    L[i] = ''
                elif x != 'rax':
                    L[i] = re.sub(r' = .*', ' = {0};' if x[0] == 'V' else ' = 0;', l)
                continue
            if 'ctx->image_base' in l or 'not read before written' in l:
                continue
            a = APPEL.search(l)
            if a:
                L[i] = l[:a.start()] + appel(l, i, a, False) + l[a.end():]
                entree = False
                continue
            a = SAUT.search(l)
            if a:
                L[i] = l[:a.start()] + appel(l, i, a, True) + l[a.end():]
                entree = False
                continue
            if SPIN.search(l):
                L[i] = SPIN.sub('{ spin_n = 0x1000; x64_spin_yield(ctx); }', l)
            a = RETOUR.search(L[i])
            if a:
                L[i] = L[i][:a.start()] + '{ ' + ''.join(ecrire(x, local(x)) for x in sorted((champs(a['pre']) | f.relayes) - PRESERVES) if x != 'rsp' and x not in f.rendus) + rendre(f, {x: local(x) if x in f.locaux else '0' for x in f.rendus}) + ' }' + L[i][a.end():]
                continue
            e = EMPILE.match(l)
            if e and entree and e[2] not in ecrits:
                L[i] = e[1] + ('R_rsp -= 8; *(uint64_t*)X64_HOTE(R_rsp) = banc_marque;' if preuve else 'R_rsp -= 8;')
                st['sauvegardes'] += 1
                continue
            if ETI.match(l) or not l.strip():
                continue
            if 'goto ' in l:
                entree = False
            ecrits |= {w[1] for w in re.finditer(r'R_(\w+) = ', l)}
        if f.fin:
            k = max(i for i, l in enumerate(L) if l == f.fin) if f.fin in L else None
            if k is not None:
                L[k] = '    ' + ''.join(ecrire(x, local(x)) for x in sorted((champs(f.fin) | f.relayes) - PRESERVES) if x != 'rsp' and x not in f.rendus) + rendre(f, {x: local(x) if x in f.locaux else '0' for x in f.rendus})
        t = '\n'.join(L)
        if not preuve:
            t = ADRESSE_RETOUR.sub(r'\1R_rsp -= 8;', t)
            if LIT_RETOUR.search(t):  # __builtin_return_address : une adresse de code suffit, la sienne
                st['adresse de retour lue'] += 1
                t = re.sub(rf'^(L_{f.nom}:\n)', rf'\1    *(uint64_t*)X64_HOTE(R_rsp) = {f.nom}ULL;\n', t, count=1, flags=re.M)
        return t

    def enveloppe(f):
        a = ''.join(', ' + lire(x) for x in f.params)
        e = f'g_{f.nom}(ctx, s{a})'
        r = {'double': f'const X64Paire r = {e}; ctx->rax = r.a; ctx->rdx = r.d;', 'rax': f'ctx->rax = {e};', 'V0': f'xv_ctx_st(&ctx->vec[0], {e});', '': e + ';'}[f.valeur]
        return f'void f_{f.nom}(X64Ctx *ctx) {{ const uint64_t s = ctx->rsp; {r} ctx->rsp = s + 8; }}\n'

    def une(m):
        f = fns[('i' if m[2] == 'fi' else '') + m[3]]
        if not f.converti:
            st['ancienne forme'] += 1
            return m[0].replace('X64_LEAF_TICK(ctx); ', '')
        s = signature(f)
        if m[2] == 'fi':
            return m[0] + (m[1] + s).replace(f'g_{f.nom}', f'gi_{f.nom}') + ' {\n' + neuf[f] + '}\n'
        st['converties'] += 1
        return s + ' {\n' + neuf[f] + '}\n' + enveloppe(f)

    neuf = {f: corps_neuf(f) for f in fns.values() if f.converti}
    sortie.mkdir(parents=True, exist_ok=True)
    decl = '\n'.join(signature(f) + ';' for n, f in fns.items() if f.converti and n[0] != 'i') + '\n'
    noms = set()
    for p, t in textes.items():
        if p.name.startswith('game_') and p.suffix == '.c':
            t = DEF.sub(une, t)
            t = attentes(t, st).replace('    uint32_t spin_n = 0x1000; /* scripts/spin_local.py */\n', '')
            t = re.sub(r'X64_CALL_DIRECT\(ctx, 0x[0-9a-f]+ULL, (f_0x[0-9a-f]+)\)', r'\1(ctx)', t)
        if p.name == 'game_funcs.h':
            t = t.replace('#pragma once\n', '#pragma once\ntypedef struct { uint64_t a, d; } X64Paire;\nextern uint64_t banc_marque;\n') + decl
        noms.add(p.name)
        q = sortie / p.name
        if not q.exists() or q.read_text() != t:
            q.write_text(t)
    for q in sortie.iterdir():
        if q.name not in noms:
            q.unlink()
    print(dict(st), collections.Counter(f.pourquoi or 'entrée par un saut' for f in fns.values() if not f.converti))


if __name__ == '__main__':
    main()
