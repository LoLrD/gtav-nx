#!/usr/bin/env python3
import re,sys,datetime
S=r"\[(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d\.\d+)\]"
M=re.compile(S+r".*\[bench\] MARK (\w+)")
R=re.compile(S+r".*\[renut\] ([\d.]+) s: (\d+) game frames .*?render thread busy ([\d.]+) ms a frame \((\d+) frames\).*?; (\d+) draws")
t=lambda s: datetime.datetime.strptime(s,"%Y-%m-%d %H:%M:%S.%f").timestamp()
for path in sys.argv[1:]:
    marks={};reps=[]
    for l in open(path,errors='replace'):
        m=M.match(l)
        if m: marks[m.group(2)]=t(m.group(1)); continue
        m=R.match(l)
        if m: reps.append((t(m.group(1)),float(m.group(2)),int(m.group(3)),float(m.group(4)),int(m.group(5)),int(m.group(6))))
    tot_s=tot_f=0
    print(path.split('/')[-2])
    for k,v in marks.items():
        if k.endswith('_end'): continue
        e=marks.get(k+'_end'); ins=[r for r in reps if r[0]-r[1]>=v-0.5 and r[0]<=e+0.5]
        s=sum(r[1] for r in ins); f=sum(r[2] for r in ins); rt=sum(r[3]*r[4] for r in ins)/sum(r[4] for r in ins); d=sum(r[5] for r in ins)/f
        tot_s+=s; tot_f+=f
        print(f"  {k:6} {f/s:5.1f} fps  render thread {rt:5.1f} ms  draws/frame {d:6.0f}  us/draw {rt*1000/d:5.1f}")
    print(f"  all {tot_f/tot_s:.1f} fps")
