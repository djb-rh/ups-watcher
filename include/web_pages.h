// Embedded web UI. Plain HTML/CSS/JS, no external assets, served from flash.
#pragma once
#include <Arduino.h>

static const char PAGE_CSS[] PROGMEM = R"CSS(
:root{--bg:#0f1115;--card:#171a21;--fg:#e6e8ee;--mut:#8b93a7;--ok:#2ecc71;--warn:#f1c40f;--bad:#e74c3c;--acc:#4ea1ff;--line:#262b36}
*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--fg);font:15px/1.45 -apple-system,Segoe UI,Roboto,Helvetica,Arial,sans-serif}
a{color:var(--acc);text-decoration:none}header{display:flex;align-items:center;gap:16px;padding:12px 16px;border-bottom:1px solid var(--line);background:#12151b;position:sticky;top:0}
header h1{font-size:18px;margin:0;flex:1}header nav a{margin-left:14px;color:var(--mut)}header nav a.on{color:var(--fg)}
main{max-width:1000px;margin:0 auto;padding:16px}.grid{display:grid;gap:14px;grid-template-columns:repeat(auto-fit,minmax(220px,1fr))}
.card{background:var(--card);border:1px solid var(--line);border-radius:10px;padding:14px}.card h2{margin:0 0 8px;font-size:13px;color:var(--mut);text-transform:uppercase;letter-spacing:.06em}
.big{font-size:30px;font-weight:600}.badge{display:inline-block;padding:4px 10px;border-radius:999px;font-weight:600;font-size:14px}
.ok{background:rgba(46,204,113,.15);color:var(--ok)}.warn{background:rgba(241,196,15,.15);color:var(--warn)}.bad{background:rgba(231,76,60,.18);color:var(--bad)}.mut{background:rgba(139,147,167,.15);color:var(--mut)}
table{width:100%;border-collapse:collapse;font-size:14px}td,th{padding:5px 6px;border-bottom:1px solid var(--line);text-align:left;vertical-align:top}th{color:var(--mut);font-weight:500}
td.k{color:var(--mut);font-family:ui-monospace,Menlo,monospace;font-size:13px}td.v{font-family:ui-monospace,Menlo,monospace;font-size:13px;word-break:break-all}
.bar{height:10px;background:#262b36;border-radius:5px;overflow:hidden;margin-top:8px}.bar i{display:block;height:100%;background:var(--ok)}
button,input[type=submit]{background:var(--acc);color:#fff;border:0;border-radius:7px;padding:8px 14px;font-size:14px;cursor:pointer}button.sec{background:#2a3140}button.danger{background:var(--bad)}
input,select{background:#0f1115;color:var(--fg);border:1px solid #2f3645;border-radius:7px;padding:8px;font-size:14px;width:100%}
label{display:block;font-size:13px;color:var(--mut);margin:10px 0 4px}form .row{display:grid;grid-template-columns:1fr 1fr;gap:12px}
.ev{font-family:ui-monospace,Menlo,monospace;font-size:13px;white-space:pre-wrap}.small{color:var(--mut);font-size:13px}
.btns{display:flex;gap:8px;flex-wrap:wrap;margin-top:8px}pre{overflow:auto;font-size:12px}
)CSS";

static const char PAGE_INDEX[] PROGMEM = R"HTML(<!doctype html><html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>UPS Watcher</title><link rel="stylesheet" href="/style.css"></head><body>
<header><h1>UPS Watcher</h1><nav><a class="on" href="/">Status</a><a href="/watcher">Watcher</a><a href="/bench">Bench</a><a href="/hid">HID</a><a href="/config">Settings</a><a href="/update">Update</a></nav></header>
<main>
<div class="grid">
 <div class="card"><h2>UPS status</h2><div id="st" class="big">…</div><div id="model" class="small"></div><div id="alarm" class="small" style="color:var(--bad)"></div></div>
 <div class="card"><h2>Battery</h2><div class="big"><span id="chg">–</span>%</div><div class="bar"><i id="chgbar" style="width:0"></i></div><div class="small">Runtime <b id="rt">–</b> · <span id="bv"></span></div></div>
 <div class="card"><h2>Load</h2><div class="big"><span id="load">–</span>%</div><div class="small"><span id="watts"></span></div></div>
 <div class="card"><h2>Input</h2><div class="big"><span id="vin">–</span> V</div><div class="small" id="xfer"></div></div>
</div>
<div class="grid" style="margin-top:14px">
 <div class="card"><h2>Watcher <a class="small" href="/watcher">details →</a></h2><table><tr><td class="k">Power</td><td id="wpow"></td></tr><tr id="wenvr" style="display:none"><td class="k">Room</td><td id="wenv"></td></tr><tr><td class="k">Network</td><td id="wnet"></td></tr><tr><td class="k">NUT</td><td id="wnut"></td></tr><tr><td class="k">USB</td><td id="wusb"></td></tr><tr><td class="k">Clock</td><td id="wclk"></td></tr><tr><td class="k">Uptime</td><td id="wup"></td></tr></table>
  <div class="btns"><button class="sec" onclick="cmd('beeper.mute')">Mute beeper</button><button class="sec" onclick="cmd('beeper.enable')">Beeper on</button><button class="sec" onclick="cmd('beeper.disable')">Beeper off</button><button class="sec" onclick="cmd('test.battery.start.quick')">Quick self-test</button></div>
  <div class="small" id="cmdres"></div></div>
 <div class="card"><h2>Recent events</h2><div class="ev" id="events">…</div></div>
</div>
<div class="card" style="margin-top:14px"><h2>All NUT variables <span class="small">(what <code>upsc</code> would show)</span></h2><table id="vars"></table></div>
</main>
<script>
function fmtRt(s){s=+s;if(!(s>=0))return'–';var h=Math.floor(s/3600),m=Math.floor(s%3600/60);return h?h+'h '+m+'m':m+'m '+(s%60)+'s'}
function envTxt(e){return (e.temp_c*9/5+32).toFixed(1)+' °F / '+e.temp_c.toFixed(1)+' °C · '+Math.round(e.rh)+'% RH'}
function fmtUp(s){var d=Math.floor(s/86400),h=Math.floor(s%86400/3600),m=Math.floor(s%3600/60);return(d?d+'d ':'')+h+'h '+m+'m'}
function cls(st){if(!st)return'mut';if(/OFF|LB|ALARM/.test(st))return'bad';if(/OB/.test(st))return'warn';if(/OL/.test(st))return'ok';return'mut'}
function words(st){if(!st)return'No data';var w=[];if(/OL/.test(st))w.push('Online');if(/OB/.test(st))w.push('On battery');if(/LB/.test(st))w.push('LOW BATTERY');if(/OFF/.test(st))w.push('UPS lost');if(/CHRG/.test(st))w.push('charging');if(/DISCHRG/.test(st))w.push('discharging');if(/RB/.test(st))w.push('replace battery');if(/OVER/.test(st))w.push('overload');return w.join(', ')||st}
async function cmd(c){var r=await fetch('/api/instcmd?cmd='+c,{method:'POST'});document.getElementById('cmdres').textContent=c+': '+(r.ok?'ok':'failed ('+r.status+')')}
async function tick(){try{var r=await fetch('/api/status');var d=await r.json();var v=d.vars||{};var st=v['ups.status']||'';
var e=document.getElementById('st');e.textContent=words(st);e.innerHTML='<span class="badge '+cls(st)+'">'+st+'</span> '+words(st);
document.getElementById('model').textContent=(v['ups.mfr']||'')+' '+(v['ups.model']||'')+(v['ups.serial']?' · S/N '+v['ups.serial']:'');
document.getElementById('alarm').innerHTML=(d.watcher.bench?'<a href="/bench">Bench test running: '+d.watcher.bench+'</a> ':'')+(v['ups.alarm']||'');
document.getElementById('chg').textContent=v['battery.charge']||'–';document.getElementById('chgbar').style.width=(v['battery.charge']||0)+'%';
document.getElementById('rt').textContent=fmtRt(v['battery.runtime']);document.getElementById('bv').textContent=v['battery.voltage']?v['battery.voltage']+' V battery':'';
document.getElementById('load').textContent=v['ups.load']||'–';var nom=+v['ups.realpower.nominal'];document.getElementById('watts').textContent=(nom&&v['ups.load'])?'≈ '+Math.round(nom*v['ups.load']/100)+' W of '+nom+' W':'';
document.getElementById('vin').textContent=v['input.voltage']||'–';document.getElementById('xfer').textContent=(v['input.transfer.low']?'transfer '+v['input.transfer.low']+'–'+v['input.transfer.high']+' V':'')+(v['input.transfer.reason']?' · last: '+v['input.transfer.reason']:'');
var w=d.watcher;document.getElementById('wpow').textContent=w.ext_power_known?(w.ext_power?'external 5 V':'INTERNAL BATTERY '+w.core_batt+'%'):'unknown';
document.getElementById('wenvr').style.display=w.env?'':'none';if(w.env)document.getElementById('wenv').textContent=envTxt(w.env);
document.getElementById('wnet').textContent=(w.ap_mode?'AP '+w.ap_ssid+' ':'')+(w.ip||'')+(w.rssi?' ('+w.rssi+' dBm)':'')+' · '+(w.fqdn||w.hostname+'.local');
document.getElementById('wnut').textContent='port 3493 · ups name "'+w.ups_name+'" · '+w.nut_clients+' client(s), '+w.nut_logins+' logged in';
document.getElementById('wusb').textContent=w.usb_connected?('connected, '+w.polls+' polls, '+w.inputs+' input reports'):(w.sim?'SIMULATED UPS':'no UPS on USB');
document.getElementById('wclk').textContent=w.time;document.getElementById('wup').textContent=fmtUp(w.uptime)+' · '+Math.round(w.heap/1024)+' KB free';
document.getElementById('events').textContent=(d.events||[]).join('\n');
var t='';Object.keys(v).sort().forEach(function(k){t+='<tr><td class="k">'+k+'</td><td class="v">'+v[k]+'</td></tr>'});document.getElementById('vars').innerHTML=t;
}catch(e){document.getElementById('st').textContent='offline?'}}
tick();setInterval(tick,2000);
</script></body></html>)HTML";

static const char PAGE_WATCHER[] PROGMEM = R"HTML(<!doctype html><html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>UPS Watcher · device status</title><link rel="stylesheet" href="/style.css"></head><body>
<header><h1>UPS Watcher</h1><nav><a href="/">Status</a><a class="on" href="/watcher">Watcher</a><a href="/bench">Bench</a><a href="/hid">HID</a><a href="/config">Settings</a><a href="/update">Update</a></nav></header>
<main>
<div class="grid">
 <div class="card"><h2>Power</h2><div id="pw" class="big">…</div><div class="small" id="pwsub"></div><div class="small" id="pwlost" style="color:var(--warn)"></div><div class="btns"><button type="button" class="danger" onclick="poff()">Power off</button><span class="small" id="poffres"></span></div></div>
 <div class="card" id="envcard" style="display:none"><h2>Room</h2><div class="big" id="envv">–</div><div class="small" id="envsub"></div></div>
 <div class="card"><h2>Internal battery</h2><div class="big"><span id="bt">–</span></div><div class="bar"><i id="btbar" style="width:0"></i></div><div class="small" id="btsub"></div></div>
 <div class="card"><h2>Wi-Fi</h2><div id="wf" class="big">…</div><div class="small" id="wfsub"></div></div>
 <div class="card"><h2>UPS link</h2><div id="ul" class="big">…</div><div class="small" id="ulsub"></div></div>
</div>
<div class="grid" style="margin-top:14px">
 <div class="card"><h2>Network</h2><table id="tnet"></table></div>
 <div class="card"><h2>NUT server</h2><table id="tnut"></table></div>
 <div class="card"><h2>USB host</h2><table id="tusb"></table></div>
 <div class="card"><h2>System</h2><table id="tsys"></table></div>
</div>
<div class="card" style="margin-top:14px"><h2>Recent events</h2><div class="ev" id="events">…</div></div>
</main>
<script>
function envTxt(e){return (e.temp_c*9/5+32).toFixed(1)+' °F / '+e.temp_c.toFixed(1)+' °C · '+Math.round(e.rh)+'% RH'}
function fmtUp(s){s=+s;var d=Math.floor(s/86400),h=Math.floor(s%86400/3600),m=Math.floor(s%3600/60);return(d?d+'d ':'')+h+'h '+m+'m '+(s%60)+'s'}
function ago(s){if(s<0||s==null)return'never';return s<60?s+' s ago':s<3600?Math.floor(s/60)+' m '+(s%60)+' s ago':fmtUp(s)+' ago'}
function kb(b){return Math.round(b/1024)+' KB'}
function at(t){return t?new Date(t*1000).toLocaleString():''}
function rows(id,r){var t='';r.forEach(function(x){if(x[1]===undefined||x[1]==='')return;t+='<tr><td class="k">'+x[0]+'</td><td>'+x[1]+'</td></tr>'});document.getElementById(id).innerHTML=t}
function badge(c,t){return'<span class="badge '+c+'">'+t+'</span>'}
async function poff(){if(!confirm('Power the Watcher off? This only works with the USB-C unplugged; plug a cable in to start it again.'))return;var r=await fetch('/api/poweroff',{method:'POST'});document.getElementById('poffres').textContent=await r.text()}
async function tick(){try{var d=await (await fetch('/api/status')).json();var w=d.watcher,v=d.vars||{};
var pw=document.getElementById('pw');
if(!w.ext_power_known)pw.innerHTML=badge('mut','unknown')+' no IP5306';
else if(w.ext_power)pw.innerHTML=badge('ok','5 V input OK')+' from the UPS';
else pw.innerHTML=badge('bad','ON INTERNAL BATTERY')+' 5 V input lost';
document.getElementById('pwsub').textContent=w.ext_power_known?(w.ext_power?'The Core is powered over USB-C / M-Bus. If the UPS output dies this flips and the Watcher keeps reporting on its own cell.':'Running for '+fmtUp(w.power_lost_s)+' on the 110 mAh cell; expect a few minutes.'):'';
document.getElementById('pwlost').textContent=w.power_lost_at?'Last 5 V loss: '+at(w.power_lost_at):'';
var b=w.core_batt,bt=document.getElementById('bt'),state='';
if(!w.ext_power_known||b<0){bt.textContent='?';}
else{var txt=w.core_full?'Full':b+'%';state=w.core_full?'full':w.core_charging?'charging':w.ext_power?(b==0?'not charging: battery switch off or no cell?':'idle'):'discharging';bt.innerHTML=txt+' <span class="small">'+state+'</span>';}
var pct=w.core_full?100:(b>0?b:0);var bar=document.getElementById('btbar');bar.style.width=pct+'%';bar.style.background=pct>50?'var(--ok)':pct>25?'var(--warn)':'var(--bad)';
document.getElementById('envcard').style.display=w.env?'':'none';if(w.env){document.getElementById('envv').textContent=envTxt(w.env);document.getElementById('envsub').textContent=w.env.model+' on Grove Port A. Reported to NUT as ambient.temperature / ambient.humidity. Keep it on its cable away from the Core, which runs warm.';}
document.getElementById('btsub').textContent='IP5306 reports in 25 % steps. '+(w.ext_power_known?(w.core_charging?'Charging from the 5 V input.':w.core_full?'Charger finished.':''):'');
var wf=document.getElementById('wf');
if(w.ap_mode)wf.innerHTML=badge('warn','setup hotspot')+' '+w.ap_ssid;
else if(w.ssid&&w.rssi)wf.innerHTML=badge(w.rssi>-67?'ok':w.rssi>-78?'warn':'bad',w.rssi+' dBm')+' '+w.ssid;
else wf.innerHTML=badge('bad','not connected')+' '+(w.ssid||'');
document.getElementById('wfsub').textContent=w.rssi?(w.rssi>-60?'excellent':w.rssi>-67?'good':w.rssi>-75?'fair':'weak')+' signal · channel '+w.channel+' · '+w.ip:(w.ip||'');
var ul=document.getElementById('ul');
if(w.usb_connected)ul.innerHTML=badge(w.data_ok?'ok':'warn',w.data_ok?'UPS connected':'reading')+' '+(w.usb_product||'');
else if(w.sim)ul.innerHTML=badge('warn','simulated UPS');
else ul.innerHTML=badge('bad','no UPS on USB')+(w.ups_lost_at?' lost '+at(w.ups_lost_at):'');
document.getElementById('ulsub').textContent='last good read '+ago(w.ups_seen_s)+' · '+w.polls+' polls · every '+w.poll_s+' s';
rows('tnet',[['Hostname',w.fqdn||w.hostname+'.local'],['mDNS name',w.hostname+'.local'],['IP address',w.ip],['Gateway',w.gateway],['Netmask',w.netmask],['DNS',w.dns],['SSID',w.ssid],['BSSID',w.bssid],['Channel',w.channel],['Signal',w.rssi?w.rssi+' dBm':''],['MAC',w.mac],['Setup AP',w.ap_mode?w.ap_ssid+' (open), http://192.168.4.1':'off']]);
rows('tnut',[['Address',(w.fqdn||w.hostname+'.local')+':3493'],['UPS name',w.ups_name],['Auth',w.nut_auth?'user/password required for LOGIN, SET and INSTCMD':'none configured'],['Clients',w.nut_clients+' connected, '+w.nut_logins+' logged in'],['From',(w.nut_addrs||[]).join(', ')],['Data',d.stale?badge('bad','STALE'):badge('ok','fresh')+' '+Object.keys(v).length+' variables'],['ups.status',v['ups.status']||''],['mDNS','_nut._tcp, _http._tcp']]);
rows('tusb',[['MAX3421E','CS G'+w.cs_pin+', INT G'+w.int_pin],['Device',w.usb_connected?w.usb_id+' '+(w.usb_mfr||'')+' '+(w.usb_product||''):'none'],['Serial',w.usb_serial],['Descriptor',w.usb_desc_len?w.usb_desc_len+' bytes, '+w.usb_reports+' reports polled':''],['Connected for',w.usb_connected?fmtUp(w.usb_mounted_s):''],['Feature polls',w.polls],['Input reports',w.inputs],['Simulator',w.sim?'ON':'off']]);
rows('tsys',[['Firmware',w.version+' (built '+w.build+')'],['Chip',w.chip],['Flash',kb(w.flash)],['SDK',w.sdk],['Uptime',fmtUp(w.uptime)],['Last reset',w.reset],['IP5306 SYS_CTL',w.ip5306],['Clock',w.clock_set?w.time:badge('warn','not set')+' NTP '+w.ntp],['Time zone',w.tz],['Heap',kb(w.heap)+' free, min '+kb(w.min_heap)+', largest block '+kb(w.max_block)],['Event log',w.events_n+' entries, '+kb(w.fs_used)+' of '+kb(w.fs_total)+' flash']]);
document.getElementById('events').textContent=(d.events||[]).join('\n');
}catch(e){document.getElementById('pw').textContent='offline?'}}
tick();setInterval(tick,2000);
</script></body></html>)HTML";

static const char PAGE_CONFIG[] PROGMEM = R"HTML(<!doctype html><html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>UPS Watcher settings</title><link rel="stylesheet" href="/style.css"></head><body>
<header><h1>UPS Watcher</h1><nav><a href="/">Status</a><a href="/watcher">Watcher</a><a href="/bench">Bench</a><a href="/hid">HID</a><a class="on" href="/config">Settings</a><a href="/update">Update</a></nav></header>
<main><form method="post" action="/api/config" id="f">
<div class="card"><h2>Wi-Fi</h2>
<label>Network</label><input name="wifi_ssid" id="ssid" autocomplete="off">
<div class="btns"><button type="button" class="sec" onclick="scan()">Scan</button><span class="small" id="scanres"></span></div>
<div id="nets" class="btns"></div>
<label>Password</label><input name="wifi_pass" type="password" placeholder="(unchanged)">
<label>Hostname (mDNS name, or a full DNS name such as ups.example.com)</label><input name="hostname"></div>
<div class="card" style="margin-top:14px"><h2>NUT server</h2>
<div class="row"><div><label>UPS name (as in upsc name@host)</label><input name="ups_name"></div><div><label>Description</label><input name="ups_desc"></div></div>
<div class="row"><div><label>Username (blank = open)</label><input name="nut_user"></div><div><label>Password</label><input name="nut_pass" type="password" placeholder="(unchanged)"></div></div>
<label>Poll interval (seconds)</label><input name="poll_s" type="number" min="2" max="60">
<label>When the UPS disappears from USB</label><select name="disconnect_stale"><option value="0">Report status ALARM OFF with the last known values</option><option value="1">Report DATA-STALE (NUT default behaviour)</option></select></div>
<div class="card" style="margin-top:14px"><h2>Display &amp; misc</h2>
<div class="row"><div><label>Backlight off after (seconds, 0 = never)</label><input name="disp_timeout_s" type="number" min="0"></div><div><label>Brightness (1–255)</label><input name="brightness" type="number" min="1" max="255"></div></div>
<div class="row"><div><label>Time zone (POSIX TZ)</label><input name="tz"></div><div><label>NTP server</label><input name="ntp"></div></div>
<label>Web UI password (user "admin", blank = none)</label><input name="web_pass" type="password" placeholder="(unchanged)">
<label>Simulated UPS when none is attached (for testing clients)</label><select name="sim"><option value="0">Off</option><option value="1">On</option></select>
<div class="row"><div><label>MAX3421E CS GPIO (0 = auto)</label><input name="usb_cs" type="number"></div><div><label>MAX3421E INT GPIO</label><input name="usb_int" type="number"></div></div>
</div>
<div class="btns" style="margin-top:14px"><input type="submit" value="Save"><button type="button" class="sec" onclick="post('/api/reboot')">Reboot</button><button type="button" class="danger" onclick="if(confirm('Erase all settings?'))post('/api/factory')">Factory reset</button></div>
<p class="small">Changing Wi-Fi or hostname reboots the device. Simulator controls: <button type="button" class="sec" onclick="sim('ol')">online</button> <button type="button" class="sec" onclick="sim('ob')">on battery</button> <button type="button" class="sec" onclick="sim('lb')">low battery</button> <button type="button" class="sec" onclick="sim('off')">lost</button></p>
</form></main>
<script>
async function load(){var d=await (await fetch('/api/config')).json();for(var k in d){var e=document.querySelector('[name='+k+']');if(e&&e.type!='password')e.value=d[k]}}
async function scan(){document.getElementById('scanres').textContent='scanning…';var d=await (await fetch('/api/scan')).json();var l=document.getElementById('nets');l.innerHTML='';var seen={};d.sort(function(a,b){return b.rssi-a.rssi}).forEach(function(n){if(!n.ssid||seen[n.ssid])return;seen[n.ssid]=1;var b=document.createElement('button');b.type='button';b.className='sec';b.textContent=n.ssid+' ('+n.rssi+' dBm'+(n.open?', open':'')+')';b.onclick=function(){document.getElementById('ssid').value=n.ssid};l.appendChild(b)});document.getElementById('scanres').textContent=d.length+' networks, tap one'}
async function post(u){var r=await fetch(u,{method:'POST'});alert(r.ok?'OK':'failed')}
async function sim(m){await fetch('/api/sim?mode='+m,{method:'POST'})}
load();
</script></body></html>)HTML";

