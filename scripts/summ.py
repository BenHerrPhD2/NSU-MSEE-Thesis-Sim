import json,sys
for line in sys.stdin:
    d=json.loads(line); s=d['segments'][0]; c=d.get('corrector_stats') or {}
    print('%-14s bits=%d corr=%d MPKI=%.3f baseMPKI=%.3f ovr=%d good=%d bad=%d hits=%d adm=%d' % (d['config'], d['storage']['total'], d['storage']['corrector'],
      1000*s['miss']/s['inst'], 1000*s['base_miss']/s['inst'], c.get('overrides',0), c.get('good_overrides',0), c.get('bad_overrides',0), c.get('helper_hits',0), c.get('admissions',0)))
