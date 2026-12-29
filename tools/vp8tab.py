"""Витягає сталі таблиці VP8 з тексту RFC 6386 у vp8_tab.h.
Запуск: python tools/vp8tab.py rfc6386.txt > vp8_tab.h"""
import re, sys

t = open(sys.argv[1], encoding='latin-1').read()
t = re.sub(r'\n+Bankoski, et al\.[^\n]*\n\f?\s*RFC 6386[^\n]*\n', '\n', t)      # колонтитули сторінок розривають таблиці
def grab(head, want):
    i = t.index(head)
    i = t.index('=', i) + 1
    body = re.sub(r'/\*.*?\*/', '', t[i:t.index('};', i)], flags=re.S)
    v = [int(x) for x in re.findall(r'\d+', body)]
    assert len(v) == want, (head, len(v), want)
    return v
def put(name, dims, v, ty='uint8_t'):
    print('static const %s %s%s = {' % (ty, name, ''.join('[%d]' % d for d in dims)))
    row, group = dims[-1], v
    def rec(d, a):
        if d == len(dims) - 1: return '{' + ','.join(map(str, a)) + '}'
        k = len(a) // dims[d]
        return '{' + (',\n' if d == len(dims) - 2 else ',').join(rec(d + 1, a[i * k:i * k + k]) for i in range(dims[d])) + '}'
    if len(dims) == 1: print(','.join(map(str, v)))
    else: print(rec(0, v)[1:-1])
    print('};')
sys.stdout.reconfigure(encoding='utf-8', newline='\n')
print('/* Згенеровано tools/vp8tab.py з RFC 6386 */')
put('kf_bmode_prob', (10, 10, 9), grab('const Prob kf_bmode_prob [num_intra_bmodes] [num_intra_bmodes]\n     [num_intra_bmodes-1] =', 900))
put('coeff_update', (4, 8, 3, 11), grab('const Prob coeff_update_probs [4] [8] [3] [num_dct_tokens-1] =', 1056))
put('coeff_default', (4, 8, 3, 11), grab('const Prob default_coeff_probs [4] [8] [3] [num_dct_tokens - 1] =', 1056))
put('dc_q', (128,), grab('static const int dc_qlookup[QINDEX_RANGE] =', 128), 'uint16_t')
put('ac_q', (128,), grab('static const int ac_qlookup[QINDEX_RANGE] =', 128), 'uint16_t')
