import {chromium} from '@playwright/test';import http from 'node:http';import {readFile} from 'node:fs/promises';import {execSync} from 'node:child_process';import {mkdirSync} from 'node:fs';
const dir=process.argv[2],shots=process.argv[3],runs=+process.argv[4];mkdirSync(shots,{recursive:true});
const type={html:'text/html',js:'text/javascript',mjs:'text/javascript',css:'text/css',pbf:'application/x-protobuf',otf:'font/otf'};
const srv=http.createServer(async(q,s)=>{const p=new URL(q.url,'http://x').pathname;try{const b=await readFile(dir+(p==='/'?'/index.html':p));s.writeHead(200,{'content-type':type[p.split('.').pop()]||'text/html'});s.end(b);}catch{s.writeHead(p.endsWith('.pbf')?204:404);s.end();}}).listen(0,'127.0.0.1');
await new Promise(r=>srv.once('listening',r));const url=`http://127.0.0.1:${srv.address().port}/`;
const q=(v,p)=>{v=[...v].sort((a,b)=>a-b);return +v[Math.min(v.length-1,Math.ceil(p*v.length)-1)]?.toFixed(1);};
const b=await chromium.launch({executablePath:'/usr/bin/google-chrome',args:['--enable-unsafe-swiftshader','--use-angle=swiftshader']});
const C={wuchang:[114.305,30.593],guanggu:[114.40,30.505],hankou:[114.27,30.61]},R={};let mem=0;
for(let run=0;run<runs;run++)for(const z of [13.415,15.415,17.415]){const r=R[z]??={first:[],cold:[],warm:[],next:[],pan:[],zoom:[],route:[],arrow:[]};
 const page=await b.newPage({viewport:{width:1280,height:800}});await page.goto(url);await page.evaluate(()=>t.ready);if(!run&&z<14)console.log(await page.evaluate(()=>t.gl()));
 for(const n in C){const c=C[n];const a=await page.evaluate(([c,z])=>t.go(c,z-1),[c,z]);r.first.push(a.first);r.cold.push(a.done);if(!run)await page.screenshot({path:`${shots}/${n}-${Math.floor(z)}.png`});
  await page.evaluate(()=>t.go([114.2,30.47],15));r.warm.push((await page.evaluate(([c,z])=>t.go(c,z-1),[c,z])).done);
  r.next.push((await page.evaluate(()=>{const p=t.map.unproject([1920,400]);return t.go([p.lng,p.lat],t.map.getZoom());})).done);
  await page.evaluate(([c,z])=>t.go(c,z-1),[c,z]);r.pan.push(...await page.evaluate(()=>t.pan(400,1500)));r.zoom.push(...await page.evaluate(()=>t.pan(0,1000,{zoom:t.map.getZoom()+1})));}
 await page.evaluate(([c,z])=>t.go(c,z-1),[C.wuchang,z]);
 await page.evaluate(()=>{const c=[];for(let i=0;i<400;i++){const p=t.map.unproject([i*3.2,400+120*Math.sin(i/40)]);c.push([p.lng,p.lat]);}t.setRoute(c);return new Promise(r=>t.map.once('idle',r));});
 if(!run)await page.screenshot({path:`${shots}/route-${Math.floor(z)}.png`});r.route.push(...await page.evaluate(()=>t.pan(200,1000)));r.arrow.push(await page.evaluate(()=>t.arrows.stats.visible));
 const pss=execSync("for p in $(pgrep -f 'user-data-dir=/tmp/playwright'); do grep -h ^Pss: /proc/$p/smaps_rollup 2>/dev/null; done | awk '{s+=$2} END{print s/1024}'").toString();mem=Math.max(mem,+pss);
 const e=await page.evaluate(()=>t.errors);if(e.length)console.log('errors',[...new Set(e)].slice(0,3));await page.close();}
for(const z in R){const r=R[z],f=k=>`${q(r[k],.5)}/${q(r[k],.95)}`;console.log(`z${z} n=${r.cold.length} first ${f('first')} cold ${f('cold')} warm ${f('warm')} next ${f('next')} | frame pan ${f('pan')} zoom ${f('zoom')} pan+route ${f('route')} | fps pan ${(1000*r.pan.length/r.pan.reduce((a,b)=>a+b,0)).toFixed(0)} arrows ${r.arrow}`);}
console.log('chrome PSS MiB',mem.toFixed(0));await b.close();srv.close();
