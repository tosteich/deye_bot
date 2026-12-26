// Node test for the actual embedded page's state rendering, with a mocked DOM/API.
const fs = require('node:fs');
const path = require('node:path');
const assert = require('node:assert/strict');
const html = fs.readFileSync(path.join(__dirname, '../deye_ble_probe/page.h'), 'utf8');
const js = html.split('<script>')[1].split('</script>')[0];
const elements = Object.fromEntries([...html.matchAll(/id="([^"]+)"/g)].map(([, id])=>[id,{
  textContent:'', value:'', checked:false, disabled:false, className:'', style:{},
  classList:{add(){},remove(){}}, events:{},
  addEventListener(k,f){this.events[k]=f}
}]));
const base = {
  version:'0.2.0',wifiConnected:true,wifiSsid:'TestNet',stationIp:'192.168.1.5',
  wifiRssi:-40,apActive:true,apName:'DeyeBot-test',apIp:'192.168.4.1',
  storageReady:true,target:'testSerial',autoPoll:true,workerReady:true,busy:false,
  phase:'idle',error:'',soc:57,stale:false,age:2,bleRssi:-55,successes:1,failures:0,
  uptime:123,freeHeap:44000,minHeap:40000,resetReason:1,csrf:'test'
};
let offline = false;
const harness = new Function('document','fetch','setInterval','setTimeout','clearTimeout',
  js+'\nreturn { render, refresh };')(
  {getElementById:id=>elements[id]},
  async()=>{if(offline)throw Error('offline');return {ok:true,json:async()=>base}},
  ()=>{},()=>{},()=>{}
);
(async()=>{
  await harness.refresh();
  assert.equal(elements.soc.textContent,'57 %');
  assert.equal(elements.fill.style.width,'57%');
  assert.equal(elements.ip.textContent,'192.168.1.5');
  assert.equal(elements.read.disabled,false);
  harness.render({...base,telegram:{configured:true,ready:true,state:'Connected',bot:'test_bot',paired:false,pairCode:'TEST',otaKey:true,otaBusy:false}});
  assert.equal(elements.tgBot.textContent,'@test_bot');
  assert.match(elements.tgPair.textContent,/\/pair TEST/);
  harness.render({...base,telegram:{paired:true,otaBusy:true}});
  assert.equal(elements.read.disabled,true);
  harness.render({...base,stale:true,age:200,busy:true,phase:'reading SOC',error:'test fault'});
  assert.match(elements.fresh.textContent,/ЗАСТАРІЛІ/);
  assert.equal(elements.read.disabled,true);
  assert.match(elements.fill.className,/stale/);
  elements.ssid.value='edited'; elements.ssid.events.input();
  harness.render({...base,wifiSsid:'Other'});
  assert.equal(elements.ssid.value,'edited');
  harness.render({...base,soc:null,wifiConnected:false,stationIp:'',apActive:true});
  assert.equal(elements.soc.textContent,'—');
  assert.equal(elements.connection.textContent,'Режим налаштування');
  offline=true; await harness.refresh();
  assert.match(elements.connection.textContent,/Немає зв’язку/);
  assert.equal(elements.read.disabled,true);
  assert.match(elements.fill.className,/stale/);
  console.log('Web UI state tests passed');
})().catch(err=>{console.error(err); process.exitCode=1});
