import csv, statistics as st, glob
def rd(p): return list(csv.DictReader(open(p)))
ref=rd('csv/b_main_16_20260214_120.csv')
for f in sorted(glob.glob('csv/*20260214_120.csv')):
    r=rd(f); print(f, sum(a['hash']==b['hash'] for a,b in zip(ref,r)),'/',len(ref))
M,E,X=[[rd(f'csv/many_{n}_{s}_120.csv') for s in range(900,908)] for n in ('b_main','b_tpgo_spin_sticky_memo','b_tpgo_spin_sticky_memo_sparse_drowsy')]
for s in range(8): print(900+s,'days equal',sum(a['hash']==b['hash'] for a,b in zip(M[s],E[s])),len(M[s]),len(X[s]))
flows={'deaths','births','foodProd','foodCons','promotions','tradeChanges','goodsSold','makerSales','orders','hauled'}
print('%-13s %11s %9s | %11s %9s | %9s %7s %s'%('stat','main mean','seed sd','inexact','sd','diff%','d/sd','paired t'))
for k in ref[0]:
    if k in('day','hash','ms'): continue
    # last day, and year mean
    for lab,fn in(('end',lambda r:float(r[-1][k])),('avg',lambda r:st.mean(float(d[k]) for d in r))):
        m=[fn(r) for r in M]; x=[fn(r) for r in X]; d=[b-a for a,b in zip(m,x)]
        sd=st.stdev(m); dm=st.mean(d); sdd=st.stdev(d)
        print('%-13s %11.3f %9.3f | %11.3f %9.3f | %8.1f%% %7.2f %7.1f  outside main range: %d/8'%(k+' '+lab,st.mean(m),sd,st.mean(x),st.stdev(x),100*dm/(st.mean(m) or 1),dm/(sd or 1),dm/((sdd or 1)/8**.5),sum(not min(m)<=v<=max(m) for v in x)))