static const char PAGE_UPDATE[] PROGMEM = R"HTML(<!doctype html><html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>UPS Watcher update</title><link rel="stylesheet" href="/style.css"></head><body>
<header><h1>UPS Watcher</h1><nav><a href="/">Status</a><a href="/watcher">Watcher</a><a href="/bench">Bench</a><a href="/hid">HID</a><a href="/config">Settings</a><a class="on" href="/update">Update</a></nav></header>
<main><div class="card"><h2>Firmware update</h2><p class="small">Upload <code>firmware.bin</code> built with <code>pio run -e app</code>. The device reboots when done.</p>
<form method="post" action="/update" enctype="multipart/form-data"><input type="file" name="fw" accept=".bin"><div class="btns"><input type="submit" value="Flash"></div></form>
<p class="small" id="ver"></p></div></main>
<script>fetch('/api/status').then(r=>r.json()).then(d=>{document.getElementById('ver').textContent='Running version '+d.watcher.version})</script>
</body></html>)HTML";

static const char PAGE_HID[] PROGMEM = R"HTML(<!doctype html><html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>UPS Watcher HID</title><link rel="stylesheet" href="/style.css"></head><body>
<header><h1>UPS Watcher</h1><nav><a href="/">Status</a><a href="/watcher">Watcher</a><a href="/bench">Bench</a><a class="on" href="/hid">HID</a><a href="/config">Settings</a><a href="/update">Update</a></nav></header>
<main><div class="card"><h2>Device</h2><div id="dev" class="small"></div></div>
<div class="card" style="margin-top:14px"><h2>Feature reports being polled</h2><table id="reps"><tr><th>ID</th><th>Bytes</th><th>Raw</th><th>Age</th><th>Fails</th></tr></table></div>
<div class="card" style="margin-top:14px"><h2>Parsed report descriptor</h2><table id="fields"><tr><th>RID</th><th>T</th><th>Off</th><th>Bits</th><th>Logical</th><th>Unit</th><th>Exp</th><th>Path</th></tr></table></div>
<div class="card" style="margin-top:14px"><h2>Raw descriptor</h2><pre id="raw"></pre></div></main>
<script>
fetch('/api/hid').then(r=>r.json()).then(d=>{document.getElementById('dev').textContent=d.connected?('VID '+d.vid+' PID '+d.pid+' · '+d.mfr+' · '+d.product+' · S/N '+d.serial+' · CS G'+d.cs+' INT G'+d.int+' · descriptor '+d.desc_len+' bytes'):'No device';
var t=document.getElementById('reps');d.reports.forEach(function(r){t.innerHTML+='<tr><td>'+r.id+'</td><td>'+r.len+'</td><td class="v">'+r.raw+'</td><td>'+(r.ok?r.age+' s':'–')+'</td><td>'+r.fails+'</td></tr>'});
var f=document.getElementById('fields');d.fields.forEach(function(x){f.innerHTML+='<tr><td>'+x.rid+'</td><td>'+x.t+'</td><td>'+x.off+'</td><td>'+x.bits+'</td><td>'+x.lmin+'..'+x.lmax+'</td><td>'+x.unit+'</td><td>'+x.exp+'</td><td class="v">'+x.path+'</td></tr>'});
document.getElementById('raw').textContent=d.raw;});
</script></body></html>)HTML";

