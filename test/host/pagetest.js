const fs=require('fs');
const html=fs.readFileSync('page.html','utf8');
const script=html.slice(html.indexOf('<script>')+8,html.lastIndexOf('</script>'));
const formHtml=html.slice(html.indexOf('<form id=f>'),html.indexOf('</form>'));
const els={};       // by id
const named={};     // form elements by name
function mk(props){return Object.assign({textContent:'',innerHTML:'',value:'',checked:false,hidden:false,title:'',style:{},type:'text',files:[]},props)}
function addNamed(h){
  const re=/<(input|select)([^>]*)>/g;let m;
  while((m=re.exec(h))){const a=m[2];const nm=/name=([\w]+)/.exec(a);if(!nm)continue;
    let type=m[1]=='select'?'select-one':((/type=(\w+)/.exec(a)||[])[1]||'text');
    const id=(/id=(\w+)/.exec(a)||[])[1];
    const e=mk({name:nm[1],type,selectedIndex:0});named[nm[1]]=e;if(id)els[id]=e;}
}
addNamed(formHtml);
const idre=/id=(\w+)/g;let mm;while((mm=idre.exec(html))){if(!els[mm[1]])els[mm[1]]=mk({id:mm[1]})}
// rules tbody: re-parse its innerHTML when set
let rulesHtml='';
Object.defineProperty(els.rules,'innerHTML',{get(){return rulesHtml},set(v){rulesHtml=v;addNamed(v);
  const r=/id=(q_\w+)/g;let x;while((x=r.exec(v)))els[x[1]]=mk({id:x[1]});}});
const TEXTS=[];els.hc.getContext=()=>new Proxy({},{get:(t,k)=>typeof k=='string'&&['strokeStyle','lineWidth','fillStyle','font'].includes(k)?t[k]:k=='measureText'?(x=>({width:String(x).length*6})):k=='fillText'?(x=>TEXTS.push(String(x))):()=>{} ,set:(t,k,v)=>{t[k]=v;return true}});
const LIS={};els.hc.addEventListener=(n,f)=>{LIS[n]=f};els.hc.getBoundingClientRect=()=>({left:0,top:0});
els.hc.clientWidth=600;
const formObj=new Proxy({},{get:(t,k)=>named[k]});
els.f=mk({id:'f',querySelectorAll:(sel)=>Object.values(named).filter(e=>e.type=='checkbox')});
global.document={getElementById:id=>els[id],forms:{f:formObj},createElement:()=>mk({}),querySelector:()=>null};
global.FormData=function(form){const out=[];for(const e of Object.values(named)){if(e.type=='checkbox'){if(e.checked)out.push([e.name,'on'])}else out.push([e.name,String(e.value)])}return out};
global.devicePixelRatio=1;global.setInterval=()=>{};global.confirm=()=>true;global.location={};
let posted=null;
global.fetch=async(u,o)=>{
  if(o&&o.method=='POST'&&u.startsWith('/api/tapo'))return {json:async()=>({ok:true,on:u.endsWith('=on'),msg:'plug is '+(u.endsWith('=on')?'ON':'OFF')})};
  if(u.startsWith('/api/printer?do=')){PRPOST.push([u,JSON.parse(o.body)]);return {json:async()=>({ok:true,step:'code',msg:'Bambu emailed a code to b***@x.com.'})}}
  if(o&&o.method=='POST'){if(u=='/api/settings')posted=o.body;return {ok:true,text:async()=>'ok'}}
  if(u=='/api/settings')return {json:async()=>JSON.parse(fs.readFileSync('get_default.json','utf8'))};
  if(u=='/api/state')return {json:async()=>JSON.parse(fs.readFileSync(process.env.STATE||'state_bat.json','utf8'))};
  if(u.startsWith('/api/history'))return {text:async()=>HIST};
  if(u=='/api/printer'&&!(o&&o.method))return {json:async()=>PRS};
  if(u=='/api/sleep')return {text:async()=>'Going to sleep'};
  throw new Error('unexpected '+u)};
