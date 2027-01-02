"""race.py DAYS REPEATS ENTRANT... : one at a time, in an order that turns round each repeat; appends to race.csv.
An entrant is build[:switches[:threads[:gpu]]], e.g. b_tuned:spin+memo:16"""
import sys, os, re, subprocess, shutil, time, csv
here = os.path.dirname(os.path.abspath(__file__))
days, reps, entrants = int(sys.argv[1]), int(sys.argv[2]), sys.argv[3:]
seed = os.environ.get('SEED', '20260214')
mingw = os.path.dirname(shutil.which('g++'))
out = open(os.path.join(here, 'race.csv'), 'a', newline=''); w = csv.writer(out)
for r in range(reps):
    for e in (entrants if r % 2 == 0 else entrants[::-1]):
        b, tune, th, gpu = (e.split(':') + [''] * 3)[:4]
        env = dict(os.environ, PATH=mingw + os.pathsep + os.environ['PATH'], PAGEANT_TUNE=tune.replace('+', ','))
        if gpu: env['TEST_GOALS_GPU'] = '1'
        name = re.sub(r'[^\w]+', '_', e)
        o = subprocess.run([os.path.join(here, b, 'pageant.exe'), '--seed', seed, '--days', str(days), '--threads', th or '16', '--assets', os.path.join(here, 'main', 'assets'),
                            '--csv', os.path.join(here, 'csv', f'{name}_{seed}_{days}.csv')], env=env, capture_output=True, text=True)
        m = re.search(r'gen=(\S+) run=(\S+) ms/min=(\S+) hash=(\w+)', o.stdout)
        if not m: print(e, 'FAILED', o.returncode, o.stderr[-300:]); continue
        w.writerow([int(time.time()), e, seed, days, *m.groups()]); out.flush()
        print(f'{e:45s} run {float(m[2]):8.2f} s  {m[3]} ms/min  {m[4]}', flush=True)
