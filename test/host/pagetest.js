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
els.hc.getContext=()=>new Proxy({},{get:(t,k)=>typeof k=='string'&&['strokeStyle','lineWidth','fillStyle','font'].includes(k)?t[k]:()=>{} ,set:(t,k,v)=>{t[k]=v;return true}});
els.hc.clientWidth=600;
const formObj=new Proxy({},{get:(t,k)=>named[k]});
els.f=mk({id:'f',querySelectorAll:(sel)=>Object.values(named).filter(e=>e.type=='checkbox')});
let removedNoiseOpt=false;global.document={getElementById:id=>els[id],forms:{f:formObj},createElement:()=>mk({}),querySelector:sel=>sel.includes('noise')?{remove(){removedNoiseOpt=true}}:null};
global.FormData=function(form){const out=[];for(const e of Object.values(named)){if(e.type=='checkbox'){if(e.checked)out.push([e.name,'on'])}else out.push([e.name,String(e.value)])}return out};
global.devicePixelRatio=1;global.setInterval=()=>{};global.confirm=()=>true;global.location={};
let posted=null;
global.fetch=async(u,o)=>{
  if(o&&o.method=='POST'&&u.startsWith('/api/tapo'))return {json:async()=>({ok:true,on:u.endsWith('=on'),msg:'plug is '+(u.endsWith('=on')?'ON':'OFF')})};
  if(o&&o.method=='POST'){if(u=='/api/settings')posted=o.body;return {ok:true,text:async()=>'ok'}}
  if(u=='/api/settings')return {json:async()=>JSON.parse(fs.readFileSync('get_default.json','utf8'))};
  if(u=='/api/state')return {json:async()=>JSON.parse(fs.readFileSync(process.env.STATE||'state_bat.json','utf8'))};
  if(u.startsWith('/api/history'))return {text:async()=>'epoch,t,voc\n1,1700000000,100\n2,1700000060,120\n'};
  throw new Error('unexpected '+u)};
const assert=require('assert');
(async()=>{
  eval(script);
  await new Promise(r=>setTimeout(r,50));
  const rows=(rulesHtml.match(/<tr>/g)||[]).length;const nrules=JSON.parse(fs.readFileSync('get_default.json','utf8')).rules.length;assert.equal(rows,nrules,'rule rows');assert(!rulesHtml.includes('rule_noise'),'no noise rule without microphone');
  assert.equal(named.rule_co2_en.checked,true);assert.equal(named.rule_nox_en.checked,false);
  assert.equal(String(named.rule_voc_on.value),'250');assert.equal(named.alarm_voc_rise_en.checked,true);
  assert.equal(String(named.alarm_beep_hz.value),'1000');assert.equal(String(els.snz.value),'60');assert.equal(String(els.rs.textContent),'30');
  assert(els.q_co2.title.includes('1200'),'co2 tooltip');assert(removedNoiseOpt,'noise history option removed');assert.equal(named.noise_offset_db.style.display,'none');assert(els.q_rise.title.includes('100 points'),'rise tooltip');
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
  console.log('page JS OK; form POST body',posted.length,'bytes');
})().catch(e=>{console.error('FAIL',e);process.exit(1)});
