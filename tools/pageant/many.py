"""many.py DAYS ISLANDS THREADS SEED0 ENTRANT : so many islands side by side, each a seed of its own"""
import sys, os, re, subprocess, shutil, time
here = os.path.dirname(os.path.abspath(__file__))
days, n, th, s0, e = int(sys.argv[1]), int(sys.argv[2]), sys.argv[3], int(sys.argv[4]), sys.argv[5]
b, tune = (e.split(':') + [''])[:2]
env = dict(os.environ, PATH=os.path.dirname(shutil.which('g++')) + os.pathsep + os.environ['PATH'], PAGEANT_TUNE=tune.replace('+', ','))
t = time.time()
ps = [subprocess.Popen([os.path.join(here, b, 'pageant.exe'), '--seed', str(s0 + i), '--days', str(days), '--threads', th, '--assets', os.path.join(here, 'main', 'assets'),
      '--csv', os.path.join(here, 'csv', f'many_{re.sub(chr(92)+"W+","_",e)}_{s0+i}_{days}.csv')], env=env, stdout=subprocess.PIPE, text=True) for i in range(n)]
runs = [float(re.search(r'run=(\S+)', p.communicate()[0])[1]) for p in ps]
slow = max(runs)
print(f'{e:45s} {n:2d} islands x {th} threads, {days} days: slowest run {slow:8.1f} s, wall {time.time()-t:8.1f} s, {n*days/120/slow*3600:6.1f} island-years/hour', flush=True)