static const char PAGE_BENCH[] PROGMEM = R"HTML(<!doctype html><html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>UPS Watcher · bench test</title><link rel="stylesheet" href="/style.css">
<style>.kv td{padding:3px 6px}.kv td.k{width:46%}canvas{width:100%;height:280px;display:block}.legend span{margin-right:14px;font-size:13px}.legend i{display:inline-block;width:12px;height:3px;vertical-align:middle;margin-right:5px}
.warnbox{border:1px solid rgba(241,196,15,.4);background:rgba(241,196,15,.08);border-radius:8px;padding:10px;font-size:13px;margin-bottom:14px}#res td{font-size:13px}</style></head><body>
<header><h1>UPS Watcher</h1><nav><a href="/">Status</a><a href="/watcher">Watcher</a><a class="on" href="/bench">Bench</a><a href="/hid">HID</a><a href="/config">Settings</a><a href="/update">Update</a></nav></header>
<main>
<div class="warnbox"><b>Bench use only.</b> A test switches off the wall power to this UPS. Power the Watcher from a different outlet (not from this UPS),
and remember NUT clients see a real power failure: an <code>upsmon</code> watching this UPS will shut its host down at low battery.
While wall power is off the input plug runs a failsafe timer, so it switches itself back on even if the Watcher dies. The timer is lost if the plug itself loses power, so set the input plug to power up ON in the Shelly app.</div>
<div class="grid">
 <div class="card"><h2>Test</h2><div id="ph" class="big">…</div><div class="small" id="phsub"></div><div id="verd" style="margin-top:8px"></div>
  <div class="btns"><button id="abort" class="danger" onclick="abortTest()" style="display:none">Abort test</button></div><div class="small" id="msg" style="color:var(--warn)"></div></div>
 <div class="card"><h2>UPS now</h2><table class="kv" id="ups"></table>
  <form onsubmit="saveName(event)"><label>Name for this UPS <span id="nhint"></span></label><input id="uname" maxlength="32" placeholder="e.g. Garage rack"><div class="btns"><input type="submit" class="sec" value="Save name"></div></form></div>
 <div class="card"><h2>Plugs</h2><table class="kv" id="plugs"></table>
  <div class="btns"><button class="sec" onclick="plug(1,1)">Load on</button><button class="sec" onclick="plug(1,0)">Load off</button><button class="sec" onclick="plug(0,1)">Wall power on</button><button class="sec" onclick="plug(0,0)">Wall power off</button></div></div>