const assert=require('assert');
// fork.10: history ends "now" so the time axis is checked against the clock
const NOW=Math.floor(Date.now()/1000);
let HIST='time,epoch,co2,pm25,pm10\n'+[30,20,10,0].map((m,i)=>'x,'+(NOW-m*60)+','+(600+i*100)+','+(5+i)+','+(9+i)).join('\n')+'\n';
const PRPOST=[];
let PRS={enabled:true,signed_in:true,account:'b***@x.com',region:0,pending:'',conn:'connected',msg:'',serial:'0938AB1C4F21',report_age_s:2,connected_s:60,
 printers:[{serial:'0938AB1C4F21',name:'X2D',model:'Bambu Lab X2D',online:true}],offline:false,
 fan:{follows:true,delay_min:15,off_in_s:-1,note:'on: print started 19:31',plug:'on',busy:false},
 printer:{have:true,state:'RUNNING',percent:47,remaining_min:98,layer:112,total_layers:240,file:'airring_case_v3',speed:2,error:0,
  nozzles:[258,38],nozzle_target:null,bed:100,bed_target:100,chamber:52,tray_now:0,
  ams:[{id:0,hum:22,temp:null,trays:[{type:'ABS',rgb:'000000'},{type:'ABS',rgb:'FFFFFF'},null,null]},{id:128,hum:12,temp:65,trays:[{type:'ASA',rgb:'2563EB'}]}],hms:[]}};
