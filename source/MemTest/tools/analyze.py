# -*- coding: utf-8 -*-
"""把 JSONL 原始记录整理成报表用的 analysis.json + 图表"""
import json, os, sys, collections

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DATA = os.path.join(ROOT, 'data')
REP  = os.path.join(ROOT, 'report')
FIG  = os.path.join(REP, 'fig')
os.makedirs(FIG, exist_ok=True)

sys.path.insert(0, os.path.join(ROOT, 'tools'))
import chart

def load_jsonl(path):
    recs = []
    if not os.path.exists(path):
        return recs
    with open(path, 'r', encoding='utf-8', errors='ignore') as f:
        for line in f:
            line = line.strip()
            if not line or not line.startswith('{'):
                continue
            try:
                recs.append(json.loads(line))
            except Exception:
                pass
    return recs

def idx(recs, key='impl'):
    """(impl, pool, external) -> {case: row}"""
    out = collections.defaultdict(dict)
    metas = []
    cur_ext = 0
    for r in recs:
        if r.get('meta'):
            metas.append(r)
            continue
        if 'impl' not in r:
            continue
        case = r.get('case')
        if case in ('begin', 'skip', 'done', 'crash', 'timeout', 'guard', 'error'):
            if case == 'begin':
                cur_ext = r.get('external', 0)
            continue
        k = (r['impl'], r.get('pool'), r.get('external', cur_ext))
        if case in ('throughput_fixed',):
            out[k].setdefault('throughput_fixed', {})[r['size']] = r
        elif case == 'scale':
            out[k].setdefault('scale', {})[r['live_blocks']] = r
        elif case in ('stability',):
            out[k]['stability'] = r
        elif case and case.startswith('scenario_'):
            out[k].setdefault('scenarios', {})[case] = r
        elif case:
            out[k][case] = r
    return out, metas

def ns_x100(v):
    return None if v is None else v / 100.0

def build_metrics(bycase, cyc_per_ns):
    m = {}
    for (impl, pool, ext), cases in bycase.items():
        key = '%s|%s|%s' % (impl, pool, ext)
        d = {'impl': impl, 'pool': pool, 'external': ext}
        if 'throughput_mixed' in cases:
            r = cases['throughput_mixed']
            d['thr_mixed_ns'] = ns_x100(r.get('ns_per_op_x100'))
            d['thr_ops'] = r.get('ops')
            d['thr_fail'] = r.get('n_fail')
            d['thr_corrupt'] = r.get('corrupt')
        if 'throughput_fixed' in cases:
            d['fixed'] = {int(k): ns_x100(v.get('ns_per_pair_x100')) for k, v in cases['throughput_fixed'].items()}
        if 'scale' in cases:
            d['scale'] = {int(k): ns_x100(v.get('ns_per_op_x100')) for k, v in cases['scale'].items()}
        if 'latency' in cases:
            r = cases['latency']
            c2n = 1.0 / cyc_per_ns if cyc_per_ns else 1.0
            d['lat'] = {k: (r.get(k) * c2n if r.get(k) is not None else None)
                        for k in ('p50_cyc', 'p90_cyc', 'p99_cyc', 'p999_cyc', 'max_cyc')}
        if 'max_limit' in cases:
            r = cases['max_limit']
            d['cap'] = {
                'largest': r.get('largest_single'),
                'largest_pct': (r.get('largest_pct_x10') or 0) / 10.0,
                'fill16': r.get('fill16_bytes'),
                'fill24': r.get('fill24_bytes'),
                'fill32': r.get('fill32_bytes'),
                'fill32_pct': (r.get('fill32_pct_x10') or 0) / 10.0,
            }
        if 'min_limit' in cases:
            r = cases['min_limit']
            d['min'] = {
                'min_alloc': r.get('min_alloc_ok'),
                'bs1': r.get('bs_1'), 'bs8': r.get('bs_8'), 'bs16': r.get('bs_16'),
                'bs32': r.get('bs_32'), 'bs64': r.get('bs_64'),
                'ovh_min': r.get('head_overhead_min'), 'ovh_max': r.get('head_overhead_max'),
            }
        if 'stress' in cases:
            r = cases['stress']
            d['stress'] = {
                'ops': r.get('ops'), 'total_ns': r.get('total_ns'),
                'ns': (r.get('total_ns') or 0) / max(r.get('ops') or 1, 1),
                'corrupt': r.get('corrupt'), 'fail_ppm': r.get('fail_rate_ppm'),
                'peak': r.get('peak_bytes'), 'pass': r.get('pass'),
            }
        if 'stability' in cases:
            r = cases['stability']
            w = [r.get('w%d_ns' % i) for i in range(6)]
            d['stab'] = {'w': w, 'drift': (r.get('drift_x100') or 0) / 100.0,
                         'leak': r.get('end_leak'),
                         'w_avail': [r.get('w%d_avail' % i) for i in range(6)]}
        if 'fragment' in cases:
            r = cases['fragment']
            d['frag'] = {
                'first_blocks': r.get('first_fill_blocks'),
                'first_bytes': r.get('first_fill_bytes'),
                'refill_bytes': r.get('refill_bytes'),
                'largest_after_holes': r.get('largest_after_holes'),
                'largest_pct': (r.get('largest_pct_x10') or 0) / 10.0,
            }
        if 'scenarios' in cases:
            d['scen'] = {k: {'ns': ns_x100(v.get('ns_per_op_x100')),
                             'fail_ppm': v.get('fail_rate_ppm'),
                             'peak': v.get('peak_bytes'),
                             'peak_block': v.get('peak_block')}
                         for k, v in cases['scenarios'].items()}
        if 'smoke' in cases:
            d['smoke_pass'] = cases['smoke'].get('pass')
        m[key] = d
    return m

