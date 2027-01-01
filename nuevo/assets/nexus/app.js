const $=s=>document.querySelector(s),$$=s=>[...document.querySelectorAll(s)],root=document.documentElement;
const esc=s=>String(s).replace(/[&<>"']/g,c=>'&#'+c.charCodeAt(0)+';');
const NATIVE=!!window.webkit?.messageHandlers?.nexus;   // dentro de la app, no en la vista previa
const host=m=>{try{webkit.messageHandlers.nexus.postMessage(m);return true}catch{return false}};   // puente con la app de iPhone
/* ---------- Datos guardados ---------- */
const LOOK={h:90,s:17,k:70,veil:45,refl:true,grid:false,tint:false};
const mk=(id,name,c)=>({id,name,c,fav:[],cols:{},saves:{},look:{...LOOK},touch:{},map:{}});
let S={cur:'p1',intro:true,snd:true,uiv:60,
 pr:[Object.assign(mk('p1','Jugador 1','#a9d18e'),{fav:['faro','turbo','tinta','pulso','deriva','isla'],cols:{'Para viajes':['tinta','ultima','mono'],'Con amigos':['turbo','pulso']},saves:{faro:'Guardado hace 2 horas',turbo:'Guardado ayer',pulso:'Guardado el domingo'}})],
 pad:'ps5',padv:true,vib:true,vibp:80,g:{res:'2x',fil:'Suave',asp:'Original',crop:true,btn:'Cristal',fps:false,skip:false,smooth:true},sys:{caps:true,rot:true,auto:true,resume:true,awake:true},a:{vol:100,mute:false},n:{on:false,nick:'Jugador'}};
// En la app no hay juegos ni colecciones de muestra.
const demoCols=()=>{for(const p of S.pr)for(const k of['Para viajes','Con amigos'])if(NATIVE&&p.cols[k]&&p.cols[k].every(id=>!id.includes('/')))delete p.cols[k]};
// Antes los botones eran los mismos para todos los perfiles. Cada uno empieza con una copia de aquello.
// Antes todos los juegos de Wii iban con Nunchuk: eso ya no cuenta como elegido, y ahora manda la lista de cada juego.
let MIG=0;
// Dónde va el contador, en el orden de HudPlace.
const HUD=['Arriba izquierda','Arriba derecha','Esquina izquierda','Esquina derecha','Abajo izquierda','Abajo centro','Abajo derecha'];
const norm=()=>{const c=o=>JSON.parse(JSON.stringify(o));for(const p of S.pr){p.touch??=c(S.touch||{});p.map??=S.map&&Object.keys(S.map).length?Object.fromEntries(['psp','ps1','nes','snes','gb','gba','nds'].map(k=>[k,c(S.map)])):{}}for(const p of S.pr){p.touchg??={};p.jug??={g:{}};p.wii??={};p.wii.m??={};p.wii.t??={};if(!p.wii.v){p.wii.v=1;for(const k in p.wii.m)if(p.wii.m[k]===2)delete p.wii.m[k];delete p.wii.t.wii;delete p.wii.t.wiiv;MIG=1}}delete S.touch;delete S.map;S.mods??={};demoCols()};
try{const o=JSON.parse(localStorage.nexus1);if(o&&o.pr)S={...S,...o}}catch{}norm();if(MIG)setTimeout(()=>save(),1200);
let saveT;const save=()=>{clearTimeout(saveT);saveT=setTimeout(()=>{const j=JSON.stringify(S);try{localStorage.nexus1=j}catch{}host({t:'state',data:j})},150)};
const me=()=>S.pr.find(p=>p.id===S.cur)||S.pr[0];
/* Fotos, GIF y videos: IndexedDB, y en memoria si no está disponible */
const mem={},urls={};let db;
const dbReady=new Promise(r=>{try{const q=indexedDB.open('nexus',1);q.onupgradeneeded=()=>q.result.createObjectStore('f');q.onsuccess=()=>{db=q.result;r()};q.onerror=()=>r()}catch{r()}});
const tx=(m,f)=>new Promise(r=>{try{const q=f(db.transaction('f',m).objectStore('f'));q.onsuccess=()=>r(q.result);q.onerror=()=>r()}catch{r()}});
const drop=k=>{if(urls[k])URL.revokeObjectURL(urls[k].u);delete urls[k]};
const put=async(k,b)=>{mem[k]=b;drop(k);urls[k]={u:URL.createObjectURL(b),v:b.type.startsWith('video')};if(db)await tx('readwrite',o=>o.put(b,k))};
const del=async k=>{drop(k);delete mem[k];if(db)await tx('readwrite',o=>o.delete(k))};
const loadAll=async()=>{await dbReady;if(!db)return;const ks=await tx('readonly',o=>o.getAllKeys())||[];for(const k of ks){const b=await tx('readonly',o=>o.get(k));if(b)urls[k]={u:URL.createObjectURL(b),v:b.type.startsWith('video')}}};
let markLoaded;const loaded=new Promise(r=>markLoaded=r);
const media=k=>{const m=urls[k];return m?(m.v?`<video src="${m.u}" autoplay loop muted playsinline></video>`:`<img src="${m.u}" alt="">`):''};
let fileCb;const pick=(accept,cb)=>{const f=$('#file');f.multiple=false;f.accept=accept;f.value='';fileCb=cb;f.click()};
$('#file').onchange=e=>{const f=e.target.files[0];if(!f)return;if(!fileCb){const fs=[...e.target.files];e.target.multiple=false;return demoAdd(fs)}if(!e.target.accept.startsWith('audio')&&!/^(image|video)\//.test(f.type))return toast('Ese archivo no es una imagen ni un video');if(f.size>60e6)return toast('Pesa demasiado. Elige uno de menos de 60 MB');fileCb(f)};
/* ---------- Sonido ---------- */
let ac;const tone=(f,t=0,d=.08,v=.05,type='sine')=>{if(!S.snd)return;try{ac??=new (window.AudioContext||webkitAudioContext)();if(ac.state!=='running')ac.resume()?.catch?.(()=>{});const o=ac.createOscillator(),g=ac.createGain(),a=ac.currentTime+t;o.type=type;o.frequency.value=f;g.gain.setValueAtTime(0,a);g.gain.linearRampToValueAtTime(v*S.uiv/60,a+.012);g.gain.exponentialRampToValueAtTime(.0001,a+d);o.connect(g).connect(ac.destination);o.start(a);o.stop(a+d+.02)}catch{}};
// La canción del menú, una por perfil. En el iPhone el volumen de <audio> no se puede tocar, así que pasa por WebAudio.
let song,songGain,songOn=true,songKey='';
const songVol=()=>(me().look.mv??50)/100;
// La de serie es original de Nexus Emu. Se repite de 1 a 65 s, donde encaja consigo misma, sin corte. Al jugar se suelta su memoria.
let amb=null,ambGain,ambWant=false,ambBusy=false,ambTry=0;
const ramp=(g,v,d)=>{const t=ac.currentTime;g.gain.cancelScheduledValues(t);g.gain.setValueAtTime(g.gain.value,t);g.gain.linearRampToValueAtTime(v,t+d)};
const ambOff=()=>{ambWant=false;if(!amb)return;ramp(ambGain,0,.4);amb.stop(ac.currentTime+.5);amb=null};
const ambOn=async()=>{ambWant=true;try{ac??=new (window.AudioContext||webkitAudioContext)();if(ac.state!=='running')ac.resume()?.catch?.(()=>{});if(amb)return ramp(ambGain,songVol(),.4);if(ambBusy)return;ambBusy=true;const go=ambTry,was=ac;try{
 const buf=await ac.decodeAudioData(await(await fetch('ambiente.m4a')).arrayBuffer());
 if(go!==ambTry||was!==ac)return;if(ambWant){amb=ac.createBufferSource();amb.buffer=buf;amb.loop=true;amb.loopStart=1;amb.loopEnd=65;ambGain=ac.createGain();ambGain.gain.value=0;amb.connect(ambGain).connect(ac.destination);amb.start(0,1);ramp(ambGain,songVol(),2.5)}}finally{if(go===ambTry)ambBusy=false}}catch{}};
const music=()=>{const m=urls['mus:'+S.cur],want=m&&songOn&&!document.hidden&&$('#intro').hidden&&songVol()>0;
 const base=!m&&me().look.amb!==false&&songOn&&!document.hidden&&$('#intro').hidden&&songVol()>0;base?ambOn():ambOff();
 if(!want){song?.pause();if(!m&&song){song.removeAttribute('src');songKey=''}return}
 if(!song){song=new Audio();song.loop=true;song.onerror=()=>{if(songKey)toast('Esa canción no se puede abrir. Prueba con un .mp3 o un .m4a')};
  try{ac??=new (window.AudioContext||webkitAudioContext)();songGain=ac.createGain();ac.createMediaElementSource(song).connect(songGain).connect(ac.destination)}catch{songGain=null}}
 if(songKey!==m.u){songKey=m.u;song.src=m.u}
 if(ac&&ac.state!=='running')ac.resume()?.catch?.(()=>{});
 if(songGain){const t=ac.currentTime;songGain.gain.cancelScheduledValues(t);songGain.gain.setValueAtTime(songGain.gain.value,t);songGain.gain.linearRampToValueAtTime(songVol(),t+.4)}else song.volume=songVol();
 if(song.paused)song.play().catch(()=>{})};
// Al volver a la app. iOS deja el sonido «interrumpido» y los vídeos parados, y a veces el sonido ya no revive: entonces se hace otro.
const revive=()=>{const old=ac;ac=null;amb=null;ambGain=null;ambTry++;ambBusy=false;if(song){song.onerror=null;song.pause();song.removeAttribute('src');song=null;songGain=null;songKey=''}old?.close?.()?.catch?.(()=>{});music()};
let wakeT=[];const wakeUp=()=>{if(document.hidden)return;for(const t of wakeT)clearTimeout(t);const films=()=>{if(songOn)document.querySelectorAll('video').forEach(x=>{if(x.paused)x.play().catch(()=>{})})};
 ac?.resume()?.catch?.(()=>{});music();films();Glass.wake();let at=ac?.currentTime;
 wakeT=[300,1100,2500].map((ms,i)=>setTimeout(()=>{films();if(!ac){music();return}if(ac.state==='running'&&ac.currentTime>at){if(song&&song.paused)music();return}if(i)revive();else{ac.resume()?.catch?.(()=>{});music()}at=ac?.currentTime??0},ms))};
document.addEventListener('visibilitychange',()=>{music();wakeUp()});addEventListener('pageshow',wakeUp);document.addEventListener('pointerdown',()=>{if(ac&&ac.state!=='running'||(song?song.paused:!amb))music()});
new MutationObserver(music).observe($('#intro'),{attributes:true,attributeFilter:['hidden']});
const tick=()=>tone(620,0,.05,.025),okS=()=>{tone(520);tone(780,.07,.12)},chime=()=>[[196,.3,1.6],[293.7,.7,1.5],[392,1.1,1.4],[587.3,1.5,1.5],[784,1.75,1.6]].forEach(([f,t,d])=>tone(f,t,d,.05,'triangle'));
let toastT;const toast=(m,ms=Math.max(2600,m.length*70))=>{const t=$('#toast');t.textContent=m;t.classList.add('on');clearTimeout(toastT);if(ms<1e6)toastT=setTimeout(()=>t.classList.remove('on'),ms)};
/* ---------- Aspecto ---------- */
// El fondo de serie. Es verde, y gira de color, de intensidad y de luz con los ajustes del perfil.
let base;const baseBg=()=>{if(!base){base=new Image();base.onload=()=>{nebula();Glass.set()};base.src='fondo.webp'}if(!base.naturalWidth)return;
 const c=$('#neb'),w=c.width=base.naturalWidth,h=c.height=base.naturalHeight,x=c.getContext('2d',{willReadFrequently:true}),L=me().look;x.drawImage(base,0,0);if(L.h===90&&L.s===17&&L.k===70)return;
 const a=(L.h-90)*Math.PI/180,C=Math.cos(a),N=Math.sin(a),q=L.s/17,b=1+(70-L.k)*.011,H=[.213+C*.787-N*.213,.715-C*.715-N*.715,.072-C*.072+N*.928,.213-C*.213+N*.143,.715+C*.285+N*.14,.072-C*.072-N*.283,.213-C*.213-N*.787,.715-C*.715+N*.715,.072+C*.928+N*.072],l=[.213,.715,.072],m=H.map((v,i)=>(l[i%3]+(v-l[i%3])*Math.min(q,4))*b);
 let d;try{d=x.getImageData(0,0,w,h)}catch{return}const p=d.data;for(let i=0;i<p.length;i+=4){const r=p[i],g=p[i+1],u=p[i+2];p[i]=r*m[0]+g*m[1]+u*m[2];p[i+1]=r*m[3]+g*m[4]+u*m[5];p[i+2]=r*m[6]+g*m[7]+u*m[8]}x.putImageData(d,0,0)};
const nebula=()=>{if(me().look.base!=='neb')return baseBg();const c=$('#neb'),w=c.width=256,h=c.height=144,x=c.getContext('2d'),L=me().look,im=x.createImageData(w,h);
 const g=[];for(let i=0;i<4096;i++)g[i]=Math.abs(Math.sin(i*127.1+311.7)*43758.5453)%1;
 const n=(a,b)=>{const X=Math.floor(a),Y=Math.floor(b),f=a-X,e=b-Y,q=(i,j)=>g[(i*57+j*131)&4095],u=f*f*(3-2*f),v=e*e*(3-2*e);return (q(X,Y)*(1-u)+q(X+1,Y)*u)*(1-v)+(q(X,Y+1)*(1-u)+q(X+1,Y+1)*u)*v};
 const fb=(a,b)=>n(a,b)*.5+n(a*2,b*2)*.26+n(a*4,b*4)*.14+n(a*8,b*8)*.1;
 const hue=(l,s)=>{const f=k=>{k=(k+L.h/30)%12;return l-s*Math.min(l,1-l)*Math.max(-1,Math.min(k-3,9-k,1))};return[f(0)*255,f(8)*255,f(4)*255]},col=hue(.44,L.s/100),hi=hue(.72,L.s/100);
 for(let y=0;y<h;y++)for(let i=0;i<w;i++){const a=i/34,b=y/30,q=fb(a+3,b+9),r=fb(a+q*2.6,b+q*2.2+4),v=Math.max(0,1-Math.abs(r-.5)*4.6)*Math.max(0,fb(a*.5+20,b*.5)*2.3-.86),z=(y*w+i)*4,m=Math.min(1,v*v);for(let c=0;c<3;c++)im.data[z+c]=col[c]*(1-m)+hi[c]*m;im.data[z+3]=Math.min(255,(v*.6+r*.1)*255*(1.15-L.k/250))}
 x.putImageData(im,0,0);x.fillStyle='#fff';for(let i=0;i<70;i++){x.globalAlpha=.2+g[i]*.6;x.fillRect(g[i+90]*w,g[i+300]*h,.7,.7)}};
// El fondo animado de Nexus Emu. Se lee entero la primera vez que hace falta, y también gira de color.
let aniBusy=false;const aniOn=()=>me().look.base==='ani'&&!urls['bg:'+S.cur],aniLoad=async()=>{if(aniBusy)return;aniBusy=true;try{const b=await(await fetch('fondo-animado.mp4')).arrayBuffer();urls.ani={u:URL.createObjectURL(new Blob([b],{type:'video/mp4'})),v:true};look()}catch(e){console.warn(e)}aniBusy=false};
const aniTint=()=>{const L=me().look;return L.h===90&&L.s===17&&L.k===70?null:{light:1+(70-L.k)*.011,color:`hsl(${L.h} ${Math.min(100,L.s*.8)}% 40%)`}};
let nebT;const look=()=>{const L=me().look,s=root.style;s.setProperty('--h',L.h);s.setProperty('--s',L.s+'%');s.setProperty('--k',L.k/100);
 const ani=aniOn(),key=ani?'ani':'bg:'+S.cur;if(ani&&!urls.ani)aniLoad();const bg=media(key),c=$('#custom');if(c.dataset.k!==(urls[key]?.u||'')){c.dataset.k=urls[key]?.u||'';c.innerHTML=bg}const T=ani&&aniTint();let i=c.querySelector('i');if(T&&!i)c.append(i=document.createElement('i'));if(i)i.style.background=T?T.color:'none';c.style.filter=T?`brightness(${T.light})`:'';
 s.setProperty('--veil',bg&&!ani?L.veil/100:0);root.classList.toggle('refl',L.refl);root.classList.toggle('tint',L.tint);$('#stage').classList.toggle('grid',L.grid);$('#neb').hidden=!!bg;clearTimeout(nebT);nebT=setTimeout(()=>{nebula();Glass.set()},60)};
const av=(p,z=34)=>`<span class="av" style="--c:${p.c};--z:${z}">${media('av:'+p.id)||esc(p.name[0]||'?').toUpperCase()}</span>`;
/* ---------- Portadas ---------- */
const BG={psp:'linear-gradient(#2c4a3a,#0c1612)',ps1:'linear-gradient(#5b5f66,#17191c)',nes:'linear-gradient(#7d2a27,#1d0c0b)',snes:'linear-gradient(#4f4680,#15121f)',n64:'linear-gradient(#245a45,#0a1712)',gb:'linear-gradient(#4c632e,#131a0b)',gba:'linear-gradient(#37377d,#0f0f22)',nds:'linear-gradient(#46545e,#12171a)',wii:'linear-gradient(#2f7389,#0b1a20)'};
const pic=g=>g.a||(g.icon?`url('${g.icon}'),${BG[g.c]}`:BG[g.c]);
// Las carátulas salen de la colección pública de libretro, la misma que usa RetroArch, y se quedan guardadas.
const CAPS={nes:['Nintendo_-_Nintendo_Entertainment_System'],snes:['Nintendo_-_Super_Nintendo_Entertainment_System'],n64:['Nintendo_-_Nintendo_64'],gb:['Nintendo_-_Game_Boy_Color','Nintendo_-_Game_Boy'],gba:['Nintendo_-_Game_Boy_Advance'],nds:['Nintendo_-_Nintendo_DS'],wii:['Nintendo_-_Wii'],ps1:['Sony_-_PlayStation']};
// caps/ trae los nombres de esa colección. Así se encuentra la carátula aunque el archivo se llame de otra manera.
const capIx={},capWords=t=>t.normalize('NFD').replace(/[\u0300-\u036f]/g,'').toLowerCase().replace(/[([{].*?(?:[)\]}]|$)/g,' ').replace(/['’´`.]/g,'').replace(/&/g,' and ').replace(/([a-z])(\d)/g,'$1 $2').replace(/(\d)([a-z])/g,'$1 $2').replace(/[^a-z0-9]+/g,' ').trim().split(' ').filter(w=>w&&!/^(the|a|and|of|version|usa|europe|spain|pal|ntsc)$/.test(w)).map(w=>({ii:'2',iii:'3',iv:'4',vi:'6',vii:'7',viii:'8',ix:'9'})[w]||w);
const capList=c=>capIx[c]??=Promise.all(CAPS[c].map(async(repo,i)=>{const r=await fetch(`caps/${c}${CAPS[c].length>1?i+1:''}.txt`);if(!r.ok)throw 0;return(await r.text()).split('\n').filter(Boolean).map(n=>{const w=capWords(n);return{repo,n,w,j:w.join('')}})})).then(l=>l.flat());
const capName=s=>s.split('/').pop().replace(/\.(nes|sfc|smc|z64|n64|v64|gbc?|gba|nds|iso|wbfs|rvz|wia|gcz|ciso|cso|wad|dol|cue|bin|chd|pbp|m3u|img|zip|7z)$/i,'').replace(/_/g,' ');
const capPick=async g=>{const raw=capName(g.id),low=raw.toLowerCase(),eu=/europe|\bpal\b|spain|españ|\(e\)|sces|sles/.test(low),jp=/japan|ntsc-j|\(j\)|slps|scps/.test(low);
 const where=n=>(/\((beta|proto|demo|sample|pirate|aftermarket|unl)|hack|virtual console|gamecube/i.test(n)?-6:0)+(eu&&/Europe|Spain/.test(n)?3:jp&&/Japan/.test(n)?3:/USA|World/.test(n)?2:/Europe/.test(n)?1:0)-(n.match(/\(/g)||[]).length*.1;
 const all=await capList(g.c),best=l=>l.sort((a,b)=>b.s-a.s||where(b.n)-where(a.n)).slice(0,3);
 const same=all.filter(e=>e.n===raw);if(same.length)return same;
 for(const t of new Set([raw,g.t])){const w=capWords(t),j=w.join('');if(!j)continue;const eq=all.filter(e=>e.j===j||[...e.w].sort().join()===[...w].sort().join());if(eq.length)return best(eq.map(e=>({...e,s:1})));
  // Parecido: los números tienen que ser los mismos, para no confundir la segunda parte con la primera.
  const num=l=>l.filter(x=>/^\d+$/.test(x)).sort().join(),q=num(w),A=new Set(w),near=all.map(e=>{if(num(e.w)!==q)return{s:0};const B=new Set(e.w);let k=0,m=0;for(const x of A){m+=x.length;if(B.has(x))k+=x.length}let n=0;for(const x of B)n+=x.length;return{...e,s:w.length>1&&(e.w.join(' ')+' ').startsWith(w.join(' ')+' ')?.9-n/1000:k*2/(m+n)}}).filter(e=>e.s>=.74);if(near.length)return best(near)}
 return[]};
const capTried=new Set();let capBusy=false;
const findCaps=async()=>{if(!NATIVE||capBusy||S.sys.caps===false)return;capBusy=true;await loaded;
 try{for(const g of [...games]){const id=g.id;if(!CAPS[g.c]||urls['cv:'+id]||urls['auto:'+id]||capTried.has(id))continue;let l=[];try{l=await capPick(g)}catch(e){console.warn(e)}
  for(const{repo,n}of l){const get=f=>fetch(`https://raw.githubusercontent.com/libretro-thumbnails/${repo}/master/Named_Boxarts/${encodeURIComponent(f)}`);let r=await get(n+'.png');if(!r.ok)continue;
   let b=await r.blob();if(b.size<300){r=await get((await b.text()).trim());if(!r.ok)continue;b=await r.blob()}   // Algunas solo dicen el nombre de otra.
   if(b.type!=='image/png')b=new Blob([b],{type:'image/png'});await put('auto:'+id,b);fill(true);break}
  capTried.add(id)}}catch{/* Sin internet: se intenta otra vez la próxima vez. */}capBusy=false};
// Cada tarjeta toma la forma de su carátula (ancho entre alto), así la foto la cubre entera. Sin foto, la forma de la caja de esa consola.
const RAT={psp:.8,ps1:1,nes:.73,snes:1.37,n64:1.4,gb:1,gba:1,nds:1.12,wii:.71},rat={};let fitT;
const ratio=g=>urls['cv:'+g.id]?RAT[g.c]:rat[g.id]||RAT[g.c];
const fit=i=>{const c=i.closest('.card'),g=c&&list[+c.dataset.i];if(!g||!i.naturalHeight)return;const r=Math.max(.6,Math.min(1.5,i.naturalWidth/i.naturalHeight));if(Math.abs(ratio(g)-r)<.005)return;rat[g.id]=r;c.style.setProperty('--r',r);cancelAnimationFrame(fitT);fitT=requestAnimationFrame(()=>go(sel,true))};
const cover=g=>{const st=`<span class="strip" style="background:${CON[g.c].c}">${CON[g.c].n}</span>`,t=esc(g.t),m=media('cv:'+g.id),a=!m&&urls['auto:'+g.id];if(m)return st+`<span class="art full">${m}</span>`;if(a)return st+`<span class="art full"><img src="${a.u}" alt="" onload="fit(this)"></span>`;if(g.icon&&!g.a)return st+`<span class="art full" style="background-image:url('${g.art}'),url('${g.icon}')"><b>${t}</b></span>`;return st+`<span class="art" style="--tc:${g.tc||'#fff'};background-image:${pic(g).replace(/"/g,"'")}"><b>${t}</b></span>`};
const thumb=g=>{const m=urls['cv:'+g.id]||urls['auto:'+g.id];return m&&!m.v?`url('${m.u}')`:pic(g).replace(/"/g,"'")};
/* ---------- Pestañas y carrusel ---------- */
let games=NATIVE?[]:GAMES,tab='all',col=null,list=[],sel=0,nin='';   // nin: la consola elegida en la pestaña Nintendo, o todas
const tabOf=c=>NIN.includes(c)?'nin':c;
const TABS=[['all','Todos','home'],['fav','Favoritos','star'],['col','Colecciones','col'],['psp','PSP','psp'],['ps1','PS1','ps1'],['nin','NINTENDO','nin'],['set','Ajustes','gear']];
const drawTabs=()=>{const on=$('#set').hidden?tab:'set';$('#tabs').innerHTML=TABS.map(([k,n,i])=>`<button data-tab="${k}" class="${CON[k]||k==='nin'?'con':k==='set'?'':'solo'}" ${k===on?'aria-current="page"':''} aria-label="${CON[k]?.n||n}">${media('tab:'+k)||I(i)+`<span>${n}</span>`}</button>`).join('');
 const a=$('#tabs [aria-current]'),t=$('#tabs');if(a)t.scrollLeft=a.offsetLeft-t.offsetLeft-(t.clientWidth-a.clientWidth)/2;$('#me').innerHTML=av(me());$('#me').ariaLabel='Perfil: '+me().name};
const fill=(keep)=>{const p=me(),id=keep&&list[sel]?.id;$('#cols').innerHTML='';
 if(tab==='all')list=[...games];else if(tab==='fav')list=games.filter(g=>p.fav.includes(g.id));else if(CON[tab])list=games.filter(g=>g.c===tab);else if(tab==='nin'){if(!NIN.includes(nin))nin='';list=games.filter(g=>nin?g.c===nin:NIN.includes(g.c));$('#cols').innerHTML=['',...NIN].map(c=>`<button class="chip" data-nin="${c}" aria-pressed="${c===nin}">${c?CON[c].n:'Todas'}</button>`).join('')}
 else{const ks=Object.keys(p.cols);if(!ks.includes(col))col=ks[0]||null;list=col?games.filter(g=>p.cols[col].includes(g.id)):[];$('#cols').innerHTML=ks.map(k=>`<button class="chip" data-col="${esc(k)}" aria-pressed="${k===col}">${esc(k)}</button>`).join('')+`<button class="chip" data-newcol>${I('plus')}Nueva</button>`+(col?`<button class="chip" data-delcol>${I('bin')}Borrar</button>`:'')}
 $('#car').innerHTML=list.map((g,i)=>`<button class="card" data-i="${i}" style="--r:${ratio(g)}" aria-label="${esc(g.t)}, ${CON[g.c].n}"><span class="cov">${cover(g)}</span></button>`).join('');
 $('#empty').innerHTML=list.length?'':(!games.length?'<b style="font-size:1.3em;color:var(--ink)">Aún no hay juegos</b>Añade el tuyo y Nexus Emu detecta de qué consola es.':tab==='fav'?'Aún no tienes favoritos. Entra en una consola y pulsa Favorito en un juego.':tab==='col'?(col?'Esta colección está vacía. Añade juegos desde el botón Menú de cada juego.':'Crea una colección para agrupar tus juegos.'):'Aún no hay juegos de '+(CON[tab]?.n||CON[nin]?.n||'Nintendo')+'.')+(tab==='col'?'':`<button class="pill go" data-add>${I('plus')}Añadir juego</button>`);
 const i=list.findIndex(g=>g.id===id);sel=-1;go(i>=0?i:Math.min(2,(list.length-1)>>1),true)};
const left=c=>c.offsetLeft+c.offsetWidth/2-$('#car').clientWidth/2;
const near=(a,v)=>a.reduce((b,x,i)=>Math.abs(x-v)<Math.abs(a[b]-v)?i:b,0);
const go=(i,now)=>{if(!list.length){sel=0;info();return}i=Math.max(0,Math.min(list.length-1,i));const b=now?'auto':'smooth',r=$('#car'),c=r.children;if(me().look.grid){r.style.padding='';mark(i);c[i].scrollIntoView({block:'nearest',behavior:b});return}
 // El hueco de los lados deja centradas la primera y la última, que pueden medir distinto.
 r.style.paddingLeft=`calc(50% - ${c[0].offsetWidth/2}px)`;r.style.paddingRight=`calc(50% - ${c[c.length-1].offsetWidth/2}px)`;r.scrollTo({left:left(c[i]),behavior:b});if(now){mark(i);shape()}};
const mark=i=>{if(i===sel)return;const f=sel>=0;sel=i;$$('.card').forEach((c,j)=>c.toggleAttribute('aria-current',j===i));if(f)tick();info()};
const shape=()=>{if(me().look.grid||!list.length)return;const cs=[...$('#car').children],p=cs.map(left),v=$('#car').scrollLeft,n=near(p,v),o=v<p[n]?n-1:n+1,x=n+(p[o]===undefined?0:(v-p[n])/Math.abs(p[o]-p[n]));
 cs.forEach((c,i)=>{const d=i-x,a=Math.min(1,Math.abs(d)),s=Math.sign(d);c.firstChild.style.transform=`translateX(${s*a*9}%) rotateY(${-s*a*20}deg) scale(${1.1-a*.26})`;c.style.zIndex=99-Math.round(Math.abs(d))});mark(n)};
let raf;$('#car').addEventListener('scroll',()=>{raf||=requestAnimationFrame(()=>{raf=0;shape()})},{passive:true});
new ResizeObserver(()=>{if(list.length&&$('#set').hidden)go(sel,true)}).observe($('#stage'));
const info=()=>{const g=list[sel],p=me();if(!g){$('#info').innerHTML='';return}const f=p.fav.includes(g.id);
 $('#info').innerHTML=`<div class="th" style="background-image:${thumb(g)}"></div><div class="tx"><h1>${esc(g.t)}</h1><p>${[CON[g.c].n,g.code,g.gb,p.saves[g.id]||'Sin partidas de '+p.name].filter(Boolean).map(esc).join(' · ')}</p></div><div class="acts"><button class="pill go" data-a="play">${I('play')}Jugar</button><button class="pill" data-a="menu" aria-label="Menú del juego">${I('menu')}<span>Menú</span></button><button class="pill ${f?'on':''}" data-a="fav" aria-pressed="${f}" aria-label="Favorito">${I('star')}<span>Favorito</span></button></div>`};
const fav=()=>{const g=list[sel],p=me();if(!g)return;const i=p.fav.indexOf(g.id);i<0?p.fav.push(g.id):p.fav.splice(i,1);toast(i<0?'Añadido a favoritos':'Quitado de favoritos');save();tab==='fav'?fill(true):info()};
const play=point=>{const g=list[sel];if(!g)return;if(NATIVE&&!ENG.includes(g.c))return toast('Esta versión aún no tiene esa consola');const ps=S.sys.resume===false?[]:cont[S.cur]?.[g.id]||[];
 if(point===undefined&&ps.length){const fresh=`<button class="item" data-start="-1">${I('back')}<span>Empezar desde el principio<small>Lo que guardaste dentro del juego no se borra</small></span></button>`,bad=ps[0].bad;
  return open(g.t,(bad?`<p class="warn">${I('info')}<span>El juego se bloqueó la última vez que seguiste desde tu último punto. Mejor empieza desde el principio y carga la partida en el juego.</span></p>`+fresh:'')+ps.slice(0,3).map((q,i)=>`<button class="item" data-start="${q.n}">${I('play')}<span>${i?'Seguir desde un punto anterior':'Seguir donde lo dejaste'}<small>${esc(ago(q.t))}${q.bad?' · Bloqueó el juego':''}</small></span></button>`).join('')+(bad?'':fresh))}
 okS();if(host({t:'play',id:g.id,profile:S.cur,point:point??(ps.length?ps[0].n:-1)}))return;const l=$('#launch');$('#lcover').innerHTML=`<span class="cov">${cover(g)}</span>`;l.children[1].textContent=g.t;l.children[2].textContent=`En la app, aquí arranca el juego con ${CON[g.c].m} y las partidas de ${me().name}.`;l.hidden=false;l.lastElementChild.focus({preventScroll:true})};
$('#launch button').onclick=()=>$('#launch').hidden=true;
const open=(t,h)=>{$('#dlg h2').textContent=t;$('#dbody').innerHTML=h;if(!$('#dlg').open){$('#dlg').showModal();document.activeElement?.blur()}},close=()=>$('#dlg').close();
$('#dlg .ico').innerHTML=I('x');$('#find').innerHTML=I('find');
$('#dlg').addEventListener('click',e=>{if(e.target===e.currentTarget)close()});
const item=(a,i,t,s='')=>`<button class="item" data-a="${a}">${I(i)}<span>${t}${s?`<small>${s}</small>`:''}</span></button>`;
const gameMenu=()=>{const g=list[sel];if(!g)return;const p=me();open(g.t,item('cover','img','Cambiar portada','Foto, GIF o video')+(urls['cv:'+g.id]?item('uncover','bin','Quitar mi portada'):'')+Object.keys(p.cols).map(k=>`<button class="item" data-incol="${esc(k)}">${I(p.cols[k].includes(g.id)?'ok':'plus')}<span>${p.cols[k].includes(g.id)?'Quitar de':'Añadir a'} ${esc(k)}</span></button>`).join('')+item('newcol','col','Nueva colección')+(g.c==='wii'?item('wii','pad','Mando de Wii',WMODE[wmode(g)][1]):'')+(g.c==='wii'?'':item('mods','mods',g.c==='psp'?'Trucos y texturas':g.c==='ps1'?'Trucos':'Mods y trucos'))+(NATIVE?item('delgame','bin','Borrar el juego','Tus partidas se quedan guardadas'):'')+item('gset','mon','Ajustes de gráficos'))};
/* ---------- Mods ---------- */
// La Wii: cómo se coge el mando en cada juego. El orden es el mismo que en la app.
const WMODE=[['wiil','De lado','El mando tumbado, como un mando de NES'],['wiiv','Vertical','Solo el mando, apuntando a la pantalla'],['wii','Con Nunchuk','El mando apuntando y el Nunchuk en la otra mano'],['wiic','Mando clásico','Con dos palancas y sin apuntar, para los juegos que lo admiten']];
const wmode=g=>me().wii.m[g.id]??g.wm??2,setWm=(g,i)=>{if(i===(g.wm??2))delete me().wii.m[g.id];else me().wii.m[g.id]=i},gkey=(id,c)=>c.startsWith('wii')?id+'|'+c:id;
const wiiDlg=g=>open('Mando de Wii',`<p class="hint">Cómo se coge en ${esc(g.t)}. Nexus Emu ya pone el que le va a cada juego. También se cambia en la pausa.</p>`+WMODE.map(([,n,s],i)=>`<button class="item" data-wm="${i}" ${wmode(g)===i?'aria-current="true"':''}>${I(wmode(g)===i?'ok':'pad')}<span>${n}${i===(g.wm??2)?' · el suyo':''}<small>${s}</small></span></button>`).join(''));
let modFor='';const modsOf=id=>S.mods[id]??={p:[],c:[],tex:true};
const modRow=(t,s,on,k,i)=>`<div class="row"><span>${esc(t)}<small>${s}</small></span><input type="checkbox" class="sw" data-modsw="${k}" data-i="${esc(i)}" aria-label="${esc(t)}" ${on?'checked':''}><button class="pill" data-mod="del" data-k="${k}" data-n="${esc(i)}" aria-label="Borrar ${esc(t)}">${I('bin')}</button></div>`;
const modsDlg=()=>{const g=list[sel];if(!g)return;modFor=g.id;const m=modsOf(g.id),f=modLib[g.id]||{p:[]},nin=NIN.includes(g.c),psp=g.c==='psp';
 open(psp?'Trucos y texturas':nin?'Mods y trucos':'Trucos',`<div id="mods">`+(nin?f.p.map(n=>modRow(n,'Parche',m.p.includes(n),'p',n)).join('')+`<button class="item" data-mod="file">${I('plus')}<span>Añadir un parche<small>.ips, .ups o .bps. El juego original no se toca</small></span></button>`:'')
 +(psp?(f.tex?modRow('Texturas','Gastan más memoria',m.tex!==false,'t','texturas'):'')+`<button class="item" data-mod="file">${I('plus')}<span>${f.tex?'Cambiar las texturas':'Añadir un mod o texturas'}<small>Un .zip con TEXTURES, SAVEDATA o los dos</small></span></button>`:'')
 +m.c.map((c,i)=>modRow(c.n,'Truco',c.on,'c',i)).join('')+`<button class="item" data-mod="cheat">${I('plus')}<span>Añadir un truco<small>${{psp:'Código CWCheat',ps1:'Código GameShark',n64:'Código GameShark',nds:'Código Action Replay',nes:'Código Game Genie'}[g.c]||'Código Game Genie o Action Replay'}</small></span></button>`
 +(nin&&f.p.length?'<p class="sub" style="padding-top:10px">Con un parche encendido, los puntos guardados van aparte: los de antes vuelven al apagarlo.</p>':'')+'</div>')};
const cheatDlg=()=>{open('Nuevo truco',`<div style="display:grid;gap:12px;padding-top:10px"><input type="text" id="chn" maxlength="40" placeholder="Nombre, como Vidas infinitas" aria-label="Nombre del truco"><textarea id="chc" rows="4" placeholder="Pega aquí el código" aria-label="Código"></textarea><button class="pill go" id="cho">Guardar</button></div>`);
 for(const e of[$('#chn'),$('#chc')])e.onkeydown=k=>{if(k.key!=='Escape')k.stopPropagation()};
 $('#cho').onclick=()=>{const n=$('#chn').value.trim()||'Truco',c=$('#chc').value.trim(),psp=games.find(g=>g.id===modFor)?.c==='psp';if(!c)return toast('Falta el código');if(psp&&!/0x[0-9a-f]+\s+0x[0-9a-f]+/i.test(c))return toast('Los de PSP son líneas como 0x20123456 0x00000063');
  modsOf(modFor).c.push({n,code:psp?c:c.replace(/\s*\n\s*/g,'+'),on:true});save();if(pz){close();flush();tell('apply');drawPause()}else modsDlg();toast('Truco guardado')}};
const modAct=d=>{const m=modsOf(modFor);if(d.mod==='file')return host({t:'importmod',id:modFor})||toast('En la app, aquí eliges el archivo');if(d.mod==='cheat')return cheatDlg();
 if(d.k==='c'){m.c.splice(+d.n,1);save();return modsDlg()}m.p=m.p.filter(x=>x!==d.n);save();host({t:'delmod',id:modFor,name:d.n})};
document.addEventListener('change',e=>{const d=e.target.dataset;if(!d.modsw)return;const m=modsOf(modFor),on=e.target.checked;tick();if(d.modsw==='c')m.c[+d.i].on=on;else if(d.modsw==='t')m.tex=on;else m.p=on?[...m.p,d.i]:m.p.filter(x=>x!==d.i);save()});
const profiles=()=>open('¿Quién juega?',S.pr.map(p=>`<button class="item" data-pr="${p.id}">${av(p,40)}<span>${esc(p.name)}<small>${(n=>n?n+(n>1?' partidas':' partida'):'Sin partidas')(Object.keys(p.saves).length)}${p.id===S.cur?' · En uso':''}</small></span>${p.id===S.cur?I('ok'):''}</button>`).join('')+item('newpr','plus','Nuevo perfil','Con sus propias partidas')+item('editpr','user','Editar mi perfil'));
const ask=(t,v,cb)=>{open(t,`<div style="display:grid;gap:12px;padding-top:10px"><input type="text" id="askv" maxlength="24" value="${esc(v)}" aria-label="${esc(t)}"><button class="pill go" id="asko">Guardar</button></div>`);const f=()=>{const x=$('#askv').value.trim();if(!x)return toast('Escribe un nombre');close();cb(x)};$('#asko').onclick=f;$('#askv').onkeydown=e=>{e.stopPropagation();if(e.key==='Enter')f()};$('#askv').focus()};
const newCol=()=>ask('Nueva colección','',n=>{const p=me();if(p.cols[n])return toast('Ya existe');p.cols[n]=[];if(tab!=='col'&&list[sel])p.cols[n].push(list[sel].id);else col=n;save();fill(true);toast('Colección creada')});
const ENG=['psp','ps1',...NIN];   // motores que ya incluye la app
const size=b=>b>=1e9?(b/1e9).toFixed(1).replace('.',',')+' GB':Math.max(1,Math.round(b/1e6))+' MB';
const ago=t=>{const d=new Date(t*1e3),n=new Date(),h=(n-d)/36e5;return 'Guardado '+(h<1?'hace un momento':h<24&&d.getDate()===n.getDate()?`hace ${Math.floor(h)} h`:h<48?'ayer':'el '+d.toLocaleDateString('es',{day:'numeric',month:'short'}))};
/* Añadir juegos: en la app se encarga iOS; en la vista previa se enseña cómo queda */
const addGame=()=>{if(host({t:'import'}))return;const f=$('#file');f.accept='';f.value='';f.multiple=true;fileCb=null;f.click()};
const guess=n=>/\.nes$/i.test(n)?'nes':/\.s[fm]c$/i.test(n)?'snes':/\.[znv]64$/i.test(n)?'n64':/\.gbc?$/i.test(n)?'gb':/\.gba$/i.test(n)?'gba':/\.nds$/i.test(n)?'nds':/\.(wbfs|rvz|wia|gcz|ciso|wad|dol)$/i.test(n)?'wii':/\.(cue|bin|img)$/i.test(n)?'ps1':/\.(iso|cso|chd|pbp|zip|7z)$/i.test(n)?'psp':null;
const demoAdd=fs=>{let last,bad;for(const f of fs){const c=guess(f.name);if(!c){bad=f.name;continue}last={id:'nuevo'+Date.now()+f.name,t:f.name.replace(/\.[^.]+$/,''),c,code:'Vista previa',gb:size(f.size)};games=[...games,last]}if(last){nin='';setTab(tabOf(last.c));go(list.indexOf(last),true);toast('Juego añadido a '+CON[last.c].n)}else if(bad)toast(bad+' no es un juego que Nexus Emu reconozca')};
const search=()=>{open('Buscar',`<div style="padding:10px 0"><input type="text" id="q" placeholder="Nombre del juego" aria-label="Nombre del juego"></div><div id="res"></div>`);const f=()=>{const n=s=>s.normalize('NFD').replace(/[\u0300-\u036f]/g,'').toLowerCase(),r=games.filter(g=>n(g.t).includes(n($('#q').value)));$('#res').innerHTML=r.map(g=>`<button class="item" data-goto="${esc(g.id)}">${I(g.c)}<span>${esc(g.t)}<small>${CON[g.c].n}</small></span></button>`).join('')||'<p style="padding:10px 0">No hay ningún juego con ese nombre.</p>'};$('#q').oninput=f;$('#q').onkeydown=e=>{if(e.key!=='Escape')e.stopPropagation()};f();$('#q').focus()};
const setTab=k=>{if(k==='set')return openSet();$('#set').hidden=true;$('#home').hidden=false;tab=k;drawTabs();fill()};
const swap=id=>{S.cur=id;save();music();look();drawTabs();fill();okS();toast('Hola, '+me().name)};
document.addEventListener('click',e=>{const b=e.target.closest('button');if(!b)return;const d=b.dataset;
 if(d.tab){tick();setTab(d.tab)}else if(d.i!==undefined){+d.i===sel?play():go(+d.i)}
 else if(d.col){col=d.col;fill()}else if(d.nin!==undefined){nin=d.nin;fill()}else if(d.start){close();play(+d.start)}else if('delcol' in d)sure('¿Borrar la colección '+esc(col)+'?','Los juegos no se borran.',()=>{delete me().cols[col];col=null;save();fill();toast('Colección borrada')});else if(d.mod)modAct(d);else if('newcol' in d)newCol();else if('add' in d)addGame();
 else if(d.pr){close();if(d.pr!==S.cur)swap(d.pr)}
 else if(d.goto){close();const g=games.find(g=>g.id===d.goto);nin='';setTab(tabOf(g.c));go(list.indexOf(g),true)}
 else if(d.incol){const a=me().cols[d.incol],id=list[sel].id,i=a.indexOf(id);i<0?a.push(id):a.splice(i,1);save();if(tab==='col'){close();fill(true)}else gameMenu()}
 else if(d.wm){const g=list[sel];setWm(g,+d.wm);save();okS();wiiDlg(g)}
 else if(b.closest('#info,#dlg'))({wii:()=>wiiDlg(list[sel]),play:()=>play(),menu:gameMenu,fav,newcol:newCol,mods:()=>modsDlg(),delgame(){const g=list[sel];sure('¿Borrar '+esc(g.t)+'?','Se borra el archivo del juego de este iPhone. No se puede deshacer.',()=>host({t:'delgame',id:g.id}))},gset(){close();openSet('gra')},
  cover(){const g=list[sel];pick('image/*,video/*',async f=>{await put('cv:'+g.id,f);close();fill(true)})},async uncover(){await del('cv:'+list[sel].id);close();fill(true)},
  newpr(){ask('Nuevo perfil','',n=>{const p=mk('p'+Date.now(),n,['#f2b880','#d79ad0','#8fd6d1','#e58f8f','#c9c46b'][S.pr.length%5]);S.pr.push(p);swap(p.id)})},editpr(){close();openSet('per','perfil')}}[d.a]||(()=>{}))()});
$('#me').onclick=profiles;$('#find').onclick=search;$('#add').onclick=addGame;$('#add').innerHTML=I('plus');$('#brand').onclick=()=>runIntro();
// Nada de ampliar la pantalla con dos dedos ni con dos toques.
for(const t of['gesturestart','gesturechange','dblclick'])document.addEventListener(t,e=>e.preventDefault(),{passive:false});
document.addEventListener('touchmove',e=>{if(e.touches.length>1&&!e.target.closest('.tb'))e.preventDefault()},{passive:false});
/* ---------- Hora y batería ---------- */
const clock=()=>{const d=new Date(),h=d.getHours();$('#clock').textContent=(S.sys.h24?String(h).padStart(2,'0'):h%12||12)+':'+String(d.getMinutes()).padStart(2,'0')};clock();setInterval(clock,5000);
const bat=v=>$('#bat').innerHTML=v==null?'':`<i style="--p:${v}%"></i>${v}%`;
navigator.getBattery?.().then(b=>{const f=()=>bat(Math.round(b.level*100));f();b.onlevelchange=f}).catch(()=>{});
let cont={},modLib={},files=[],crash='',fresh=null;   // tras importar: el error, o '' si fue bien
window.Nexus={setBattery:bat,busy:m=>toast(m,1e9),touch(j){const o=JSON.parse(j),t=me().touchg?.[gkey(o.g,o.c)]||(me().touch[o.c]??={size:100,op:75,pos:{}});if(o.sk){t.scr??={};if(o.scr.length)t.scr[o.sk]=o.scr;else delete t.scr[o.sk]}else t[o.k||'pos']=o.pos;save();if(!$('#set').hidden)drawSet()},imported:e=>{fresh=e},modAdded:e=>toast(e||'Añadido. Ya está encendido'),setState(j){try{const o=JSON.parse(j);if(o.pr?.length)S={...S,...o,g:{crop:true,btn:'Cristal',...o.g},sys:{caps:true,rot:true,...o.sys}};norm();clock();look();drawTabs();fill()}catch{}},
 setLibrary(j){const o=JSON.parse(j),old=new Set(games.map(g=>g.id));files=o.files||[];crash=o.crash||'';cont=o.cont||{};const was=modLib;modLib=o.mods||{};if(modFor)for(const f of modLib[modFor]?.p||[])if(!was[modFor]?.p.includes(f)&&!modsOf(modFor).p.includes(f)){modsOf(modFor).p.push(f);save()}games=o.games.map(g=>({...g,t:g.t.includes('_')?g.t.replace(/_+/g,' ').replace(/\s*[([][^)\]]*[)\]]/g,'').trim()||g.t:g.t,gb:size(g.bytes),icon:g.pic?'icono/'+encodeURIComponent(g.id):'',art:'fondo/'+encodeURIComponent(g.id)})).sort((a,b)=>a.t.localeCompare(b.t,'es'));for(const p of S.pr)p.saves=Object.fromEntries(Object.entries(o.saves[p.id]||{}).map(([k,t])=>[k,ago(t)]));const no=!me().fav.some(f=>games.some(g=>g.id===f));if(no&&tab==='fav'&&games.length){tab=tabOf(games[0].c);drawTabs()}fill(true);hints();if(!$('#set').hidden)drawSet();findCaps();
  if(modFor&&$('#dlg').open&&$('#mods'))modsDlg();
  if(fresh!=null){const n=games.filter(g=>!old.has(g.id)),e=fresh;fresh=null;if(n.length){if($('#dlg').open)close();nin='';setTab(tabOf(n[0].c));go(list.findIndex(g=>g.id===n[0].id),true);toast(e||(n.length>1?n.length+' juegos añadidos':'Añadido a '+CON[n[0].c].n))}else toast(e||'No se encontró ningún juego en ese archivo')}},
 wake:wakeUp,
 visible(v){songOn=v;music();document.querySelectorAll('video').forEach(x=>v?x.play().catch(()=>{}):x.pause());root.classList.toggle('away',!v)},
 start(){boot()}};
/* ---------- Animación de entrada ---------- */
let turned=false;const shell=m=>{if(parent!==window)parent.postMessage('nx:'+m,'*')};addEventListener('message',e=>{if(e.source===parent&&e.data?.nx==='safe'){turned=e.data.on;root.classList.toggle('turned',turned);root.style.setProperty('--sl',e.data.l+'px');root.style.setProperty('--sr',e.data.r+'px')}});shell('ready');
let turnT;let introT;const runIntro=()=>{clearTimeout(turnT);turnT=setTimeout(()=>shell('turn'),2500);const n=$('#intro');n.hidden=false;n.getAnimations({subtree:true}).forEach(a=>a.cancel());n.classList.remove('run');$('#logo').getAnimations().forEach(a=>a.cancel());void n.offsetWidth;$('#app').inert=true;n.classList.add('run');chime();clearTimeout(introT);introT=setTimeout(endIntro,matchMedia('(prefers-reduced-motion:reduce)').matches?600:3300)};
const endIntro=()=>{clearTimeout(introT);clearTimeout(turnT);shell('turn');const n=$('#intro');if(n.hidden||n.dataset.x)return;n.dataset.x=1;const a=$('#logo svg').getBoundingClientRect(),b=$('#brand img').getBoundingClientRect(),o={duration:620,easing:'cubic-bezier(.6,0,.2,1)',fill:'forwards'};
 $('#word').animate([{opacity:1},{opacity:0}],{duration:220,fill:'forwards'});$('#logo svg').animate([{transform:'none',transformOrigin:'0 0'},{transformOrigin:'0 0',transform:`translate(${b.x-a.x}px,${b.y-a.y}px) scale(${b.width/a.width})`}],o);
 n.animate([{backgroundColor:'#0000',backgroundImage:getComputedStyle(n).backgroundImage},{backgroundImage:'none'}],{duration:260,fill:'forwards',delay:200});setTimeout(()=>{$('#app').inert=false},260);
 setTimeout(()=>{n.hidden=true;delete n.dataset.x;n.getAnimations({subtree:true}).forEach(a=>a.cancel())},680)};
$('#intro').onclick=endIntro;

/* ---------- Deslizar con la vista girada (solo en la vista previa web) ---------- */
let dr=null,iner;
const scroller=(t,h)=>{for(let e=t;e&&e!==document;e=e.parentElement){const o=getComputedStyle(e);if(h?e.scrollWidth>e.clientWidth+2&&/auto|scroll/.test(o.overflowX):e.scrollHeight>e.clientHeight+2&&/auto|scroll/.test(o.overflowY))return e}return null};
document.addEventListener('touchstart',e=>{cancelAnimationFrame(iner);dr=null;if(!turned||e.touches.length>1||e.target.closest('input,.tb'))return;const t=e.touches[0];dr={x:t.clientX,y:t.clientY,t:e.target,v:0}},{passive:true});
document.addEventListener('touchmove',e=>{if(!dr)return;const t=e.touches[0],now=performance.now();
 if(!dr.on){const x=t.clientX-dr.x,y=t.clientY-dr.y;if(Math.hypot(x,y)<8)return;dr.h=Math.abs(x)>Math.abs(y);dr.el=scroller(dr.t,dr.h);dr.on=true;dr.p=dr.h?t.clientX:t.clientY;dr.at=now;if(dr.el)dr.el.style.scrollSnapType='none'}
 e.preventDefault();if(!dr.el)return;const p=dr.h?t.clientX:t.clientY,d=dr.p-p;dr.el[dr.h?'scrollLeft':'scrollTop']+=d;dr.v=dr.v*.6+d/Math.max(1,now-dr.at)*.4;dr.p=p;dr.at=now},{passive:false});
const endDrag=()=>{const d=dr;dr=null;if(!d?.on||!d.el)return;const k=d.h?'scrollLeft':'scrollTop';
 if(d.el.id==='car'&&!me().look.grid){const ps=[...d.el.children].map(left),a=d.el[k],b=ps[near(ps,a+d.v*170)],t0=performance.now(),f=()=>{const q=Math.min(1,(performance.now()-t0)/320);d.el[k]=a+(b-a)*(1-(1-q)**3);if(q<1)iner=requestAnimationFrame(f);else d.el.style.scrollSnapType=''};f();return}
 let v=d.v*16;const f=()=>{d.el[k]+=v;v*=.95;if(Math.abs(v)>.3)iner=requestAnimationFrame(f);else d.el.style.scrollSnapType=''};f()};
document.addEventListener('touchend',endDrag);document.addEventListener('touchcancel',endDrag);