</div>
<div class="card" style="margin-top:14px"><h2>Run <span class="small" id="runinfo"></span> <a class="small" href="/api/bench/log.csv">CSV ↓</a></h2>
 <canvas id="cv"></canvas>
 <div class="legend small"><span><i style="background:#4ea1ff"></i>battery V</span><span><i style="background:#2ecc71"></i>charge %</span><span><i style="background:#f39c12"></i>load W</span><span><i style="background:rgba(241,196,15,.35);height:10px"></i>on battery</span><span><i style="background:rgba(231,76,60,.35);height:10px"></i>UPS dead</span></div>
 <table class="kv" id="rk" style="margin-top:10px"></table></div>
<div class="grid" style="margin-top:14px">
 <div class="card"><h2>New test</h2><form id="f" onsubmit="startTest(event)">
  <label>Mode</label><select name="mode" id="mode" onchange="modeUi()"><option value="timed">Timed: run on battery for a set time</option><option value="to_death">Run until the UPS dies, then check it comes back</option></select>
  <div class="row"><div id="durw"><label>Time on battery (min)</label><input name="duration_min" id="duration_min" type="number" min="1" step="1"></div>
   <div><label>Wall power stays off after death (min)</label><input name="rest_min" id="rest_min" type="number" min="0" step="1"></div></div>
  <div class="row"><div><label>Give up waiting for it to come back (min)</label><input name="return_min" id="return_min" type="number" min="1" step="1"></div>
   <div><label>Never stay on battery longer than (h)</label><input name="max_h" id="max_h" type="number" min="0.1" step="0.1"></div></div>
  <div class="row"><div><label>Keep logging the recharge (min)</label><input name="recharge_min" id="recharge_min" type="number" min="0" step="1"></div>
   <div><label>Sample every (s)</label><input name="sample_s" id="sample_s" type="number" min="2" max="60" step="1"></div></div>
  <div class="row"><div><label>Minimum charge to start (%)</label><input name="min_charge" id="min_charge" type="number" min="0" max="100" step="1"></div>
   <div><label>Timed: fail if charge falls this many × faster than predicted (0 = off)</label><input name="health_factor" id="health_factor" type="number" min="0" max="100" step="0.5"></div></div>
  <div class="btns"><input type="submit" id="startb" value="Start test"><button type="button" class="sec" onclick="defs()">Defaults</button></div></form>
  <div class="small" style="margin-top:8px">Timed: a battery-health run. Compare the energy delivered and the voltage curve between runs at the same load.
  Until it dies: when it shuts down the Watcher waits the set time, restores wall power, and checks the UPS reappears on USB and powers the load plug again.</div></div>
 <div class="card"><h2>Plug addresses</h2><form onsubmit="savePlugs(event)">
  <label>Input plug: wall → UPS (IP or host[:port])</label><input name="in" id="pin" placeholder="e.g. 10.0.1.50">
  <label>Output plug: UPS → test load (optional)</label><input name="out" id="pout" placeholder="e.g. 10.0.1.51">
  <div class="btns"><input type="submit" value="Save"></div></form>
  <div class="small" style="margin-top:8px">Shelly Gen1 or Gen2+ plugs with no password on their local web API. The output plug is powered by the UPS, so it
  drops off Wi-Fi when the UPS output dies and comes back when the output returns; that is how "did the output come back" is judged.
  Without it only the USB connection is checked.</div></div>
