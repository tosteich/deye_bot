#pragma once
#include <Arduino.h>
static const char PAGE[] PROGMEM = R"DEYE(
<!doctype html><html lang="uk"><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<meta name="color-scheme" content="dark"><title>Deye Bot</title>
<style>
:root{--bg:#091323;--card:#111f32;--line:#203651;--text:#e8f0fa;--dim:#93a8be;--green:#53dfaf;--blue:#61adff;--amber:#ffcc78}
*{box-sizing:border-box}body{margin:0;background:radial-gradient(ellipse at top,#142b45,var(--bg) 55%);font:14px/1.5 system-ui,sans-serif;color:var(--text)}
main{max-width:1080px;margin:auto;padding:28px 18px 40px}header{display:flex;align-items:center;justify-content:space-between;margin:0 0 20px;gap:15px}h1{font-size:27px;margin:0;letter-spacing:-.7px}h2{font-size:18px;margin:0 0 16px}p{margin:8px 0;color:var(--dim)}.sub{font-size:13px;color:var(--dim)}.chip{padding:6px 12px;border-radius:99px;background:#273b53;color:var(--dim);white-space:nowrap}.chip.ok{background:#143d32;color:var(--green)}.chip.warn{background:#453a23;color:var(--amber)}.grid{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:14px}
.card{padding:21px;border:1px solid var(--line);border-radius:18px;background:linear-gradient(145deg,#14253b,var(--card));box-shadow:0 8px 24px #0002}.wide{grid-column:span 2}.row{display:flex;align-items:center;justify-content:space-between;gap:12px;margin:11px 0}.row span:first-child{color:var(--dim)}.value{font-weight:650;text-align:right;overflow-wrap:anywhere}.big{font-weight:750;font-size:46px;line-height:1.15;letter-spacing:-2px}.big small{font-size:22px;letter-spacing:0;color:var(--dim)}
.battery{height:15px;border-radius:99px;background:#26384a;overflow:hidden;margin:18px 0 9px}.fill{height:100%;width:0%;background:linear-gradient(90deg,#289d88,var(--green));transition:width .45s}.fill.stale{background:var(--amber)}.hint{font-size:12px;color:var(--dim);margin-top:12px}.err{color:var(--amber);min-height:1.5em}
label{display:block;color:var(--dim);margin:12px 0 6px;font-size:13px}input{width:100%;background:#0a1829;color:var(--text);border:1px solid #304966;border-radius:9px;padding:11px;font:inherit;outline:none}input:focus{border-color:var(--blue)}input[type=checkbox]{width:auto;accent-color:var(--blue);margin-right:7px}.toggle{display:flex;align-items:center;gap:7px}button{background:#2566b0;border:0;padding:11px 16px;color:#fff;font-weight:650;border-radius:10px;cursor:pointer;margin-top:14px}button.secondary{background:#22364d;color:var(--text)}button:disabled{opacity:.45;cursor:not-allowed}.actions{display:flex;flex-wrap:wrap;gap:8px}.message{padding:9px 12px;margin:10px 0 14px;border:1px solid #2c536d;border-radius:10px;background:#122c44;color:#d6e8ff;display:none}.message.visible{display:block}.note{margin-bottom:15px;padding:12px;border-left:3px solid var(--amber);background:#42392066;border-radius:8px;color:#f6d399;font-size:13px}
@media(max-width:650px){.grid{grid-template-columns:1fr}.wide{grid-column:auto}main{padding:18px 12px}.card{padding:17px}header{align-items:flex-start}.big{font-size:41px}}
</style></head><body><main>
<header><div><h1>Deye Bot</h1><div class="sub">Локальний моніторинг · ESP32 <span id="version"></span></div></div><span class="chip" id="connection">Завантаження</span></header>
<div class="message" role="status" id="message"></div>
<div class="grid">
<section class="card"><h2>🔋 Заряд батареї</h2><div class="big" id="soc">—</div><div class="battery"><div class="fill" id="fill"></div></div><p id="fresh">Очікуємо першу відповідь логера</p><div class="hint">SOC повідомляє логер. Показання з кешу можливі; звірте з екраном інвертора.</div></section>
<section class="card"><h2>📡 Зв'язок із Deye</h2><div class="row"><span>Стан BLE</span><b class="value" id="phase">—</b></div><div class="row"><span>Сигнал BLE</span><b class="value" id="ble">—</b></div><div class="row"><span>Успішних / невдалих запитів</span><b class="value" id="counts">—</b></div><div class="err" id="error"></div></section>
<section class="card"><h2>📶 Мережа</h2><div class="row"><span>SSID</span><b class="value" id="network">—</b></div><div class="row"><span>IP ESP32</span><b class="value" id="ip">—</b></div><div class="row"><span>Сигнал Wi-Fi</span><b class="value" id="wifi">—</b></div><div class="row"><span>Точка налаштування</span><b class="value" id="ap">—</b></div></section>
<section class="card"><h2>⚙️ Контролер</h2><div class="row"><span>Час роботи</span><b class="value" id="uptime">—</b></div><div class="row"><span>Вільна / мін. RAM</span><b class="value" id="heap">—</b></div><div class="row"><span>Причина перезапуску (код)</span><b class="value" id="reset">—</b></div><div class="row"><span>Збереження налаштувань</span><b class="value" id="storage">—</b></div></section>
<section class="card"><h2>Налаштування Wi-Fi</h2><p>Вкажіть назву мережі та пароль. Після підключення відкрийте нову IP-адресу.</p><form id="wifiForm"><label for="ssid">Назва мережі (SSID)</label><input id="ssid" maxlength="32" required autocomplete="off"><label for="pass">Пароль Wi-Fi</label><input id="pass" type="password" maxlength="63" autocomplete="new-password" placeholder="Залиште порожнім лише для тієї самої мережі"><button>Зберегти Wi-Fi</button></form><div class="hint">Точка налаштування закриється через дві хвилини після підключення і відновиться при тривалій втраті мережі.</div></section>
<section class="card"><h2>Налаштування логера</h2><p>Введіть точне ім'я Bluetooth з етикетки логера.</p><form id="loggerForm"><label for="target">Ім'я Bluetooth</label><input id="target" required maxlength="32" placeholder="Серійний номер" autocomplete="off"><label class="toggle"><input id="auto" type="checkbox">Опитувати раз на хвилину</label><div class="actions"><button>Зберегти</button><button class="secondary" id="read" type="button" disabled>Прочитати зараз</button></div></form><div class="hint">ESP32 відключає BLE після кожного запиту; команди зміни параметрів інвертора відсутні.</div></section>
<section class="card"><h2>✉️ Telegram</h2><div class="row"><span>Стан</span><b id="tgState" class="value">—</b></div><div class="row"><span>Бот</span><b id="tgBot" class="value">—</b></div><div class="row"><span>Адміністратор</span><b id="tgPaired" class="value">—</b></div><form id="tgForm"><label for="tgToken">Токен BotFather</label><input id="tgToken" type="password" maxlength="127" autocomplete="new-password" placeholder="Порожнє поле зберігає наявний токен"><button>Підключити бота</button></form><p id="tgPair"></p><button class="secondary" id="tgRePair" type="button">Новий код сполучення</button><div class="hint">Токен вводьте лише локально. Код сполучення надішліть боту в особистому чаті.</div></section><section class="card"><h2>🔄 Оновлення OTA</h2><div class="row"><span>Ключ підпису</span><b id="otaKey" class="value">—</b></div><div class="row"><span>Стан</span><b id="otaBusy" class="value">—</b></div><p>Надішліть підписаний файл <code>.deye</code> у приватний чат бота. Після підтвердження ESP32 перевірить підпис, запише неактивний розділ і перезапуститься.</p><div class="hint">Не пересилайте токен або приватний ключ. Непідписані файли не встановлюються.</div></section><section class="card wide"><div class="note">Веб-інтерфейс призначений лише для довіреної локальної мережі. Не відкривайте його в Інтернеті. При відсутності нової відповіді останнє значення позначається як застаріле.</div><div class="sub">Діагностичний прототип · Deye Cloud не потрібен · Telegram та OTA доступні лише авторизованому адміністратору.</div></section>
</div></main><script>
'use strict';
const $=id=>document.getElementById(id), fmt=n=>n==null?'—':n, db=n=>n==null?'—':n+' dBm';
let state=null, wifiDirty=false, loggerDirty=false, updating=false, msgTimer;
const phases={'idle':'Очікування','queued':'Запит у черзі','scanning':'Пошук','connecting':'Підключення','discovering':'Пошук сервісів','handshake':'Ідентифікація','reading SOC':'Читання SOC','disconnecting':'Відключення','failed':'Помилка'};
function duration(s){s=Math.max(0,Number(s)||0);const d=Math.floor(s/86400),h=Math.floor(s/3600)%24,m=Math.floor(s/60)%60;return (d?d+' д ':'')+h+' г '+m+' хв '+s%60+' с'}
function notify(text){$('message').textContent=text;$('message').classList.add('visible');clearTimeout(msgTimer);msgTimer=setTimeout(()=>$('message').classList.remove('visible'),15000)}
function render(s){
 state=s;$('version').textContent='v'+s.version;
 $('connection').textContent=s.wifiConnected?'Wi-Fi підключено':s.apActive?'Режим налаштування':'Немає мережі';
 $('connection').className='chip '+(s.wifiConnected?'ok':'warn');
 $('soc').textContent=s.soc==null?'—':s.soc+' %';$('fill').style.width=(s.soc==null?0:Math.max(0,Math.min(100,s.soc)))+'%';$('fill').className='fill'+(s.stale?' stale':'');
 $('fresh').textContent=s.soc==null?'Немає підтвердженої відповіді':(s.stale?'ЗАСТАРІЛІ ДАНІ · ':'Остання відповідь · ')+duration(s.age)+' тому';
 $('phase').textContent=phases[s.phase]||s.phase;$('ble').textContent=db(s.bleRssi);$('counts').textContent=s.successes+' / '+s.failures;$('error').textContent=s.error||'';
 $('network').textContent=s.wifiSsid||'Не налаштовано';$('ip').textContent=s.stationIp||'—';$('wifi').textContent=db(s.wifiRssi);$('ap').textContent=s.apActive?s.apName+' · '+s.apIp:'Вимкнено';
 $('uptime').textContent=duration(s.uptime);$('heap').textContent=Math.round(s.freeHeap/1024)+' / '+Math.round(s.minHeap/1024)+' КБ';$('reset').textContent=fmt(s.resetReason);$('storage').textContent=s.storageReady?'OK':'Помилка NVS';
 if(!wifiDirty)$('ssid').value=s.wifiSsid||'';if(!loggerDirty){$('target').value=s.target||'';$('auto').checked=s.autoPoll}
 const t=s.telegram||{};$('tgState').textContent=t.state||'—';$('tgBot').textContent=t.bot?'@'+t.bot:'—';$('tgPaired').textContent=t.paired?'Підключений':'Не підключений';$('tgPair').textContent=t.pairCode?'У приватному чаті бота: /pair '+t.pairCode:'';$('tgRePair').disabled=!t.configured||!!t.otaBusy;$('otaKey').textContent=t.otaKey?'Готовий':'Не встановлений';$('otaBusy').textContent=t.otaBusy?'Оновлення...':'Очікування';$('read').disabled=updating||!s.workerReady||s.busy||!s.target||!!t.otaBusy;
}
async function refresh(){
 try{const r=await fetch('/api/status',{cache:'no-store'});if(!r.ok)throw Error('HTTP '+r.status);render(await r.json())}catch(e){$('connection').textContent='Немає зв’язку з ESP32';$('connection').className='chip warn';$('read').disabled=true;$('fill').className='fill stale';$('fresh').textContent='Дані на екрані не оновлюються'}
}
async function post(path,values){
 if(!state||updating)return false;updating=true;
 try{const r=await fetch(path,{method:'POST',body:new URLSearchParams({...values,csrf:state.csrf})});const data=await r.json();notify(data.message||('HTTP '+r.status));return r.ok}catch(e){notify('Запит не виконано: '+e.message);return false}finally{updating=false;refresh()}
}
$('ssid').addEventListener('input',()=>wifiDirty=true);$('pass').addEventListener('input',()=>wifiDirty=true);$('target').addEventListener('input',()=>loggerDirty=true);$('auto').addEventListener('change',()=>loggerDirty=true);
$('wifiForm').addEventListener('submit',async e=>{e.preventDefault();if(await post('/api/wifi',{ssid:$('ssid').value,pass:$('pass').value})){wifiDirty=false;$('pass').value=''}});
$('loggerForm').addEventListener('submit',async e=>{e.preventDefault();if(await post('/api/logger',{target:$('target').value,auto:$('auto').checked?'1':'0'}))loggerDirty=false});
$('read').addEventListener('click',()=>post('/api/read',{}));
$('tgForm').addEventListener('submit',async e=>{e.preventDefault();if(await post('/api/telegram',{token:$('tgToken').value}))$('tgToken').value=''});
$('tgRePair').addEventListener('click',()=>{if(confirm('Від’єднати адміністратора та створити новий код?'))post('/api/telegram/pair',{})});
refresh();setInterval(refresh,2500);
</script></body></html>
)DEYE";