(async()=>{
  eval(script);
  await new Promise(r=>setTimeout(r,50));
  const rows=(rulesHtml.match(/<tr>/g)||[]).length;const nrules=JSON.parse(fs.readFileSync('get_default.json','utf8')).rules.length;assert.equal(rows,nrules,'rule rows');assert(!rulesHtml.includes('rule_noise'),'no noise rule (fork.10)');assert(!/noise/i.test(html),'no noise anywhere in the page (fork.10)');
  assert.equal(named.rule_co2_en.checked,true);assert.equal(named.rule_nox_en.checked,false);
  assert.equal(String(named.rule_voc_on.value),'250');assert.equal(named.alarm_voc_rise_en.checked,true);
  assert.equal(String(named.alarm_beep_hz.value),'1000');assert.equal(String(els.snz.value),'60');assert.equal(String(els.rs.textContent),'30');
  assert(els.q_co2.title.includes('1200'),'co2 tooltip');assert(!('noise_offset_db' in named),'no noise calibration field');assert(els.q_rise.title.includes('150 points'),'rise tooltip');
  assert(els.q_sound.title.includes('500 ms'),'sound tooltip');
  console.log('power badge:',els.pw.textContent,'| table:',els.st.innerHTML.match(/<tr><td>Power<\/td><td>[^<]*/)[0]);
  eval('help("pm25")');assert(!els.rhelp.hidden&&els.rhelp.textContent.includes('EPA'));eval('help("pm25")');assert(els.rhelp.hidden);
  await eval('tapo("on")');assert.equal(els.tpst.textContent,'Fan ON');
  await eval('tapo("off")');assert.equal(els.tpst.textContent,'Fan OFF');
  assert('tapo_host' in named && named.tapo_pass.type=='password','tapo fields in form');
  // user edits: enable NOx, change alert, untick CO2
  named.rule_nox_en.checked=true;named.rule_nox_on.value='200';named.rule_co2_en.checked=false;
  await els.f.onsubmit({preventDefault(){},target:els.f});
  const d=JSON.parse(posted);
  assert.equal(d.rule_nox_en,1);assert.equal(d.rule_co2_en,0);assert.equal(d.rule_nox_on,'200');assert.equal(d.alarm_voc_rise_en,1);
  fs.writeFileSync('posted.json',posted);
  // ---- fork.10: history axes and readout
  const pick=ks=>{for(const k of ['voc','co2','pm1','pm25','pm4','pm10','nox','temperature','humidity'])els['hk_'+k].checked=ks.includes(k);return eval('hsel()')};
  els.hs.value='180';await pick(['pm25','pm10']);await new Promise(r=>setTimeout(r,20));
  assert(TEXTS.includes('ug/m3'),'y-axis unit label when units match');
  assert(TEXTS.some(t=>/^\d+$/.test(t)),'y-axis numbers');
  const hh=t=>new Date(t*1000).toLocaleTimeString([],{hour:'2-digit',minute:'2-digit'});
  assert(TEXTS.includes(hh(NOW-30*60)),'x axis starts at the first point, not 3 h back: '+TEXTS.join('|'));
  assert(!TEXTS.includes(hh(NOW-180*60)),'x axis does not start at the full period');
  TEXTS.length=0;await pick(['pm25','co2']);await new Promise(r=>setTimeout(r,20));
  assert(!TEXTS.includes('ug/m3')&&!TEXTS.some(t=>/^\d+$/.test(t)),'no y numbers with mixed units');
  assert(els.hmsg.innerHTML.includes('own scale'));
  LIS.mousemove({clientX:600*0.99});assert(els.hmsg.innerHTML.includes('PM2.5 8 ')&&els.hmsg.innerHTML.includes('CO2 900 '),'readout at the right end: '+els.hmsg.innerHTML);
  LIS.mousemove({clientX:14});assert(els.hmsg.innerHTML.includes('PM2.5 5 ')&&els.hmsg.innerHTML.includes('CO2 600 '),'readout at the left end');
  LIS.mouseleave();assert(els.hmsg.innerHTML.includes('Latest values'));
  LIS.touchstart({touches:[{clientX:300}]});assert(els.hmsg.innerHTML.startsWith('<span'),'tap readout');
  // ---- fork.10: printer card and sign-in
  await eval('prRefresh()');
  assert.equal(els.prst.textContent,'Printing airring_case_v3');assert(els.prsub.textContent.includes('layer 112 of 240'));
  assert(els.prsub.textContent.includes('1 h 38 min left'));assert.equal(els.prpct.textContent,'47%');
  const tab=els.prtab.innerHTML;assert(tab.includes('L 38 / R 258 C')&&tab.includes('100 / 100 C')&&tab.includes('52 C')&&tab.includes('Standard'),tab);
  assert(tab.includes('AMS 1')&&tab.includes('ABS (in use)')&&tab.includes('AMS HT')&&tab.includes('humidity 12 %')&&tab.includes('empty'));
  assert(tab.includes('Printer alerts')&&tab.includes('none')&&tab.includes('updated 2 s ago'));
  assert(!tab.includes('%</span>'),'no filament percentages');
  assert(els.pracct.innerHTML.includes('Signed in')&&els.prsignin.hidden===true);
  assert(els.prsel.innerHTML.includes('serial ending 4F21'));
  assert(tab.includes('Plug on &middot; on: print started 19:31'),'fan row');
  PRS={...PRS,fan:{...PRS.fan,off_in_s:600}};await eval('prRefresh()');assert(els.prtab.innerHTML.includes('off in 10 min'),'countdown');
  assert.equal(els.prff.checked,true);assert.equal(String(els.prfd.value),'15');
  await eval('prRefreshNow()');assert.deepEqual(PRPOST[PRPOST.length-1],['/api/printer?do=refresh',{}]);PRPOST.length=0;
  PRS={...PRS,printer:{...PRS.printer},offline:true,report_age_s:70};await eval('prRefresh()');assert.equal(els.prst.textContent,'Printer offline');
  assert(!els.prtab.innerHTML.includes('Nozzle')&&!els.prtab.innerHTML.includes('AMS')&&els.prtab.innerHTML.includes('Connection'),'fork.10.1: no stale stats when offline');
  assert(els.prring.style.display=='none');
  // fork.10.1: an unsaved tick of the master switch survives the 5 s refresh
  PRS={...PRS,enabled:false};els.prm.checked=true;eval('prDirty()');await eval('prRefresh()');assert.equal(els.prm.checked,true,'unsaved tick kept');
  PRS={...PRS,enabled:true};
  PRS={...PRS,conn:'refused',msg:'sign in again'};await eval('prRefresh()');assert(els.prst.textContent.includes('refused'));
  PRS={...PRS,signed_in:false,conn:'signed_out',printers:[],serial:''};await eval('prRefresh()');
  assert(els.prsignin.hidden===false&&els.prsel.innerHTML.includes('Sign in first'));
  els.prem.value=' b@x.com ';els.prpw.value='secret';await eval('prLogin()');
  assert.deepEqual(PRPOST[0],['/api/printer?do=login',{email:'b@x.com',password:'secret',region:0}]);assert.equal(els.prpw.value,'','password field cleared');
  assert(els.prmsg.textContent.includes('emailed a code'));
  els.prcd.value='123456';await eval('prCode()');assert.deepEqual(PRPOST[1],['/api/printer?do=code',{code:'123456'}]);
  console.log('fork.10 history axes/readout and printer section OK');
  console.log('page JS OK; form POST body',posted.length,'bytes');
})().catch(e=>{console.error('FAIL',e);process.exit(1)});