</div>
<div class="card" style="margin-top:14px"><h2>Results</h2><div style="overflow-x:auto"><table id="res"></table></div>
 <div class="btns"><button class="sec" onclick="clearRes()">Clear results and log</button></div></div>
</main>
<script>
var curId=null,names={},rows=[],lastPhase=null,cfgLoaded=false,fetching=false;
function $(i){return document.getElementById(i)}
function dur(s){if(s==null||s<0)return'–';s=Math.round(s);var h=Math.floor(s/3600),m=Math.floor(s%3600/60),x=s%60;return h?h+'h '+(m<10?'0':'')+m+'m':m?m+'m '+(x<10?'0':'')+x+'s':x+'s'}
function n(v,d,u){return v==null||v===''||v<0?'–':(+v).toFixed(d)+(u||'')}
function esc(s){return String(s==null?'':s).replace(/[&<>]/g,function(c){return{'&':'&amp;','<':'&lt;','>':'&gt;'}[c]})}
function vcls(v){return v=='PASS'?'ok':v=='FAIL'||v=='ERROR'?'bad':v=='ABORTED'?'warn':'mut'}
function modeUi(){$('durw').style.visibility=$('mode').value=='timed'?'visible':'hidden'}
async function post(url,body){var r=await fetch(url,{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:body||''});var t=await r.text();$('msg').textContent=r.ok?'':t;return r.ok}
async function startTest(e){e.preventDefault();if(!confirm('Switch off wall power to this UPS and start the test?'))return;await post('/api/bench/start',new URLSearchParams(new FormData($('f'))).toString());tick()}
async function abortTest(){if(confirm('Abort the test and switch wall power back on?')){await post('/api/bench/abort');tick()}}
async function plug(i,on){if(i==0&&!on&&!confirm('Cut wall power to the UPS by hand? The plug switches itself back on after 10 minutes.'))return;await post('/api/bench/plug','id='+i+'&on='+on);setTimeout(tick,800)}
async function defs(){if(await post('/api/bench/defaults')){cfgLoaded=false;tick()}}
async function clearRes(){if(confirm('Delete every stored bench result and the last run log?')){await post('/api/bench/clear');rows=[];loadResults();tick()}}
async function saveName(e){e.preventDefault();if(curId===null){$('msg').textContent='no UPS on USB yet';return}if(await post('/api/bench/name',new URLSearchParams({serial:curId,name:$('uname').value}).toString())){$('uname').blur();await tick();loadResults()}}
function upsLabel(r){var nm=(r.ups_serial&&names[r.ups_serial])||r.ups_name;return nm||r.ups_serial?(nm?'<b>'+esc(nm)+'</b>':'')+'<div class="small">'+esc([r.ups_model,r.ups_serial].filter(Boolean).join(' · '))+'</div>':'–'}
async function savePlugs(e){e.preventDefault();await post('/api/bench/plugs',new URLSearchParams(new FormData(e.target)).toString());setTimeout(tick,1500)}
function plugRow(name,p){if(!p.configured)return'<tr><td class="k">'+name+'</td><td class="small">not configured</td></tr>';
 var s=p.reachable?('<span class="badge '+(p.on?'ok':'mut')+'">'+(p.on?'ON':'OFF')+'</span> '+n(p.watts,1,' W')+(p.volts!=null?' · '+n(p.volts,1,' V'):'')):'<span class="badge bad">no answer</span>';
 return '<tr><td class="k">'+name+'</td><td>'+s+'<div class="small">'+esc(p.host)+(p.gen?' · Gen'+p.gen+' '+esc(p.model):'')+(p.err?' · '+esc(p.err):'')+(p.pending?' · sending…':'')+'</div></td></tr>'}
