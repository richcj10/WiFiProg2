// Status page, image store API and uploads.
//
//   GET  /                     page
//   GET  /api/status           JSON: Wi-Fi, sessions, storage, replay job, images
//   POST /api/program?id=N     replay image N onto the target
//   POST /api/delete?id=N
//   POST /api/pin?id=N&on=1
//   POST /api/rename?id=N&name=...
//   POST /api/reset?boot=0|1   reset the ESP target (optionally into its bootloader)
//   POST /api/reset?target=avr reset the AVR target (pulse RESET on the ICSP header)
//   POST /upload/esp?name=..&o0=0x1000&o1=..   multipart files f0..f3 (raw .bin at those offsets)
//   POST /upload/avr?name=..                   multipart file "hex" (Intel HEX)
//   POST /upload/pic?name=..                   multipart file "hex" (PIC / dsPIC Intel HEX, stored only for now)
#include "web.h"

#include <ArduinoJson.h>
#include <LittleFS.h>
#include <MD5Builder.h>
#include <WiFi.h>

#include "app.h"
#include "config.h"
#include "replay.h"
#include "store.h"
#include "term.h"
#include "vtarget.h"

namespace {
WebServer* srv = nullptr;

const char PAGE[] PROGMEM = R"HTML(<!DOCTYPE html>
<html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>ESP-Prog-2</title>
<style>
:root{--fg:#1d1d1f;--mut:#6e6e73;--bd:#d9d9de;--bg:#fff;--acc:#0a66c2;--ok:#1a7f37;--bad:#c62828;--chip:#f2f2f5}
@media(prefers-color-scheme:dark){:root{--fg:#ececf0;--mut:#9a9aa2;--bd:#3a3a40;--bg:#1b1b1f;--acc:#4ea1ff;--ok:#3fb950;--bad:#ff6b6b;--chip:#2a2a30}}
*{box-sizing:border-box}body{font:15px/1.45 system-ui,sans-serif;color:var(--fg);background:var(--bg);max-width:980px;margin:0 auto;padding:1.2em}
h1{font-size:1.35em;margin:.2em 0 .8em}h2{font-size:1.05em;margin:1.6em 0 .6em}
table{border-collapse:collapse;width:100%}td,th{text-align:left;padding:.45em .6em;border-bottom:1px solid var(--bd);vertical-align:top}
th{font-weight:600;color:var(--mut);font-size:.85em}
.kv td:first-child{color:var(--mut);width:9em}
code{background:var(--chip);padding:.1em .35em;border-radius:4px;font-size:.88em}
button{font:inherit;padding:.3em .8em;border:1px solid var(--bd);background:var(--bg);color:var(--fg);border-radius:6px;cursor:pointer}
button.pri{background:var(--acc);border-color:var(--acc);color:#fff}button:disabled{opacity:.45;cursor:default}
button:hover:not(:disabled){filter:brightness(.92)}button:active:not(:disabled){transform:translateY(1px);filter:brightness(.8)}
input[type=text]{font:inherit;padding:.3em .5em;border:1px solid var(--bd);border-radius:6px;background:var(--bg);color:var(--fg)}
.mut{color:var(--mut)}.ok{color:var(--ok)}.bad{color:var(--bad)}.small{font-size:.85em}
.bar{height:8px;background:var(--chip);border-radius:4px;overflow:hidden}.bar>div{height:100%;background:var(--acc)}
.box{border:1px solid var(--bd);border-radius:8px;padding:.8em 1em;margin:.6em 0}
.pin{border:none;background:none;font-size:1.1em;padding:0 .2em}
.grid{display:grid;grid-template-columns:8em 1fr;gap:.4em .6em;align-items:center}
.tabs{display:flex;gap:.2em;border-bottom:1px solid var(--bd);margin:0 0 1em}
.tabs button{border:none;border-bottom:2px solid transparent;border-radius:0;background:none;padding:.5em 1em;color:var(--mut)}
.tabs button.on{border-bottom-color:var(--acc);color:var(--acc);font-weight:600}
select{font:inherit;padding:.3em .4em;border:1px solid var(--bd);border-radius:6px;background:var(--bg);color:var(--fg)}
.tbar{display:flex;flex-wrap:wrap;gap:.4em;align-items:center;margin-bottom:.6em}
#tout{height:62vh;overflow:auto;margin:0;padding:.6em .8em;background:#111;color:#d7d7d7;border-radius:8px;
 font:13px/1.35 ui-monospace,Consolas,Menlo,monospace;white-space:pre-wrap;word-break:break-all;outline:none;cursor:text}
#tout:focus{box-shadow:0 0 0 2px var(--acc)}
.tline{display:flex;gap:.4em;margin-top:.6em}.tline input{flex:1;font-family:ui-monospace,Consolas,monospace}
</style></head><body>
<h1>ESP-Prog-2 Wi-Fi programmer</h1>
<div class="tabs"><button id="tb-prog" class="on" onclick="tab('prog')">Programmer</button><button id="tb-term" onclick="tab('term')">Terminal</button></div>
<div id="tab-prog">
<table class="kv" id="st"></table>
<div class="box" id="job" hidden></div>

<h2>Stored images <span class="mut small" id="space"></span></h2>
<div class="bar"><div id="spacebar" style="width:0"></div></div>
<table id="imgs" style="margin-top:.6em"><thead><tr><th>#</th><th>Name</th><th>Target</th><th>Contents</th><th>Size</th><th>Saved</th><th></th></tr></thead><tbody></tbody></table>
<p class="mut small">Anything you flash through this Prog-2 (esptool or avrdude) is saved here automatically. When space runs out the oldest unpinned image is removed. Pin (&#9733;) images you want to keep.</p>

<h2>Upload</h2>
<div class="box"><b>ESP32 .bin files</b>
<div class="grid" style="margin-top:.5em">
<span>Name</span><input type="text" id="en" placeholder="optional">
<input type="text" id="o0" value="0x0"><input type="file" id="f0" accept=".bin">
<input type="text" id="o1" value="0x8000"><input type="file" id="f1" accept=".bin">
<input type="text" id="o2" value="0xe000"><input type="file" id="f2" accept=".bin">
<input type="text" id="o3" value="0x10000"><input type="file" id="f3" accept=".bin">
</div>
<p class="mut small">Offsets for PlatformIO/Arduino builds: bootloader 0x0 (ESP32-S3/C3/C6) or 0x1000 (ESP32), partitions 0x8000, boot_app0 0xe000, firmware 0x10000. A merged image goes at 0x0.</p>
<button class="pri" onclick="upEsp()">Upload</button> <span id="eu"></span></div>
<div class="box"><b>AVR Intel HEX</b>
<div class="grid" style="margin-top:.5em"><span>Name</span><input type="text" id="an" placeholder="optional">
<span>File</span><input type="file" id="ah" accept=".hex,.ihx"></div>
<p class="mut small">Uploaded HEX files have no chip signature, so any connected part with a known page size is accepted. Fuses are not changed.</p>
<button class="pri" onclick="upAvr()">Upload</button> <span id="au"></span></div>
<div class="box"><b>PIC / dsPIC Intel HEX</b>
<div class="grid" style="margin-top:.5em"><span>Name</span><input type="text" id="pn" placeholder="optional">
<span>File</span><input type="file" id="ph" accept=".hex,.ihx"></div>
<p class="mut small">Stored now; programming over LVP (dsPIC33 first) is being added.</p>
<button class="pri" onclick="upPic()">Upload</button> <span id="pu"></span></div>

<h2>Target</h2>
<button onclick="rst(this,'/api/reset?boot=0','ESP target reset')">Reset ESP target</button> <button onclick="rst(this,'/api/reset?boot=1','ESP target reset into bootloader')">Reset ESP into bootloader</button> <button onclick="rst(this,'/api/reset?target=avr','AVR target reset')">Reset AVR target</button> <span id="rs"></span>
<p class="mut small" id="use"></p>
</div>

<div id="tab-term" hidden>
<div class="tbar">
<button class="pri" id="tc" onclick="tConn()">Connect</button>
<select id="tbaud" onchange="tBaud()" title="Baud rate"><option>9600</option><option>19200</option><option>38400</option><option>57600</option><option>74880</option><option selected>115200</option><option>230400</option><option>460800</option><option>921600</option></select>
<select id="teol" onchange="tSave()" title="Sent for Enter"><option value="cr">CR</option><option value="lf">LF</option><option value="crlf">CR+LF</option></select>
<label class="small"><input type="checkbox" id="techo" onchange="tSave()"> local echo</label>
<button onclick="tClear()">Clear</button>
<button onclick="rst(this,'/api/reset?boot=0','ESP target reset','#trs')">Reset ESP</button>
<button onclick="rst(this,'/api/reset?boot=1','ESP target reset into bootloader','#trs')">Reset into bootloader</button>
<span id="trs" class="small"></span>
</div>
<div class="small" style="margin-bottom:.4em"><span id="tst" class="mut">Not connected.</span></div>
<pre id="tout" tabindex="0"></pre>
<div class="tline"><input type="text" id="tin" placeholder="Type a line, Enter sends it. Or click the output above and type directly."><button onclick="tSendLine()">Send</button></div>
<p class="mut small">Target UART on the PROG header. An ESP upload (esptool or a replay) always takes the UART over; the terminal pauses and picks up again when it's done, so you see the target boot.</p>
</div>

<script>
const $=s=>document.querySelector(s);
const esc=s=>String(s??'').replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
const kb=b=>b>=1048576?(b/1048576).toFixed(2)+' MB':(b/1024).toFixed(1)+' KB';
const hex=n=>'0x'+n.toString(16);
let timer;
async function post(u){const r=await fetch(u,{method:'POST'});const t=await r.text();if(!r.ok)alert(t);return r.ok;}
function fuses(m){const f=[];for(const[k,n]of[['lfuse','L'],['hfuse','H'],['efuse','E'],['lock','Lock']])if(m[k]>=0)f.push(n+'='+hex(m[k]));return f.length?'fuses '+f.join(' '):'';}
function row(m,busy){
 const tgt=m.type=='esp'?(m.chip||'ESP (any)'):m.type=='pic'?'PIC / dsPIC':(m.signature?'AVR '+m.signature:'AVR (any)');
 const what=m.type=='pic'?kb(m.flashBytes)+' (HEX bytes)':m.type=='esp'?m.segs.map(s=>hex(s.offset)+(s.md5?'':' (no verify)')).join(', '):kb(m.flashBytes)+' flash'+(fuses(m)?', '+fuses(m):'');
 const when=m.created?new Date(m.created*1000).toLocaleString():'';
 return `<tr><td>${m.id}</td><td><a href="#" onclick="ren(${m.id},'${esc(m.name).replace(/'/g,"\\'")}');return false">${esc(m.name)}</a><div class="mut small">${m.source}</div></td>
 <td>${esc(tgt)}</td><td class="small">${esc(what)}</td><td>${kb(m.bytes)}</td><td class="small">${when}</td>
 <td style="white-space:nowrap"><button class="pin" title="${m.pinned?'Pinned: never removed automatically':'Pin to keep'}" onclick="post('/api/pin?id=${m.id}&on=${m.pinned?0:1}').then(load)">${m.pinned?'&#9733;':'&#9734;'}</button>
 <button class="pri" ${busy?'disabled':''} onclick="prog(${m.id},'${esc(m.name).replace(/'/g,"\\'")}')">Program</button>
 <button ${busy?'disabled':''} onclick="del(${m.id})">Delete</button></td></tr>`;
}
async function load(){
 clearTimeout(timer);
 let s;try{s=await (await fetch('/api/status')).json();}catch(e){timer=setTimeout(load,3000);return;}
 const j=s.job,busy=j.state=='running';
 $('#st').innerHTML=`<tr><td>Wi-Fi</td><td>${esc(s.ssid)} (${s.rssi} dBm), ${s.ip}</td></tr>
 <tr><td>UART bridge</td><td>${s.uart.busy?'in use by '+s.uart.peer+(s.uart.flash?', writing '+hex(s.uart.flash.offset)+' '+s.uart.flash.pct+'%':''):'idle'}, ${s.uart.baud} baud, ${s.uart.sessions} sessions</td></tr>
 ${s.vtarget.enabled?'':'<!--'}<tr><td>Target power</td><td class="${s.vtarget.powered?'ok':'bad'}">${(s.vtarget.mv/1000).toFixed(2)} V ${s.vtarget.powered?(s.vtarget.label=='?'?'':'('+s.vtarget.label+')'):'(not powered)'}</td></tr>${s.vtarget.enabled?'':'-->'}
 <tr><td>Terminal</td><td>${s.term.connected?(s.term.owns?'open in '+s.term.peer+' at '+s.term.baud+' baud':'waiting for the UART ('+s.term.peer+')'):'closed'}</td></tr>
 <tr><td>AVR ISP</td><td>${s.isp.busy?'in use by '+s.isp.peer:'idle'}, ${s.isp.sessions} sessions${s.isp.sck?', last SCK '+s.isp.sck+' kHz':''}</td></tr>
 <tr><td>Uptime</td><td>${Math.floor(s.uptime/3600)}h ${Math.floor(s.uptime%3600/60)}m, free heap ${kb(s.heap)}</td></tr>`;
 if(j.state!='idle'){
  const cls=j.state=='ok'?'ok':j.state=='error'?'bad':'';
  $('#job').hidden=false;
  $('#job').innerHTML=`<b>${busy?'Programming':'Last replay'}:</b> #${j.id} ${esc(j.name)}
  <div class="bar" style="margin:.5em 0"><div style="width:${j.pct}%"></div></div>
  <span class="${cls}">${j.state=='ok'?'&#10003; ':j.state=='error'?'&#10007; ':''}${esc(j.msg)}</span> <span class="mut small">${j.elapsed.toFixed(1)} s</span>`;
 }
 const used=s.store.total-s.store.free;
 $('#space').textContent=`${s.images.length} images, ${kb(s.store.free)} free of ${kb(s.store.total)}`;
 $('#spacebar').style.width=(100*used/s.store.total)+'%';
 $('#imgs tbody').innerHTML=s.images.map(m=>row(m,busy)).join('')||'<tr><td colspan=7 class="mut">Nothing stored yet. Flash something through the Prog-2, or upload below.</td></tr>';
 $('#use').innerHTML=`esptool: <code>--port rfc2217://${s.host}:4000</code> &nbsp; avrdude: <code>-c arduino -P net:${s.host}:328</code>`;
 timer=setTimeout(load,busy?700:5000);
}
async function prog(id,name){if(confirm(`Program "${name}" onto the connected target?`)&&await post('/api/program?id='+id))load();}
async function del(id){if(confirm('Delete image #'+id+'?')&&await post('/api/delete?id='+id))load();}
async function ren(id,old){const n=prompt('Name',old);if(n&&n!=old&&await post(`/api/rename?id=${id}&name=${encodeURIComponent(n)}`))load();}
let rsT;
async function rst(b,u,done,out='#rs'){
 const o=$(out);clearTimeout(rsT);b.disabled=true;o.className='mut';o.textContent='Resetting...';
 try{const r=await fetch(u,{method:'POST'});const t=await r.text();
  o.className=r.ok?'ok':'bad';o.textContent=r.ok?'\u2713 '+done+' at '+new Date().toLocaleTimeString():'\u2717 '+t;}
 catch(e){o.className='bad';o.textContent='\u2717 no answer from the Prog-2';}
 b.disabled=false;rsT=setTimeout(()=>{o.textContent='';},8000);
}
async function send(url,fd,out){
 out.textContent='Uploading...';
 const r=await fetch(url,{method:'POST',body:fd});const t=await r.text();
 out.className=r.ok?'ok':'bad';out.textContent=r.ok?'Saved':t;if(r.ok)load();
}
function upEsp(){
 const fd=new FormData();const q=new URLSearchParams({name:$('#en').value});let n=0;
 for(let i=0;i<4;i++){const f=$('#f'+i).files[0];if(f){fd.append('f'+i,f);q.set('o'+i,$('#o'+i).value);n++;}}
 if(!n){alert('Choose at least one .bin file');return;}
 send('/upload/esp?'+q,fd,$('#eu'));
}
function upAvr(){
 const f=$('#ah').files[0];if(!f){alert('Choose a .hex file');return;}
 const fd=new FormData();fd.append('hex',f);
 send('/upload/avr?'+new URLSearchParams({name:$('#an').value||f.name}),fd,$('#au'));
}
function upPic(){
 const f=$('#ph').files[0];if(!f){alert('Choose a .hex file');return;}
 const fd=new FormData();fd.append('hex',f);
 send('/upload/pic?'+new URLSearchParams({name:$('#pn').value||f.name}),fd,$('#pu'));
}
// ---- tabs
function tab(n){for(const t of['prog','term']){$('#tab-'+t).hidden=t!=n;$('#tb-'+t).classList.toggle('on',t==n);}
 history.replaceState(null,'',n=='term'?'#terminal':location.pathname);if(n=='term')$('#tout').focus();}
// ---- terminal
const EOL={cr:'\r',lf:'\n',crlf:'\r\n'};
let ws=null,tWant=false,tRetry,tCarry='',tPend='',tRaf=0;
const tDec=new TextDecoder(),tEnc=new TextEncoder();
function tSet(msg,cls){const e=$('#tst');e.className=cls||'mut';e.textContent=msg;}
function tSave(){localStorage.term=JSON.stringify({baud:$('#tbaud').value,eol:$('#teol').value,echo:$('#techo').checked});}
function tLoad(){try{const s=JSON.parse(localStorage.term||'{}');if(s.baud)$('#tbaud').value=s.baud;$('#teol').value=s.eol||'crlf';$('#techo').checked=!!s.echo;}catch(e){}}
function tConn(){if(ws){tWant=false;ws.close();return;}tWant=true;tOpen();}
function tOpen(){
 clearTimeout(tRetry);
 ws=new WebSocket(`ws://${location.hostname}:81/`);ws.binaryType='arraybuffer';
 $('#tc').textContent='Disconnect';tSet('Connecting...');
 ws.onopen=()=>ws.send('baud '+$('#tbaud').value);
 ws.onmessage=e=>{
  if(typeof e.data!='string'){tPut(tDec.decode(new Uint8Array(e.data),{stream:true}));return;}
  const s=JSON.parse(e.data);
  if(s.state=='closed')tWant=false;
  tSet((s.state=='open'?'\u25CF ':'\u25CB ')+s.msg+(s.state=='open'?' ('+s.baud+' baud)':''),s.state=='open'?'ok':s.state=='closed'?'bad':'mut');
 };
 ws.onclose=()=>{ws=null;$('#tc').textContent='Connect';
  if(tWant){tSet('Connection lost, retrying...','bad');tRetry=setTimeout(tOpen,2000);}
  else if($('#tst').className!='bad')tSet('Not connected.');};
}
function tBaud(){tSave();if(ws&&ws.readyState==1)ws.send('baud '+$('#tbaud').value);}
function tSend(s){if(!ws||ws.readyState!=1){tSet('Not connected: press Connect first.','bad');return;}ws.send(tEnc.encode(s));if($('#techo').checked)tPut(s);}
function tSendLine(){const i=$('#tin');tSend(i.value+EOL[$('#teol').value]);i.value='';}
function tClear(){$('#tout').textContent='';tPend='';$('#tout').focus();}
function tPut(s){tPend+=s;if(!tRaf)tRaf=requestAnimationFrame(tFlush);}
function tFlush(){
 tRaf=0;let s=tCarry+tPend;tPend='';tCarry='';
 const m=s.match(/\x1b[^a-zA-Z]*$/);if(m){tCarry=m[0];s=s.slice(0,m.index);}
 s=s.replace(/\x1b\[[0-9;?]*[a-zA-Z]/g,'').replace(/\x1b./g,'').replace(/\r\n/g,'\n').replace(/\r/g,'');
 const o=$('#tout'),atEnd=o.scrollTop+o.clientHeight>=o.scrollHeight-8;
 let t=o.textContent;
 if(s.includes('\b')){for(const c of s)t=c=='\b'?t.slice(0,-1):t+c;}else t+=s;
 t=t.replace(/[\x00-\x08\x0b\x0c\x0e-\x1f]/g,'');
 if(t.length>300000)t=t.slice(-250000);
 o.textContent=t;if(atEnd)o.scrollTop=o.scrollHeight;
}
$('#tout').addEventListener('keydown',e=>{
 const k=e.key;let s=null;
 if(e.ctrlKey&&!e.altKey&&k.length==1){
  if((k=='c'||k=='C')&&getSelection().toString())return;
  const c=k.toUpperCase().charCodeAt(0);if(c>=64&&c<96)s=String.fromCharCode(c-64);
 }
 else if(k=='Enter')s=EOL[$('#teol').value];
 else if(k=='Backspace')s='\b';else if(k=='Tab')s='\t';else if(k=='Escape')s='\x1b';
 else if(k=='ArrowUp')s='\x1b[A';else if(k=='ArrowDown')s='\x1b[B';else if(k=='ArrowRight')s='\x1b[C';else if(k=='ArrowLeft')s='\x1b[D';
 else if(k.length==1&&!e.metaKey&&!e.altKey)s=k;
 if(s!==null){e.preventDefault();tSend(s);}
});
$('#tout').addEventListener('paste',e=>{e.preventDefault();tSend(e.clipboardData.getData('text'));});
$('#tin').addEventListener('keydown',e=>{if(e.key=='Enter'){e.preventDefault();tSendLine();}});
tLoad();
if(location.hash=='#terminal')tab('term');
load();
</script></body></html>)HTML";

// ---------------------------------------------------------------------------
// Intel HEX -> flash.rec chunks
struct HexParser {
  File* out = nullptr;
  String line;
  uint32_t base = 0;
  uint32_t cAddr = 0;
  uint16_t cLen = 0;
  uint8_t cBuf[256];
  uint32_t total = 0;
  String err;

  static int nib(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    c = toupper(c);
    return (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
  }

  bool flush() {
    if (!cLen) return true;
    if (!store::ensureSpace(cLen + 6)) {
      err = "storage full (all images pinned)";
      return false;
    }
    uint8_t hdr[6] = {uint8_t(cAddr), uint8_t(cAddr >> 8), uint8_t(cAddr >> 16), uint8_t(cAddr >> 24),
                      uint8_t(cLen), uint8_t(cLen >> 8)};
    if (out->write(hdr, 6) != 6 || out->write(cBuf, cLen) != cLen) {
      err = "write failed";
      return false;
    }
    total += cLen;
    cLen = 0;
    return true;
  }

  bool parseLine() {
    line.trim();
    if (line.isEmpty()) return true;
    if (line[0] != ':' || line.length() < 11 || (line.length() - 1) % 2) {
      err = "not an Intel HEX file";
      return false;
    }
    uint8_t b[300];
    size_t n = (line.length() - 1) / 2;
    if (n > sizeof(b)) {
      err = "HEX line too long";
      return false;
    }
    uint8_t sum = 0;
    for (size_t i = 0; i < n; i++) {
      int hi = nib(line[1 + 2 * i]), lo = nib(line[2 + 2 * i]);
      if (hi < 0 || lo < 0) {
        err = "bad HEX digit";
        return false;
      }
      b[i] = (hi << 4) | lo;
      sum += b[i];
    }
    if (sum != 0 || n != size_t(b[0]) + 5) {
      err = "HEX checksum/length error";
      return false;
    }
    uint8_t count = b[0], type = b[3];
    uint16_t addr = (b[1] << 8) | b[2];
    switch (type) {
      case 0:
        for (uint8_t i = 0; i < count; i++) {
          uint32_t a = base + addr + i;
          if (cLen && (a != cAddr + cLen || cLen == sizeof(cBuf))) {
            if (!flush()) return false;
          }
          if (!cLen) cAddr = a;
          cBuf[cLen++] = b[4 + i];
        }
        break;
      case 2: base = uint32_t((b[4] << 8) | b[5]) << 4; break;
      case 4: base = uint32_t((b[4] << 8) | b[5]) << 16; break;
      default: break;  // EOF, start address records
    }
    return true;
  }

  bool feed(const uint8_t* d, size_t n) {
    for (size_t i = 0; i < n; i++) {
      char c = d[i];
      if (c == '\n' || c == '\r') {
        if (!parseLine()) return false;
        line = "";
      } else if (line.length() < 600) {
        line += c;
      }
    }
    return true;
  }

  bool finish() { return parseLine() && flush(); }
};

// ---------------------------------------------------------------------------
// Upload state (one upload at a time)
struct Upload {
  bool active = false;
  bool ok = false;
  String err;
  ImageMeta meta;
  File file;
  bool fileOpen = false;
  MD5Builder md5;
  EspSegment seg;
  HexParser hex;
} up;

void uploadStart(const char* type) {
  store::clearTmp("upload");
  LittleFS.mkdir(store::tmpDir("upload"));
  up.meta = ImageMeta();
  up.meta.type = type;
  up.meta.source = "uploaded";
  up.meta.name = srv->arg("name");
  up.meta.name.trim();
  up.ok = true;
  up.err = "";
  up.fileOpen = false;
  up.active = true;
}

void uploadFail(const String& why) {
  if (up.ok) up.err = why;
  up.ok = false;
  if (up.fileOpen) up.file.close();
  up.fileOpen = false;
}

void onUploadEsp() {
  HTTPUpload& u = srv->upload();
  if (u.status == UPLOAD_FILE_START) {
    if (!up.active) uploadStart("esp");
    if (!up.ok || u.filename.isEmpty()) return;
    int idx = u.name.substring(1).toInt();
    up.seg = EspSegment();
    up.seg.offset = strtoul(srv->arg("o" + String(idx)).c_str(), nullptr, 0);
    up.file = LittleFS.open(store::segPath(store::tmpDir("upload"), up.meta.segs.size()), "w");
    if (!up.file) return uploadFail("cannot create file");
    up.fileOpen = true;
    up.md5.begin();
  } else if (u.status == UPLOAD_FILE_WRITE) {
    if (!up.ok || !up.fileOpen) return;
    if (!store::ensureSpace(u.currentSize)) return uploadFail("storage full (all images pinned)");
    if (up.file.write(u.buf, u.currentSize) != u.currentSize) return uploadFail("write failed");
    up.md5.add(u.buf, u.currentSize);
    up.seg.size += u.currentSize;
  } else if (u.status == UPLOAD_FILE_END) {
    if (!up.ok || !up.fileOpen) return;
    up.file.close();
    up.fileOpen = false;
    if (!up.seg.size) return;
    up.md5.calculate();
    up.seg.md5 = up.md5.toString();
    up.seg.md5Len = up.seg.size;
    up.seg.stored = up.seg.size;
    up.meta.segs.push_back(up.seg);
  } else if (u.status == UPLOAD_FILE_ABORTED) {
    uploadFail("upload aborted");
  }
}

// Intel HEX into flash.rec (byte addresses as in the file). Used for AVR and PIC images.
void onUploadHex(const char* type) {
  HTTPUpload& u = srv->upload();
  if (u.status == UPLOAD_FILE_START) {
    if (!up.active) uploadStart(type);
    if (!up.ok || up.fileOpen) return;
    up.file = LittleFS.open(store::tmpDir("upload") + "/flash.rec", "w");
    if (!up.file) return uploadFail("cannot create file");
    up.fileOpen = true;
    up.hex = HexParser();
    up.hex.out = &up.file;
  } else if (u.status == UPLOAD_FILE_WRITE) {
    if (!up.ok || !up.fileOpen) return;
    if (!up.hex.feed(u.buf, u.currentSize)) uploadFail(up.hex.err);
  } else if (u.status == UPLOAD_FILE_END) {
    if (!up.ok || !up.fileOpen) return;
    if (!up.hex.finish()) return uploadFail(up.hex.err);
    up.file.close();
    up.fileOpen = false;
    up.meta.flashBytes = up.hex.total;
    up.meta.erase = true;
  } else if (u.status == UPLOAD_FILE_ABORTED) {
    uploadFail("upload aborted");
  }
}

void finishUpload() {
  bool ok = up.active && up.ok;
  String err = up.active ? up.err : String("no file received");
  if (ok && up.meta.type == "esp" && up.meta.segs.empty()) ok = false, err = "no file received";
  if (ok && up.meta.type != "esp" && !up.meta.flashBytes) ok = false, err = "HEX file contains no data";
  up.active = false;
  if (up.fileOpen) up.file.close();
  up.fileOpen = false;
  if (!ok) {
    store::clearTmp("upload");
    srv->send(400, "text/plain", err);
    return;
  }
  if (up.meta.name.isEmpty()) {
    if (up.meta.type == "esp") {
      up.meta.name = "Upload @";
      for (auto& s : up.meta.segs) up.meta.name += " 0x" + String(s.offset, HEX);
    } else {
      up.meta.name = "HEX upload";
    }
  }
  if (up.meta.type != "esp") up.meta.name += " (" + String(up.meta.flashBytes / 1024.0f, 1) + " KB)";
  uint32_t id = store::commitTmp("upload", up.meta);
  if (!id) {
    srv->send(500, "text/plain", "could not save image");
    return;
  }
  srv->send(200, "application/json", "{\"id\":" + String(id) + "}");
}

// ---------------------------------------------------------------------------
uint32_t idArg() { return strtoul(srv->arg("id").c_str(), nullptr, 10); }

void handleStatus() {
  JsonDocument doc;
  doc["host"] = String(HOSTNAME) + ".local";
  doc["ip"] = WiFi.localIP().toString();
  doc["ssid"] = WiFi.SSID();
  doc["rssi"] = WiFi.RSSI();
  doc["uptime"] = millis() / 1000;
  JsonObject vt = doc["vtarget"].to<JsonObject>();
  vt["enabled"] = VTARGET_ENABLED;
  vt["mv"] = vtargetMillivolts();
  vt["label"] = vtargetLabel();
  vt["powered"] = vtargetPowered();
  vt["is5v"] = vtargetIs5V();
  doc["heap"] = ESP.getFreeHeap();
  JsonObject u = doc["uart"].to<JsonObject>();
  u["busy"] = uartStats.busy;
  u["peer"] = uartStats.peer.toString();
  u["baud"] = bridge.baud();
  u["sessions"] = uartStats.sessions;
  EspRecorder::Progress fp = bridge.flashProgress();
  if (fp.writing) {
    JsonObject f = u["flash"].to<JsonObject>();
    f["offset"] = fp.offset;
    f["pct"] = fp.pct();
    f["region"] = fp.regions;
  }
  JsonObject i = doc["isp"].to<JsonObject>();
  i["busy"] = ispStats.busy;
  i["peer"] = ispStats.peer.toString();
  i["sessions"] = ispStats.sessions;
  i["sck"] = isp.lastSckHz() / 1000;
  TermStatus ts = termStatus();
  JsonObject t = doc["term"].to<JsonObject>();
  t["connected"] = ts.connected;
  t["owns"] = ts.owns;
  t["peer"] = ts.peer;
  t["baud"] = ts.baud;
  JsonObject s = doc["store"].to<JsonObject>();
  s["free"] = store::freeBytes();
  s["total"] = store::totalBytes();
  doc["job"] = serialized(replay::statusJson());
  JsonArray imgs = doc["images"].to<JsonArray>();
  for (auto& m : store::list()) imgs.add(serialized(store::toJson(m)));
  String out;
  serializeJson(doc, out);
  srv->send(200, "application/json", out);
}

void handleProgram() {
  String err;
  if (replay::start(idArg(), err)) srv->send(200, "text/plain", "started");
  else srv->send(409, "text/plain", err);
}

void handleDelete() {
  if (replay::busy()) return srv->send(409, "text/plain", "a replay is running");
  if (store::remove(idArg())) srv->send(200, "text/plain", "deleted");
  else srv->send(404, "text/plain", "image not found");
}

void handlePin() {
  ImageMeta m;
  if (!store::load(idArg(), m)) return srv->send(404, "text/plain", "image not found");
  m.pinned = srv->arg("on") == "1";
  store::saveMeta(m);
  srv->send(200, "text/plain", "ok");
}

void handleRename() {
  ImageMeta m;
  if (!store::load(idArg(), m)) return srv->send(404, "text/plain", "image not found");
  String n = srv->arg("name");
  n.trim();
  if (n.isEmpty() || n.length() > 64) return srv->send(400, "text/plain", "name must be 1-64 characters");
  m.name = n;
  store::saveMeta(m);
  srv->send(200, "text/plain", "ok");
}

void handleReset() {
  if (srv->arg("target") == "avr") {
    if (!replay::lockIsp()) return srv->send(409, "text/plain", "avrdude or a replay is using the AVR target");
    isp.resetTarget();
    replay::unlockIsp();
    return srv->send(200, "text/plain", "ok");
  }
  bool boot = srv->arg("boot") == "1";
  // The web terminal only reads and writes the UART, so a reset doesn't disturb it.
  if (replay::termOwnsUart()) {
    pulseEspTarget(boot);
    return srv->send(200, "text/plain", "ok");
  }
  if (!replay::lockUart()) return srv->send(409, "text/plain", "esptool or a replay is using the ESP target");
  pulseEspTarget(boot);
  replay::unlockUart();
  srv->send(200, "text/plain", "ok");
}
}  // namespace

void webInit(WebServer& web) {
  srv = &web;
  web.on("/", HTTP_GET, [] { srv->send_P(200, "text/html", PAGE); });
  web.on("/api/status", HTTP_GET, handleStatus);
  web.on("/api/program", HTTP_POST, handleProgram);
  web.on("/api/delete", HTTP_POST, handleDelete);
  web.on("/api/pin", HTTP_POST, handlePin);
  web.on("/api/rename", HTTP_POST, handleRename);
  web.on("/api/reset", HTTP_POST, handleReset);
  web.on("/upload/esp", HTTP_POST, finishUpload, onUploadEsp);
  web.on("/upload/avr", HTTP_POST, finishUpload, [] { onUploadHex("avr"); });
  web.on("/upload/pic", HTTP_POST, finishUpload, [] { onUploadHex("pic"); });
}
