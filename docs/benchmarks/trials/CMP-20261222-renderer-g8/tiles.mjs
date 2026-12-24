// OSM geometry already imported by the local app -> vector tiles in G8's layer schema.
import {DatabaseSync} from 'node:sqlite';import {mkdirSync,writeFileSync} from 'node:fs';
import {GeoJSONVT} from '@maplibre/geojson-vt';import * as vtpbf from '@maplibre/vt-pbf';
const db=new DatabaseSync(process.argv[2],{readOnly:true}),out=process.argv[3];
const W=40075016.68557849,box=[114.18,30.45,114.47,30.68];
const mx=l=>l/360*W,my=a=>Math.log(Math.tan(Math.PI/4+a*Math.PI/360))*W/2/Math.PI;
const geo=(x,y)=>[x/W*360,(2*Math.atan(Math.exp(y/W*2*Math.PI))-Math.PI/2)*180/Math.PI];
const q=[mx(box[2]),mx(box[0]),my(box[3]),my(box[1])];
function pts(b,o){const v=new DataView(b.buffer,b.byteOffset,b.byteLength);const n=v.getUint32(o.p);o.p+=4;const r=[];for(let i=0;i<n;i++){r.push(geo(v.getFloat64(o.p),v.getFloat64(o.p+8)));o.p+=16;}return r;}
const cls={0:'motorway',5:'trunk',8:'primary',10:'secondary',11:'tertiary',12:'residential',15:'service'};
const L={road_major:[],road_local:[],areas:[],water:[],buildings:[]};let longest=[];
for(const r of db.prepare('SELECT r.z,r.name,r.geometry g FROM bounds b JOIN roads r ON r.id=b.id WHERE b.minx<=? AND b.maxx>=? AND b.miny<=? AND b.maxy>=?').iterate(...q)){
 const c=pts(r.g,{p:0});L[r.z<=10?'road_major':'road_local'].push({type:'Feature',properties:{class:cls[r.z],name:r.name||undefined,z:r.z},geometry:{type:'LineString',coordinates:c}});}
for(const r of db.prepare('SELECT a.kind,a.z,a.geometry g FROM area_bounds b JOIN areas a ON a.id=b.id WHERE b.minx<=? AND b.maxx>=? AND b.miny<=? AND b.maxy>=?').iterate(...q)){
 const o={p:0},rings=[pts(r.g,o)];const v=new DataView(r.g.buffer,r.g.byteOffset);const n=v.getUint32(o.p);o.p+=4;for(let i=0;i<n;i++)rings.push(pts(r.g,o));
 L[r.kind===2?'water':r.kind===3?'buildings':'areas'].push({type:'Feature',properties:{class:r.kind===1?'park':'administrative',z:r.z},geometry:{type:'Polygon',coordinates:rings}});}
console.log(Object.fromEntries(Object.entries(L).map(([k,v])=>[k,v.length])));
const t0=performance.now();let n=0,bytes=0;const idx={};
for(const k in L)idx[k]=new GeoJSONVT({type:'FeatureCollection',features:L[k]},{maxZoom:14,indexMaxZoom:10,indexMaxPoints:0,tolerance:3,extent:4096,buffer:64});
for(let z=8;z<=14;z++){const N=2**z,X=l=>Math.floor((l/360+.5)*N),Y=a=>Math.floor((.5-my(a)/W)*N);
 for(let x=X(box[0]);x<=X(box[2]);x++)for(let y=Y(box[3]);y<=Y(box[1]);y++){const ls={};
  for(const k in idx){const t=idx[k].getTile(z,x,y);if(!t)continue;const f=t.features.filter(f=>f.tags.z<=z+1);if(f.length)ls[k]={...t,features:f};}
  const b=vtpbf.fromGeojsonVt(ls,{version:2,extent:4096});mkdirSync(`${out}/${z}/${x}`,{recursive:true});writeFileSync(`${out}/${z}/${x}/${y}.pbf`,b);n++;bytes+=b.length;}}
console.log({tiles:n,MiB:bytes/2**20,seconds:(performance.now()-t0)/1000});