function hl(r){return r.health=='weak'?'<span class="badge bad">WEAK</span>':r.health=='ok'?'<span class="badge ok">OK</span>':r.health=='unclear'?'<span class="badge mut">run too short to say</span>':'–'}
function rkRows(r){if(!r)return'';var t=[['Load (on line)',n(r.base_out_w,1,' W')+(r.base_in_w!=null?' · UPS drew '+n(r.base_in_w,1,' W'):'')],['Battery before',n(r.base_charge,0,'%')+' · '+n(r.base_batt_v,1,' V')+' · UPS estimate '+dur(r.base_runtime_s)],
 ['Transfer to battery',r.ob_s>0?r.transfer_s+' s':'–'],['Time on battery',dur(r.ob_s)],['Low battery after',dur(r.lb_s)],['UPS runtime estimate after transfer',dur(r.est_runtime_s)],
 ['Voltage drop at transfer',n(r.sag_v,2,' V')],['Battery at the end',n(r.end_charge,0,'%')+' · '+n(r.end_batt_v,1,' V')+' (min '+n(r.min_batt_v,1,' V')+')'],
 ['Charge lost',n(r.charge_drop,0,' points')+(r.predicted_drop!=null?' · UPS estimate predicted '+(r.predicted_drop<1?'under 1':n(r.predicted_drop,0)):'')],['Battery',hl(r)],
 ['Energy to the load',n(r.energy_wh,1,' Wh')+(r.avg_w?' · avg '+n(r.avg_w,1,' W'):'')],['Died',r.died?'yes: '+esc(r.death_by):'no'],
 ['Back on USB after power returned',r.usb_back_s!=null?r.usb_back_s+' s':'–'],['Output back after power returned',r.out_back_s!=null?r.out_back_s+' s':'–']];
 return t.map(function(x){return'<tr><td class="k">'+x[0]+'</td><td>'+x[1]+'</td></tr>'}).join('')}
