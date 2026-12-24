// G8's own style.ts and route-arrows.ts, with its map options; only the data sources are replaced.
import {Map,setWorkerUrl} from 'maplibre-gl';import 'maplibre-gl/dist/maplibre-gl.css';
import workerUrl from 'maplibre-gl/dist/maplibre-gl-worker.mjs?worker&url';
import {createStyle} from '../../g8/repo/src/style';import {RouteArrows} from '../../g8/repo/src/route-arrows';
setWorkerUrl(workerUrl);
const style:any=createStyle('unused'),empty={type:'geojson',data:{type:'FeatureCollection',features:[]}};
style['font-faces']={Wuhan:location.origin+'/noto.otf','Wuhan Serif':location.origin+'/noto.otf'};
style.sources={...style.sources,'green-extra':empty,'building-parts':empty,wuhan:{type:'vector',tiles:[location.origin+'/tiles/{z}/{x}/{y}.pbf'],minzoom:8,maxzoom:14}};
const map=new Map({container:'map',style,center:[114.45,30.66],zoom:12.6,pixelRatio:1,maxTileCacheSize:160,minZoom:5,maxZoom:19,maxPitch:65,localIdeographFontFamily:false,renderWorldCopies:false,fadeDuration:0,canvasContextAttributes:{preserveDrawingBuffer:true}} as any);
const errors:string[]=[];map.on('error',e=>errors.push(String((e as any).error?.message??e)));
const arrows=new RouteArrows(document.getElementById('arrows') as HTMLCanvasElement);
let route:any;map.on('render',()=>{if(route)arrows.draw(map,route,'medium');});
(window as any).t={map,arrows,errors,
 ready:new Promise(r=>map.once('idle',()=>r(true))),
 go:(c:any,z:number)=>new Promise(r=>{const s=performance.now();let first=-1;map.once('render',()=>first=performance.now()-s);map.once('idle',()=>r({first,done:performance.now()-s}));map.jumpTo({center:c,zoom:z});}),
 pan:(dx:number,ms:number,o:any={})=>new Promise(r=>{const a:number[]=[];let p=0,on=true;const f=(n:number)=>{if(p)a.push(n-p);p=n;if(on)requestAnimationFrame(f);};requestAnimationFrame(f);map.once('moveend',()=>{on=false;r(a);});const c=map.unproject([640+dx,400]);map.easeTo({center:c,duration:ms,easing:(t:number)=>t,...o});}),
 setRoute:(coords:any)=>{const d=[0];for(let i=1;i<coords.length;i++)d.push(d[i-1]+Math.hypot((coords[i][0]-coords[i-1][0])*95800,(coords[i][1]-coords[i-1][1])*110540));route={coords,distances:d,length:d.at(-1)};
  map.addSource('route-data',{type:'geojson',data:{type:'Feature',properties:{},geometry:{type:'LineString',coordinates:coords}}});map.addLayer({id:'route-active',source:'route-data',type:'line',layout:{'line-cap':'round','line-join':'round'},paint:{'line-color':'#087d68','line-width':7}},'places');},
 gl:()=>{const g=map.getCanvas().getContext('webgl2')!;const e=g.getExtension('WEBGL_debug_renderer_info');return g.getParameter(e!.UNMASKED_RENDERER_WEBGL);}};