def robust_matrix(recs):
    """返回 {impl: {case: pass}}；崩溃只在 exit 为有效非零整数时记录
    （早期跑批的 runner 曾写入空 exit 的伪崩溃记录，这里过滤掉）"""
    out = collections.defaultdict(dict)
    for r in recs:
        if 'impl' not in r:
            continue
        case = r.get('case', '')
        if case.startswith('robust_') and case != 'robust_crash':
            out[r['impl']][case] = r.get('pass')
        elif case == 'robust_crash':
            ev = r.get('exit')
            if isinstance(ev, int) and ev != 0:
                if ev == -999:
                    out[r['impl']]['__timeout__'] = ev
                else:
                    out[r['impl']]['__crash__'] = ev
    return out

def main():
    host = load_jsonl(os.path.join(DATA, 'host_bench.jsonl'))
    hby, hmeta = idx(host)
    cyc = (hmeta[0].get('cycles_per_ns_x1000', 1000) / 1000.0) if hmeta else 1.0
    hm = build_metrics(hby, cyc)

    esp = load_jsonl(os.path.join(DATA, 'esp32_serial.jsonl'))
    eby, emeta = idx(esp)
    ecyc = (emeta[0].get('cycles_per_ns_x1000', 240) / 1000.0) if emeta else 0.24
    em = build_metrics(eby, ecyc)

    stm = load_jsonl(os.path.join(DATA, 'stm32_serial.jsonl'))
    sby, smeta = idx(stm)
    scyc = (smeta[0].get('cycles_per_ns_x1000', 168) / 1000.0) if smeta else 0.168
    sm = build_metrics(sby, scyc)

    rob = robust_matrix(load_jsonl(os.path.join(DATA, 'host_robust.jsonl')))

    sizes = {}
    sp = os.path.join(DATA, 'sizes.json')
    if os.path.exists(sp):
        sizes = json.load(open(sp, encoding='utf-8'))

    out = {
        'host_meta': hmeta[0] if hmeta else {},
        'esp_meta': emeta[0] if emeta else {},
        'stm_meta': smeta[0] if smeta else {},
        'host': hm,
        'esp': em,
        'stm32': sm,
        'robust': rob,
        'sizes': sizes,
    }
    with open(os.path.join(REP, 'analysis.json'), 'w', encoding='utf-8') as f:
        json.dump(out, f, ensure_ascii=False, indent=1)
    print('impls host:', len(hm), 'esp:', len(em), 'stm32:', len(sm), 'robust:', len(rob))
    print('wrote', os.path.join(REP, 'analysis.json'))

if __name__ == '__main__':
    main()