function fillCfg(c){if(cfgLoaded)return;cfgLoaded=true;$('mode').value=c.mode;$('duration_min').value=Math.round(c.duration_s/60);$('rest_min').value=Math.round(c.rest_s/60);
 $('return_min').value=Math.round(c.return_timeout_s/60);$('max_h').value=(c.max_ob_s/3600).toFixed(1);$('recharge_min').value=Math.round(c.recharge_log_s/60);$('sample_s').value=c.sample_s;$('min_charge').value=c.min_start_charge;$('health_factor').value=c.health_factor;modeUi()}
async function loadSamples(stored){if(fetching)return;if(stored<rows.length)rows=[];if(stored==rows.length){draw();return}fetching=true;
 try{var r=await fetch('/api/bench/samples?from='+rows.length);var t=await r.text();t.split('\n').forEach(function(l){if(!l)return;var a=l.split(',');rows.push(a.map(function(x,i){return i==1?x:x===''?null:+x}))})}catch(e){}
 fetching=false;draw()}
function draw(){var c=$('cv'),W=c.clientWidth,H=c.clientHeight,dpr=window.devicePixelRatio||1;c.width=W*dpr;c.height=H*dpr;var g=c.getContext('2d');g.scale(dpr,dpr);g.clearRect(0,0,W,H);
 var L=44,R=44,T=10,B=24,pw=W-L-R,ph=H-T-B;g.font='11px -apple-system,Segoe UI,sans-serif';g.fillStyle='#8b93a7';
 if(rows.length<2){g.fillText(rows.length?'collecting…':'no run logged yet',L,T+20);return}
 var t1=rows[rows.length-1][0]||1,vs=rows.map(function(r){return r[9]}).filter(function(v){return v!=null}),ws=rows.map(function(r){return r[13]}).filter(function(v){return v!=null});
 var vmin=Math.min.apply(null,vs.length?vs:[10]),vmax=Math.max.apply(null,vs.length?vs:[14]);if(vmax-vmin<1){vmin-=.5;vmax+=.5}vmin=Math.floor(vmin*2)/2;vmax=Math.ceil(vmax*2)/2;
 var wmax=Math.max.apply(null,ws.length?ws:[1]);wmax=Math.max(10,Math.ceil(wmax*1.15/10)*10);
 function X(t){return L+pw*t/t1}
 for(var i=1;i<rows.length;i++){var a=rows[i-1],ob=a[4]==1,dead=!a[2]&&!a[7];if(ob||dead){g.fillStyle=dead?'rgba(231,76,60,.22)':'rgba(241,196,15,.14)';g.fillRect(X(a[0]),T,Math.max(1,X(rows[i][0])-X(a[0])),ph)}}
 g.strokeStyle='#262b36';g.lineWidth=1;g.fillStyle='#8b93a7';
 for(var k=0;k<=4;k++){var y=T+ph*k/4;g.beginPath();g.moveTo(L,y);g.lineTo(L+pw,y);g.stroke();g.textAlign='right';g.fillText((vmax-(vmax-vmin)*k/4).toFixed(1)+'V',L-4,y+4);g.textAlign='left';g.fillText(Math.round(100-25*k)+'%',L+pw+4,y+4)}
 g.textAlign='center';for(var k=0;k<=5;k++){g.fillText(dur(t1*k/5),L+pw*k/5,H-6)}
 function line(idx,col,lo,hi,w){g.strokeStyle=col;g.lineWidth=w;g.beginPath();var pen=false;rows.forEach(function(r){var v=r[idx];if(v==null){pen=false;return}var y=T+ph*(1-(v-lo)/(hi-lo));if(pen)g.lineTo(X(r[0]),y);else g.moveTo(X(r[0]),y);pen=true});g.stroke()}
 line(13,'#f39c12',0,wmax,1.2);line(8,'#2ecc71',0,100,1.8);line(9,'#4ea1ff',vmin,vmax,2);
 g.fillStyle='#f39c12';g.textAlign='left';g.fillText('load axis 0–'+wmax+' W',L+4,T+12)}
