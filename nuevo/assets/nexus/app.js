const $=s=>document.querySelector(s),$$=s=>[...document.querySelectorAll(s)],root=document.documentElement;
const esc=s=>String(s).replace(/[&<>"']/g,c=>'&#'+c.charCodeAt(0)+';');
const NATIVE=!!window.webkit?.messageHandlers?.nexus;   // dentro de la app, no en la vista previa
const host=m=>{try{webkit.messageHandlers.nexus.postMessage(m);return true}catch{return false}};   // puente con la app de iPhone
/* ---------- Datos guardados ---------- */
const LOOK={h:140,s:56,k:72,veil:45,refl:true,grid:false,tint:false};
const mk=(id,name,c)=>({id,name,c,fav:[],cols:{},saves:{},look:{...LOOK}});
let S={cur:'p1',intro:true,snd:true,uiv:60,
 pr:[Object.assign(mk('p1','Jugador 1','#a9d18e'),{fav:['faro','turbo','tinta','pulso','deriva','isla'],cols:{'Para viajes':['tinta','ultima','mono'],'Con amigos':['turbo','pulso']},saves:{faro:'Guardado hace 2 horas',turbo:'Guardado ayer',pulso:'Guardado el domingo'}}),mk('p2','Invitado','#8fb8de')],
 pad:'ps5',map:{},vib:true,vibp:80,touch:{},g:{res:'2x',fil:'Suave',asp:'Original',fps:false,skip:false,smooth:true},sys:{caps:true,auto:true,resume:true,awake:true},a:{vol:100,mute:false},n:{on:false,nick:'Jugador'}};
try{const o=JSON.parse(localStorage.nexus1);if(o&&o.pr)S={...S,...o}}catch{}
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
let ac;const tone=(f,t=0,d=.08,v=.05,type='sine')=>{if(!S.snd)return;try{ac??=new (window.AudioContext||webkitAudioContext)();if(ac.state==='suspended')ac.resume();const o=ac.createOscillator(),g=ac.createGain(),a=ac.currentTime+t;o.type=type;o.frequency.value=f;g.gain.setValueAtTime(0,a);g.gain.linearRampToValueAtTime(v*S.uiv/60,a+.012);g.gain.exponentialRampToValueAtTime(.0001,a+d);o.connect(g).connect(ac.destination);o.start(a);o.stop(a+d+.02)}catch{}};
// La canción del menú, una por perfil. En el iPhone el volumen de <audio> no se puede tocar, así que pasa por WebAudio.
let song,songGain,songOn=true,songKey='';
const songVol=()=>(me().look.mv??50)/100;
const music=()=>{const m=urls['mus:'+S.cur],want=m&&songOn&&!document.hidden&&$('#intro').hidden&&songVol()>0;
 if(!want){song?.pause();if(!m&&song){song.removeAttribute('src');songKey=''}return}
 if(!song){song=new Audio();song.loop=true;song.onerror=()=>{if(songKey)toast('Esa canción no se puede abrir. Prueba con un .mp3 o un .m4a')};
  try{ac??=new (window.AudioContext||webkitAudioContext)();songGain=ac.createGain();ac.createMediaElementSource(song).connect(songGain).connect(ac.destination)}catch{songGain=null}}
 if(songKey!==m.u){songKey=m.u;song.src=m.u}
 if(ac?.state==='suspended')ac.resume();
 if(songGain){const t=ac.currentTime;songGain.gain.cancelScheduledValues(t);songGain.gain.setValueAtTime(songGain.gain.value,t);songGain.gain.linearRampToValueAtTime(songVol(),t+.4)}else song.volume=songVol();
 if(song.paused)song.play().catch(()=>{})};
document.addEventListener('visibilitychange',music);document.addEventListener('pointerdown',()=>{if(song?.paused||ac?.state==='suspended'||!song)music()});
new MutationObserver(music).observe($('#intro'),{attributes:true,attributeFilter:['hidden']});
const tick=()=>tone(620,0,.05,.025),okS=()=>{tone(520);tone(780,.07,.12)},chime=()=>[[196,.3,1.6],[293.7,.7,1.5],[392,1.1,1.4],[587.3,1.5,1.5],[784,1.75,1.6]].forEach(([f,t,d])=>tone(f,t,d,.05,'triangle'));
let toastT;const toast=(m,ms=Math.max(2600,m.length*70))=>{const t=$('#toast');t.textContent=m;t.classList.add('on');clearTimeout(toastT);if(ms<1e6)toastT=setTimeout(()=>t.classList.remove('on'),ms)};
/* ---------- Aspecto ---------- */
const nebula=()=>{const c=$('#neb'),w=c.width=256,h=c.height=144,x=c.getContext('2d'),L=me().look,im=x.createImageData(w,h);
 const g=[];for(let i=0;i<4096;i++)g[i]=Math.abs(Math.sin(i*127.1+311.7)*43758.5453)%1;
 const n=(a,b)=>{const X=Math.floor(a),Y=Math.floor(b),f=a-X,e=b-Y,q=(i,j)=>g[(i*57+j*131)&4095],u=f*f*(3-2*f),v=e*e*(3-2*e);return (q(X,Y)*(1-u)+q(X+1,Y)*u)*(1-v)+(q(X,Y+1)*(1-u)+q(X+1,Y+1)*u)*v};
 const fb=(a,b)=>n(a,b)*.5+n(a*2,b*2)*.26+n(a*4,b*4)*.14+n(a*8,b*8)*.1;
 const hue=(l,s)=>{const f=k=>{k=(k+L.h/30)%12;return l-s*Math.min(l,1-l)*Math.max(-1,Math.min(k-3,9-k,1))};return[f(0)*255,f(8)*255,f(4)*255]},col=hue(.44,L.s/100),hi=hue(.72,L.s/100);
 for(let y=0;y<h;y++)for(let i=0;i<w;i++){const a=i/34,b=y/30,q=fb(a+3,b+9),r=fb(a+q*2.6,b+q*2.2+4),v=Math.max(0,1-Math.abs(r-.5)*4.6)*Math.max(0,fb(a*.5+20,b*.5)*2.3-.86),z=(y*w+i)*4,m=Math.min(1,v*v);for(let c=0;c<3;c++)im.data[z+c]=col[c]*(1-m)+hi[c]*m;im.data[z+3]=Math.min(255,(v*.6+r*.1)*255*(1.15-L.k/250))}
 x.putImageData(im,0,0);x.fillStyle='#fff';for(let i=0;i<70;i++){x.globalAlpha=.2+g[i]*.6;x.fillRect(g[i+90]*w,g[i+300]*h,.7,.7)}};
let nebT;const look=()=>{const L=me().look,s=root.style;s.setProperty('--h',L.h);s.setProperty('--s',L.s+'%');s.setProperty('--k',L.k/100);
 const bg=media('bg:'+S.cur),c=$('#custom');if(c.dataset.k!==(urls['bg:'+S.cur]?.u||'')){c.dataset.k=urls['bg:'+S.cur]?.u||'';c.innerHTML=bg}
 s.setProperty('--veil',bg?L.veil/100:0);root.classList.toggle('refl',L.refl);root.classList.toggle('tint',L.tint);$('#stage').classList.toggle('grid',L.grid);$('#neb').hidden=!!bg;clearTimeout(nebT);nebT=setTimeout(nebula,60)};
const av=(p,z=34)=>`<span class="av" style="--c:${p.c};--z:${z}">${media('av:'+p.id)||esc(p.name[0]||'?').toUpperCase()}</span>`;
/* ---------- Portadas ---------- */
const BG={psp:'linear-gradient(#2c4a3a,#0c1612)',vita:'linear-gradient(#1c4d8c,#0b1a30)',ps1:'linear-gradient(#5b5f66,#17191c)',nes:'linear-gradient(#7d2a27,#1d0c0b)',snes:'linear-gradient(#4f4680,#15121f)',gb:'linear-gradient(#4c632e,#131a0b)',gba:'linear-gradient(#37377d,#0f0f22)',nds:'linear-gradient(#46545e,#12171a)'};
const pic=g=>g.a||(g.icon?`url('${g.icon}'),${BG[g.c]}`:BG[g.c]);
// Las carátulas salen de la colección pública de libretro, la misma que usa RetroArch, y se quedan guardadas.
const CAPS={nes:['Nintendo_-_Nintendo_Entertainment_System'],snes:['Nintendo_-_Super_Nintendo_Entertainment_System'],gb:['Nintendo_-_Game_Boy_Color','Nintendo_-_Game_Boy'],gba:['Nintendo_-_Game_Boy_Advance'],nds:['Nintendo_-_Nintendo_DS'],ps1:['Sony_-_PlayStation']};
const capNames=g=>{const raw=g.id.split('/').pop().replace(/\.[^.]+$/,'').replace(/[&*/:`<>?\\|"]/g,'_').trim(),base=raw.replace(/\s*[([][^)\]]*[)\]]/g,'').trim();
 const eu=/europe|pal|spain|\(e\)|sces|sles/i.test(raw),jp=/japan|ntsc-j|\(j\)|slps|scps/i.test(raw),r=['USA','Europe','USA, Europe','World','Japan, USA','Japan','Spain'];if(eu)r.unshift('Europe');if(jp)r.unshift('Japan');
 return base?[...new Set([raw,...r.map(x=>`${base} (${x})`),`${base} (Europe) (En,Fr,De,Es,It)`,`${base} (USA) (En,Fr,Es)`])]:[raw]};
const capTried=new Set();let capBusy=false;
const findCaps=async()=>{if(!NATIVE||capBusy||S.sys.caps===false)return;capBusy=true;await loaded;
 try{for(const g of [...games]){const id=g.id;if(!CAPS[g.c]||urls['cv:'+id]||urls['auto:'+id]||capTried.has(id))continue;
  search:for(const n of capNames(g))for(const repo of CAPS[g.c]){const get=f=>fetch(`https://raw.githubusercontent.com/libretro-thumbnails/${repo}/master/Named_Boxarts/${encodeURIComponent(f)}`);let r=await get(n+'.png');if(!r.ok)continue;
   let b=await r.blob();if(b.size<300){r=await get((await b.text()).trim());if(!r.ok)continue;b=await r.blob()}   // Algunas solo dicen el nombre de otra.
   if(b.type!=='image/png')b=new Blob([b],{type:'image/png'});await put('auto:'+id,b);fill(true);break search}
  capTried.add(id)}}catch{/* Sin internet: se intenta otra vez la próxima vez. */}capBusy=false};
// Cada tarjeta toma la forma de su carátula (ancho entre alto), así la foto la cubre entera. Sin foto, la forma de la caja de esa consola.
const RAT={psp:.8,vita:.8,ps1:1,nes:.73,snes:1.37,gb:1,gba:1,nds:1.12},rat={};let fitT;
const ratio=g=>urls['cv:'+g.id]?RAT[g.c]:rat[g.id]||RAT[g.c];
const fit=i=>{const c=i.closest('.card'),g=c&&list[+c.dataset.i];if(!g||!i.naturalHeight)return;const r=Math.max(.6,Math.min(1.5,i.naturalWidth/i.naturalHeight));if(Math.abs(ratio(g)-r)<.005)return;rat[g.id]=r;c.style.setProperty('--r',r);cancelAnimationFrame(fitT);fitT=requestAnimationFrame(()=>go(sel,true))};
const cover=g=>{const st=`<span class="strip" style="background:${CON[g.c].c}">${CON[g.c].n}</span>`,t=esc(g.t),m=media('cv:'+g.id),a=!m&&urls['auto:'+g.id];if(m)return st+`<span class="art full">${m}</span>`;if(a)return st+`<span class="art full"><img src="${a.u}" alt="" onload="fit(this)"></span>`;if(g.icon&&!g.a)return st+`<span class="art full" style="background-image:url('${g.art}'),url('${g.icon}')"><b>${t}</b></span>`;return st+`<span class="art" style="--tc:${g.tc||'#fff'};background-image:${pic(g).replace(/"/g,"'")}"><b>${t}</b></span>`};
const thumb=g=>{const m=urls['cv:'+g.id]||urls['auto:'+g.id];return m&&!m.v?`url('${m.u}')`:pic(g).replace(/"/g,"'")};
/* ---------- Pestañas y carrusel ---------- */
let games=NATIVE?[]:GAMES,tab='fav',col=null,list=[],sel=0,nin='';   // nin: la consola elegida en la pestaña Nintendo, o todas
const tabOf=c=>NIN.includes(c)?'nin':c;
const TABS=[['fav','Favoritos','star'],['psp','PSP','psp'],['vita','VITA','vita'],['ps1','PS1','ps1'],['nin','NINTENDO','nin'],['col','Colecciones','col'],['set','Ajustes','gear']];
const drawTabs=()=>{const on=$('#set').hidden?tab:'set';$('#tabs').innerHTML=TABS.map(([k,n,i])=>`<button data-tab="${k}" class="${CON[k]||k==='nin'?'con':k==='set'?'':'solo'}" ${k===on?'aria-current="page"':''} aria-label="${CON[k]?.n||n}">${media('tab:'+k)||I(i)+`<span>${n}</span>`}</button>`).join('');
 const a=$('#tabs [aria-current]'),t=$('#tabs');if(a)t.scrollLeft=a.offsetLeft-t.offsetLeft-(t.clientWidth-a.clientWidth)/2;$('#me').innerHTML=av(me());$('#me').ariaLabel='Perfil: '+me().name};
let rows=[];const last={};   // rows: las filas del carrusel. Solo hay varias en Nintendo > Todas, una por consola. last: dónde se quedó cada una
const fill=(keep)=>{const p=me(),id=keep&&list[sel]?.id;$('#cols').innerHTML=tab==='vita'?`<button class="chip note" data-vita>${I('info')}PS Vita necesita activar JIT. Ver cómo</button>`:'';
 if(tab==='fav')list=games.filter(g=>p.fav.includes(g.id));else if(CON[tab])list=games.filter(g=>g.c===tab);else if(tab==='nin'){const has=NIN.filter(c=>games.some(g=>g.c===c));if(!has.includes(nin))nin='';list=games.filter(g=>nin?g.c===nin:NIN.includes(g.c)).sort((a,b)=>NIN.indexOf(a.c)-NIN.indexOf(b.c));if(has.length>1)$('#cols').innerHTML=['',...has].map(c=>`<button class="chip" data-nin="${c}" aria-pressed="${c===nin}">${c?CON[c].n:'Todas'}</button>`).join('')}
 else{const ks=Object.keys(p.cols);if(!ks.includes(col))col=ks[0]||null;list=col?games.filter(g=>p.cols[col].includes(g.id)):[];$('#cols').innerHTML=ks.map(k=>`<button class="chip" data-col="${esc(k)}" aria-pressed="${k===col}">${esc(k)}</button>`).join('')+`<button class="chip" data-newcol>${I('plus')}Nueva</button>`}
 const cs=[...new Set(list.map(g=>g.c))],many=tab==='nin'&&!nin&&cs.length>1;rows=many?cs.map(c=>list.map((g,i)=>g.c===c?i:-1).filter(i=>i>=0)):[list.map((g,i)=>i)];
 $('#stage').classList.toggle('many',many);
 $('#car').innerHTML=!list.length?'':rows.map(r=>`<div class="shelf">${r.map(i=>{const g=list[i];return `<button class="card" data-i="${i}" style="--r:${ratio(g)}" aria-label="${esc(g.t)}, ${CON[g.c].n}"><span class="cov">${cover(g)}</span></button>`}).join('')}</div>`).join('');
 $('#rail').innerHTML=many?rows.map((r,k)=>`<button data-row="${k}" aria-label="${CON[list[r[0]].c].n}"></button>`).join(''):'';
 $('#empty').innerHTML=list.length?'':(!games.length?'<b style="font-size:1.3em;color:var(--ink)">Aún no hay juegos</b>Añade el tuyo y Nexus Emu detecta de qué consola es.':tab==='fav'?'Aún no tienes favoritos. Entra en una consola y pulsa Favorito en un juego.':tab==='col'?(col?'Esta colección está vacía. Añade juegos desde el botón Menú de cada juego.':'Crea una colección para agrupar tus juegos.'):'No hay juegos de '+(CON[tab]?.n||'Nintendo')+'.')+(tab==='col'?'':`<button class="pill go" data-add>${I('plus')}Añadir juego</button>`);
 const i=list.findIndex(g=>g.id===id);sel=-1;if(many)rows.forEach((r,k)=>{const i=r.find(i=>list[i].id===last[list[i].c]);place(k,i??r[0])});go(i>=0?i:many?rows[0].find(i=>list[i].id===last[list[i].c])??0:Math.min(2,(list.length-1)>>1),true)};
const shelves=()=>$$('.shelf'),rowOf=i=>rows.findIndex(r=>r.includes(i));
const left=c=>c.offsetLeft+c.offsetWidth/2-c.parentNode.clientWidth/2,topOf=r=>r.offsetTop+r.offsetHeight/2-$('#car').clientHeight/2;
const near=(a,v)=>a.reduce((b,x,i)=>Math.abs(x-v)<Math.abs(a[b]-v)?i:b,0);
// El hueco de los lados deja centradas la primera y la última, que pueden medir distinto.
const place=(k,i,b='auto')=>{const r=shelves()[k],c=r.children;r.style.paddingLeft=`calc(50% - ${c[0].offsetWidth/2}px)`;r.style.paddingRight=`calc(50% - ${c[c.length-1].offsetWidth/2}px)`;r.scrollTo({left:left(c[rows[k].indexOf(i)]),behavior:b})};
const go=(i,now)=>{if(!list.length){sel=0;info();return}i=Math.max(0,Math.min(list.length-1,i));const b=now?'auto':'smooth';if(me().look.grid){mark(i);$$('.card')[i].scrollIntoView({block:'nearest',behavior:b});return}
 const k=rowOf(i);if(now)rows.forEach((r,j)=>{if(j!==k)place(j,r.find(i=>list[i].id===last[list[i].c])??r[0])});place(k,i,b);$('#car').scrollTo({top:topOf(shelves()[k]),behavior:b});if(now){mark(i);shape()}};
// Arriba y abajo: de una consola a la de al lado, en el juego donde se quedó.
const goRow=k=>{const r=rows[k];if(r)go(r.find(i=>list[i].id===last[list[i].c])??r[0])};
const mark=i=>{if(i===sel)return;const f=sel>=0;sel=i;$$('.card').forEach((c,j)=>c.toggleAttribute('aria-current',j===i));last[list[i].c]=list[i].id;if(f)tick();info()};
const shape=()=>{if(me().look.grid||!list.length)return;const sh=shelves(),cur=near(sh.map(topOf),$('#car').scrollTop);
 sh.forEach((r,k)=>{r.classList.toggle('off',k!==cur);const cs=[...r.children],p=cs.map(left),v=r.scrollLeft,n=near(p,v),o=v<p[n]?n-1:n+1,x=n+(p[o]===undefined?0:(v-p[n])/Math.abs(p[o]-p[n]));
  cs.forEach((c,i)=>{const d=i-x,a=Math.min(1,Math.abs(d)),s=Math.sign(d);c.firstChild.style.transform=`translateX(${s*a*9}%) rotateY(${-s*a*20}deg) scale(${1.1-a*.26})`;c.style.zIndex=99-Math.round(Math.abs(d))});if(k===cur)mark(rows[k][n])});
 $$('#rail button').forEach((b,k)=>b.toggleAttribute('aria-current',k===cur))};
let raf;$('#car').addEventListener('scroll',()=>{raf||=requestAnimationFrame(()=>{raf=0;shape()})},{passive:true,capture:true});
new ResizeObserver(()=>{if(list.length&&$('#set').hidden)go(sel,true)}).observe($('#stage'));
const info=()=>{const g=list[sel],p=me();if(!g){$('#info').innerHTML='';return}const f=p.fav.includes(g.id);
 $('#info').innerHTML=`<div class="th" style="background-image:${thumb(g)}"></div><div class="tx"><h1>${esc(g.t)}</h1><p>${[CON[g.c].n,g.code,g.gb,p.saves[g.id]||'Sin partidas de '+p.name].filter(Boolean).map(esc).join(' · ')}</p></div><div class="acts"><button class="pill go" data-a="play">${I('play')}Jugar</button><button class="pill" data-a="menu" aria-label="Menú del juego">${I('menu')}<span>Menú</span></button><button class="pill ${f?'on':''}" data-a="fav" aria-pressed="${f}" aria-label="Favorito">${I('star')}<span>Favorito</span></button></div>`};
const fav=()=>{const g=list[sel],p=me();if(!g)return;const i=p.fav.indexOf(g.id);i<0?p.fav.push(g.id):p.fav.splice(i,1);toast(i<0?'Añadido a favoritos':'Quitado de favoritos');save();tab==='fav'?fill(true):info()};
const play=()=>{const g=list[sel];if(!g)return;if(NATIVE&&!ENG.includes(g.c))return g.c==='vita'?vita():toast('Esta versión aún no tiene esa consola');okS();if(host({t:'play',id:g.id,profile:S.cur}))return;const l=$('#launch');$('#lcover').innerHTML=`<span class="cov">${cover(g)}</span>`;l.children[1].textContent=g.t;l.children[2].textContent=`En la app, aquí arranca el juego con ${CON[g.c].m} y las partidas de ${me().name}.`;l.hidden=false;l.lastElementChild.focus({preventScroll:true})};
$('#launch button').onclick=()=>$('#launch').hidden=true;
const open=(t,h)=>{$('#dlg h2').textContent=t;$('#dbody').innerHTML=h;if(!$('#dlg').open)$('#dlg').showModal()},close=()=>$('#dlg').close();
$('#dlg .ico').innerHTML=I('x');$('#find').innerHTML=I('find');
$('#dlg').addEventListener('click',e=>{if(e.target===e.currentTarget)close()});
const item=(a,i,t,s='')=>`<button class="item" data-a="${a}">${I(i)}<span>${t}${s?`<small>${s}</small>`:''}</span></button>`;
const gameMenu=()=>{const g=list[sel];if(!g)return;const p=me();open(g.t,item('cover','img','Cambiar portada','Foto, GIF o video')+(urls['cv:'+g.id]?item('uncover','bin','Quitar mi portada'):'')+Object.keys(p.cols).map(k=>`<button class="item" data-incol="${esc(k)}">${I(p.cols[k].includes(g.id)?'ok':'plus')}<span>${p.cols[k].includes(g.id)?'Quitar de':'Añadir a'} ${esc(k)}</span></button>`).join('')+item('newcol','col','Nueva colección')+(NATIVE?item('delgame','bin','Borrar el juego','Tus partidas se quedan guardadas'):'')+item('gset','mon','Ajustes de gráficos'))};
const profiles=()=>open('¿Quién juega?',S.pr.map(p=>`<button class="item" data-pr="${p.id}">${av(p,40)}<span>${esc(p.name)}<small>${Object.keys(p.saves).length||'Sin'} partidas${p.id===S.cur?' · En uso':''}</small></span>${p.id===S.cur?I('ok'):''}</button>`).join('')+item('newpr','plus','Nuevo perfil','Con sus propias partidas')+item('editpr','user','Editar mi perfil'));
const ask=(t,v,cb)=>{open(t,`<div style="display:grid;gap:12px;padding-top:10px"><input type="text" id="askv" maxlength="24" value="${esc(v)}" aria-label="${esc(t)}"><button class="pill go" id="asko">Guardar</button></div>`);const f=()=>{const x=$('#askv').value.trim();if(!x)return toast('Escribe un nombre');close();cb(x)};$('#asko').onclick=f;$('#askv').onkeydown=e=>{e.stopPropagation();if(e.key==='Enter')f()};$('#askv').focus()};
const newCol=()=>ask('Nueva colección','',n=>{const p=me();if(p.cols[n])return toast('Ya existe');p.cols[n]=[];if(tab!=='col'&&list[sel])p.cols[n].push(list[sel].id);else col=n;save();fill(true);toast('Colección creada')});
const ENG=['psp','ps1',...NIN];   // motores que ya incluye la app
const vita=()=>open('PS Vita necesita JIT',`<div class="steps">${NATIVE&&!ENG.includes('vita')?'<p><b style="color:var(--play)">Todavía no se puede jugar</b>El motor de PS Vita llegará en otra versión. Esto es lo que te hará falta.</p>':''}<p><b>1. Instala la app con tu propia firma</b>Con tu Apple ID (SideStore o Sideloadly) o con un certificado de desarrollo a tu nombre. Los certificados de empresa no suelen permitir el JIT.</p><p><b>2. Activa el JIT con StikDebug</b>Abre StikDebug y elige Nexus Emu en su lista. Hay que repetirlo cada vez que cierres la app del todo.</p><p><b>3. Añade el firmware de PS Vita</b>Se descarga gratis de la web oficial de PlayStation.</p><p style="color:var(--dim)">PSP y PS1 no necesitan nada de esto.</p></div>`);
const size=b=>b>=1e9?(b/1e9).toFixed(1).replace('.',',')+' GB':Math.max(1,Math.round(b/1e6))+' MB';
const ago=t=>{const d=new Date(t*1e3),n=new Date(),h=(n-d)/36e5;return 'Guardado '+(h<1?'hace un momento':h<24&&d.getDate()===n.getDate()?`hace ${Math.floor(h)} h`:h<48?'ayer':'el '+d.toLocaleDateString('es',{day:'numeric',month:'short'}))};
/* Añadir juegos: en la app se encarga iOS; en la vista previa se enseña cómo queda */
const addGame=()=>{if(host({t:'import'}))return;const f=$('#file');f.accept='';f.value='';f.multiple=true;fileCb=null;f.click()};
const guess=n=>/\.nes$/i.test(n)?'nes':/\.s[fm]c$/i.test(n)?'snes':/\.gbc?$/i.test(n)?'gb':/\.gba$/i.test(n)?'gba':/\.nds$/i.test(n)?'nds':/\.(vpk)$/i.test(n)?'vita':/\.(cue|bin|img)$/i.test(n)?'ps1':/\.(iso|cso|chd|pbp|zip|7z)$/i.test(n)?'psp':null;
const demoAdd=fs=>{let last,bad;for(const f of fs){const c=guess(f.name);if(!c){bad=f.name;continue}last={id:'nuevo'+Date.now()+f.name,t:f.name.replace(/\.[^.]+$/,''),c,code:'Vista previa',gb:size(f.size)};games=[...games,last]}if(last){nin='';setTab(tabOf(last.c));go(list.indexOf(last),true);toast('Juego añadido a '+CON[last.c].n)}else if(bad)toast(bad+' no es un juego que Nexus Emu reconozca')};
const search=()=>{open('Buscar',`<div style="padding:10px 0"><input type="text" id="q" placeholder="Nombre del juego" aria-label="Nombre del juego"></div><div id="res"></div>`);const f=()=>{const n=s=>s.normalize('NFD').replace(/[\u0300-\u036f]/g,'').toLowerCase(),r=games.filter(g=>n(g.t).includes(n($('#q').value)));$('#res').innerHTML=r.map(g=>`<button class="item" data-goto="${esc(g.id)}">${I(g.c)}<span>${esc(g.t)}<small>${CON[g.c].n}</small></span></button>`).join('')||'<p style="padding:10px 0">No hay ningún juego con ese nombre.</p>'};$('#q').oninput=f;$('#q').onkeydown=e=>{if(e.key!=='Escape')e.stopPropagation()};f();$('#q').focus()};
const setTab=k=>{if(k==='set')return openSet();$('#set').hidden=true;$('#home').hidden=false;tab=k;drawTabs();fill()};
const swap=id=>{S.cur=id;save();music();look();drawTabs();fill();okS();toast('Hola, '+me().name)};
document.addEventListener('click',e=>{const b=e.target.closest('button');if(!b)return;const d=b.dataset;
 if(d.tab){tick();setTab(d.tab)}else if(d.row)goRow(+d.row);else if(d.i!==undefined){+d.i===sel?play():go(+d.i)}
 else if(d.col){col=d.col;fill()}else if(d.nin!==undefined){nin=d.nin;fill()}else if('newcol' in d)newCol();else if('vita' in d)vita();else if('add' in d)addGame();
 else if(d.pr){close();if(d.pr!==S.cur)swap(d.pr)}
 else if(d.goto){close();const g=games.find(g=>g.id===d.goto);nin='';setTab(tabOf(g.c));go(list.indexOf(g),true)}
 else if(d.incol){const a=me().cols[d.incol],id=list[sel].id,i=a.indexOf(id);i<0?a.push(id):a.splice(i,1);save();if(tab==='col'){close();fill(true)}else gameMenu()}
 else if(b.closest('#info,#dlg'))({play,menu:gameMenu,fav,newcol:newCol,delgame(){const g=list[sel];sure('¿Borrar '+esc(g.t)+'?','Se borra el archivo del juego de este iPhone. No se puede deshacer.',()=>host({t:'delgame',id:g.id}))},gset(){close();openSet('gra')},
  cover(){const g=list[sel];pick('image/*,video/*',async f=>{await put('cv:'+g.id,f);close();fill(true)})},async uncover(){await del('cv:'+list[sel].id);close();fill(true)},
  newpr(){ask('Nuevo perfil','',n=>{const p=mk('p'+Date.now(),n,['#f2b880','#d79ad0','#8fd6d1','#e58f8f','#c9c46b'][S.pr.length%5]);S.pr.push(p);swap(p.id)})},editpr(){close();openSet('per','perfil')}}[d.a]||(()=>{}))()});
$('#me').onclick=profiles;$('#find').onclick=search;$('#add').onclick=addGame;$('#add').innerHTML=I('plus');$('#brand').onclick=()=>runIntro();
/* ---------- Hora y batería ---------- */
const clock=()=>{const d=new Date(),h=d.getHours();$('#clock').textContent=(S.sys.h24?String(h).padStart(2,'0'):h%12||12)+':'+String(d.getMinutes()).padStart(2,'0')};clock();setInterval(clock,5000);
const bat=v=>$('#bat').innerHTML=v==null?'':`<i style="--p:${v}%"></i>${v}%`;
navigator.getBattery?.().then(b=>{const f=()=>bat(Math.round(b.level*100));f();b.onlevelchange=f}).catch(()=>{});
let files=[],crash='',fresh=null;   // tras importar: el error, o '' si fue bien
window.Nexus={setBattery:bat,busy:m=>toast(m,1e9),touch(j){const o=JSON.parse(j),t=S.touch[o.c]??={size:100,op:75,pos:{}};t.pos=o.pos;save();if(!$('#set').hidden)drawSet()},imported:e=>{fresh=e},setState(j){try{const o=JSON.parse(j);if(o.pr?.length)S={...S,...o,sys:{caps:true,...o.sys}};clock();look();drawTabs();fill()}catch{}},
 setLibrary(j){const o=JSON.parse(j),old=new Set(games.map(g=>g.id));files=o.files||[];crash=o.crash||'';games=o.games.map(g=>({...g,gb:size(g.bytes),icon:g.pic?'icono/'+encodeURIComponent(g.id):'',art:'fondo/'+encodeURIComponent(g.id)})).sort((a,b)=>a.t.localeCompare(b.t,'es'));for(const p of S.pr)p.saves=Object.fromEntries(Object.entries(o.saves[p.id]||{}).map(([k,t])=>[k,ago(t)]));const no=!me().fav.some(f=>games.some(g=>g.id===f));if(no&&tab==='fav'&&games.length){tab=tabOf(games[0].c);drawTabs()}fill(true);hints();if(!$('#set').hidden)drawSet();findCaps();
  if(fresh!=null){const n=games.filter(g=>!old.has(g.id)),e=fresh;fresh=null;if(n.length){if($('#dlg').open)close();nin='';setTab(tabOf(n[0].c));go(list.findIndex(g=>g.id===n[0].id),true);toast(e||(n.length>1?n.length+' juegos añadidos':'Añadido a '+CON[n[0].c].n))}else toast(e||'No se encontró ningún juego en ese archivo')}},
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
 const sh=d.el.classList.contains('shelf');if((sh||d.el.id==='car')&&!me().look.grid){const ps=sh?[...d.el.children].map(left):shelves().map(topOf),a=d.el[k],b=ps[near(ps,a+d.v*170)],t0=performance.now(),f=()=>{const q=Math.min(1,(performance.now()-t0)/320);d.el[k]=a+(b-a)*(1-(1-q)**3);if(q<1)iner=requestAnimationFrame(f);else d.el.style.scrollSnapType=''};f();return}
 let v=d.v*16;const f=()=>{d.el[k]+=v;v*=.95;if(Math.abs(v)>.3)iner=requestAnimationFrame(f);else d.el.style.scrollSnapType=''};f()};
document.addEventListener('touchend',endDrag);document.addEventListener('touchcancel',endDrag);
