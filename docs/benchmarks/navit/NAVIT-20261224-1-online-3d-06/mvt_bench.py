import urllib.request,time,math,statistics as st,random,gzip
B='http://127.0.0.1:8097/api/v1/tiles/'
def tile(lat,lon,z):
    n=2**z; return int((lon+180)/360*n), int((1-math.asinh(math.tan(math.radians(lat)))/math.pi)/2*n)
def get(p):
    t=time.perf_counter()
    with urllib.request.urlopen(B+p) as r: b=r.read()
    return len(b),(time.perf_counter()-t)*1000,b
for city,lat,lon in (('hubei',30.59,114.30),('singapore',1.285,103.85),('singapore',1.35,103.85)):
    for z,rad in ((16,5),(15,3),(14,2),(12,1)):
        x,y=tile(lat,lon,z); rows=[get(f'{city}/{z}/{x+dx}/{y+dy}.mvt') for dx in range(-rad,rad+1) for dy in range(-rad,rad+1)]
        s=sorted(r[0] for r in rows); t=sorted(r[1] for r in rows); big=max(rows,key=lambda r:r[0])
        print(f'{city:9} {lat:6} z{z} n={len(rows):3} KiB 中位 {s[len(s)//2]/1024:6.1f} 最大 {s[-1]/1024:6.1f} (gzip {len(gzip.compress(big[2]))/1024:5.1f})  ms 中位 {t[len(t)//2]:5.1f} P95 {t[int(len(t)*.95)]:5.1f}')