async function loadResults(){try{var r=await fetch('/api/bench/results');var a=await r.json();
 var h='<tr><th>Started</th><th>UPS</th><th>Mode</th><th>Verdict</th><th>On battery</th><th>Load</th><th>Energy</th><th>LB after</th><th>Est. runtime</th><th>Drop</th><th>Battery</th><th>Back (out/USB)</th><th>Details</th></tr>';
 a.reverse().forEach(function(r){var d=r.start?new Date(r.start*1000).toLocaleString():'–';h+='<tr><td>'+d+'</td><td>'+upsLabel(r)+'</td><td>'+(r.mode=='timed'?'timed '+dur(r.duration_s):'to death')+'</td><td><span class="badge '+vcls(r.verdict)+'">'+r.verdict+'</span></td><td>'+dur(r.ob_s)+'</td><td>'+n(r.base_out_w,0,' W')+'</td><td>'+n(r.energy_wh,1,' Wh')+'</td><td>'+dur(r.lb_s)+'</td><td>'+dur(r.est_runtime_s)+'</td><td>'+n(r.sag_v,2,' V')+'</td><td>'+hl(r)+'</td><td>'+(r.died?(r.out_back_s!=null?r.out_back_s+'s':'–')+' / '+(r.usb_back_s!=null?r.usb_back_s+'s':'–'):'')+'</td><td class="small">'+esc(r.reason)+'</td></tr>'});
 $('res').innerHTML=a.length?h:'<tr><td class="small">No tests yet.</td></tr>'}catch(e){}}
async function tick(){try{var r=await fetch('/api/bench');var d=await r.json();fillCfg(d.cfg);
 $('ph').innerHTML='<span class="badge '+(d.active?(d.phase_id>=3&&d.phase_id<=4?'bad':'warn'):'mut')+'">'+esc(d.phase)+'</span>';
 $('phsub').textContent=d.active?('running '+dur(d.elapsed_s)+' · this phase '+dur(d.phase_s)+(d.phase_id>=2&&d.phase_id<=4?' · input failsafe '+dur(d.failsafe_s):'')):'';
 var res=d.result;$('verd').innerHTML=res&&res.verdict?'<span class="badge '+vcls(res.verdict)+'">'+res.verdict+'</span> '+esc(res.reason):'';
 $('abort').style.display=d.active?'':'none';$('startb').disabled=d.active;
 var u=d.ups||{};$('ups').innerHTML=[['Status',u.connected?esc(u.status||'?'):'<span class="badge bad">not on USB</span>'],['Model',esc(u.model||'–')],['Serial',u.id_ready?(u.serial?esc(u.serial):'none reported: name it before a test'):'–'],['Charge',n(u.charge,0,'%')],['Battery',n(u.batt_v,1,' V')],['Runtime estimate',dur(u.runtime_s)],['Load',n(u.load_pct,0,'%')],['Input',n(u.input_v,1,' V')]].map(function(x){return'<tr><td class="k">'+x[0]+'</td><td>'+x[1]+'</td></tr>'}).join('');
 names=d.names||{};var id=u.id_ready?u.serial:null;if(id!==curId||document.activeElement!=$('uname')){$('uname').value=u.id_ready?(u.name||''):''}curId=id;$('nhint').textContent=id?'(kept with serial '+id+')':id===''?'(no serial: kept until it is unplugged)':'';
 $('plugs').innerHTML=plugRow('Input (wall → UPS)',d.plugs[0])+plugRow('Output (UPS → load)',d.plugs[1]);
 if(document.activeElement!=$('pin')&&document.activeElement!=$('pout')){$('pin').value=d.plugs[0].host;$('pout').value=d.plugs[1].host}
 $('rk').innerHTML=rkRows(res);$('runinfo').textContent=d.stored_samples?d.stored_samples+' samples':'';
 loadSamples(d.stored_samples);
 if(lastPhase!==null&&lastPhase!=d.phase_id&&(d.phase_id==7||d.phase_id==6))loadResults();lastPhase=d.phase_id;
}catch(e){$('ph').textContent='offline?'}}
tick().then(loadResults);setInterval(tick,3000);window.addEventListener('resize',draw);
</script></body></html>)HTML";
