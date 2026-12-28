#pragma once

// Single-page admin UI, served from PROGMEM. Keep everything inline so the
// device needs no internet and no filesystem assets.
static const char INDEX_HTML[] PROGMEM = R"HTML(<!doctype html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<meta name="theme-color" content="#0b0f16">
<title>ZWIOO 控制台</title>
<style>
:root{--bg:#0b0f16;--card:#141b26;--panel:#0f1621;--line:#223044;--text:#e8eef8;--muted:#8b9bb4;--accent:#40dc82;--amber:#ffbe3c;--red:#ff5c5c}
*{box-sizing:border-box}
body{margin:0;background:var(--bg);color:var(--text);font:14px/1.55 -apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,"PingFang SC","Microsoft YaHei",sans-serif}
.wrap{max-width:780px;margin:0 auto;padding:0 16px 44px}
.top{position:sticky;top:0;z-index:8;margin:0 -16px;padding:12px 16px 0;background:rgba(11,15,22,.94);border-bottom:1px solid var(--line);backdrop-filter:blur(10px)}
.brand{display:flex;justify-content:space-between;align-items:flex-start;gap:12px}
h1{font-size:18px;margin:0;letter-spacing:.02em}
.sub{color:var(--muted);font-size:12px}
.chips{display:flex;gap:6px;flex-wrap:wrap;justify-content:flex-end}
.chip{font-size:11px;color:var(--muted);border:1px solid var(--line);border-radius:99px;padding:3px 9px;white-space:nowrap}
.chip.live{color:var(--accent);border-color:#1f4a34;background:#0e2118}
.chip.live.bad{color:var(--amber);border-color:#5a4a1e;background:#241d0e}
.tabs{display:flex;gap:4px;overflow-x:auto;margin-top:10px;padding-bottom:8px;scrollbar-width:none}
.tabs::-webkit-scrollbar{display:none}
.tab{flex:none;border:0;background:transparent;color:var(--muted);font:inherit;font-size:13px;padding:8px 14px;border-radius:99px;cursor:pointer;white-space:nowrap}
.tab.on{background:#1b2a3f;color:var(--text);font-weight:600}
.tab.warn::after{content:"";display:inline-block;width:6px;height:6px;margin-left:6px;border-radius:50%;background:var(--red);vertical-align:middle}
.panel{display:none;padding-top:14px}
.panel.on{display:block}
.card{background:var(--card);border:1px solid var(--line);border-radius:14px;padding:14px;margin-bottom:12px}
.card-head{display:flex;align-items:center;justify-content:space-between;gap:10px;margin-bottom:10px}
h2{font-size:13px;margin:0;color:var(--muted);font-weight:600;letter-spacing:.08em}
.row{display:flex;gap:10px;flex-wrap:wrap;align-items:center}
.grid2{display:grid;grid-template-columns:1fr 1fr;gap:10px}
.tiles{display:grid;grid-template-columns:repeat(3,1fr);gap:8px;margin-bottom:12px}
.tile{background:var(--card);border:1px solid var(--line);border-radius:12px;padding:10px 12px;min-width:0}
.tile span{display:block;color:var(--muted);font-size:11px}
.tile b{display:block;font-size:14px;font-weight:600;white-space:nowrap;overflow:hidden;text-overflow:ellipsis;margin-top:2px}
.tile i{display:block;font-style:normal;color:var(--muted);font-size:11px;margin-top:1px}
.quota-grid{display:grid;grid-template-columns:1fr 1fr;gap:12px}
.quota-grid .card{margin-bottom:0}
.bar{height:8px;background:#0b1220;border-radius:99px;overflow:hidden}
.bar>i{display:block;height:100%;border-radius:99px}
.acct{display:grid;grid-template-columns:minmax(56px,86px) 1fr 44px;gap:8px;align-items:center;margin:8px 0 3px}
.acct b{font-weight:600;font-size:13px;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.acct em{font-style:normal;text-align:right;font-weight:600;font-size:13px}
.acct .wlab{font-weight:400;font-size:12px;color:var(--muted)}
.wline{color:var(--muted);font-size:12px;margin:0 0 7px}
.stamp{color:var(--muted);font-size:11px;margin-top:8px}
.empty{color:var(--muted);font-size:12px;padding:8px 0}
.stamp + .acct{margin-top:10px}
label{display:block;color:var(--muted);font-size:12px;margin:12px 0 5px}
input,select{width:100%;background:#0b1220;border:1px solid var(--line);color:var(--text);border-radius:10px;padding:10px 12px;font:inherit;font-size:16px}
input[type=range]{padding:0;accent-color:var(--accent)}
input[type=checkbox]{width:auto;margin:0}
button{font:inherit;cursor:pointer}
button.primary{background:var(--accent);color:#04120a;border:0;border-radius:10px;padding:11px 16px;font-weight:700}
button.ghost{background:transparent;color:var(--text);border:1px solid var(--line);border-radius:10px;padding:10px 14px}
button.sm{padding:6px 12px;font-size:12px;border-radius:9px}
button.danger{color:var(--red);border-color:#5a2630}
button:disabled{opacity:.5;cursor:not-allowed}
button.link{background:none;border:0;color:var(--accent);padding:8px 0 0;font-size:12px}
.actions{display:flex;gap:10px;flex-wrap:wrap;margin-top:14px}
.actions .primary{flex:1;min-width:150px}
.plugins{display:grid;grid-template-columns:repeat(auto-fit,minmax(110px,1fr));gap:8px}
.plugin{border:1px solid var(--line);background:var(--panel);color:var(--text);border-radius:12px;padding:12px 8px;font-size:13px;transition:.15s}
.plugin.on{border-color:var(--accent);box-shadow:inset 0 0 0 1px var(--accent);color:var(--accent)}
.hint{color:var(--muted);font-size:12px;margin:10px 0 0}
.sep{border:0;border-top:1px solid var(--line);margin:14px 0}
.kv{display:grid;grid-template-columns:auto 1fr;gap:6px 16px;font-size:13px}
.kv span:nth-child(odd){color:var(--muted)}
.banner{background:#241d0e;border:1px solid #5a4a1e;color:#ffd479;border-radius:12px;padding:10px 12px;margin-top:14px;font-size:13px}
.filebox{display:block;border:1px dashed var(--line);border-radius:12px;padding:18px 12px;text-align:center;background:var(--panel);margin:0}
.filebox b{display:block;color:var(--text);font-size:13px}
.filebox span{display:block;color:var(--muted);font-size:11px;margin-top:3px}
progress{width:100%;height:8px;accent-color:var(--accent);margin-top:12px}
#toast{position:fixed;left:50%;bottom:22px;transform:translateX(-50%) translateY(8px);background:#1d2a3c;border:1px solid var(--line);padding:9px 16px;border-radius:99px;font-size:13px;opacity:0;transition:.2s;pointer-events:none;z-index:9;white-space:nowrap;max-width:92vw;overflow:hidden;text-overflow:ellipsis}
#toast.show{opacity:1;transform:translateX(-50%) translateY(0)}
footer{color:var(--muted);font-size:11px;text-align:center;margin-top:20px}
@media(max-width:600px){.tiles{grid-template-columns:repeat(2,1fr)}.quota-grid{grid-template-columns:1fr}.grid2{grid-template-columns:1fr}}
</style>
</head>
<body>
<div class=wrap>
<div class=top>
  <div class=brand>
    <div>
      <h1>ZWIOO 控制台</h1>
      <div class=sub id=sub>连接中…</div>
    </div>
    <div class=chips>
      <span class=chip id=fw>v—</span>
      <span class="chip live" id=live>在线</span>
    </div>
  </div>
  <nav class=tabs>
    <button class="tab on" data-tab=overview>概览</button>
    <button class=tab data-tab=display>显示</button>
    <button class=tab data-tab=quota>额度</button>
    <button class=tab data-tab=network>网络</button>
    <button class=tab data-tab=system>系统</button>
  </nav>
</div>

<div class=banner id=apBanner hidden>设备处于配置热点模式：连接 WiFi <b>ZWIOO-Setup</b> 后访问 <b>192.168.4.1</b></div>

<main>
<section class="panel on" id=tab-overview>
  <div class=tiles>
    <div class=tile><span>WiFi</span><b id=tWifi>—</b><i id=tRssi></i></div>
    <div class=tile><span>IP 地址</span><b id=tIp>—</b><i id=tAp></i></div>
    <div class=tile><span>剩余内存</span><b id=tHeap>—</b><i></i></div>
    <div class=tile><span>运行时间</span><b id=tUp>—</b><i></i></div>
    <div class=tile><span>显示插件</span><b id=tPlugin>—</b><i></i></div>
    <div class=tile><span>当前亮度</span><b id=tLevel>—</b><i id=tNight></i></div>
  </div>
  <div class=quota-grid>
    <div class=card>
      <div class=card-head><h2>MAGPIE 额度</h2><button class="ghost sm" data-act=refresh>刷新</button></div>
      <div id=qMini></div>
      <button class=link data-goto=quota>管理 magpie ›</button>
    </div>
    <div class=card>
      <div class=card-head><h2>CLI PROXY</h2><button class="ghost sm" data-act=clipRefresh>刷新</button></div>
      <div id=cMini></div>
      <button class=link data-goto=quota>管理 CLI Proxy ›</button>
    </div>
  </div>
</section>

<section class=panel id=tab-display>
  <div class=card>
    <div class=card-head><h2>显示插件</h2><span class=sub>点选立即生效</span></div>
    <div class=plugins id=plugins></div>
  </div>
  <div class=card>
    <div class=card-head><h2>屏幕亮度</h2><span class=sub id=briVal>—</span></div>
    <input type=range id=brightness min=0 max=100 step=5>
    <div class=hint>拖动即时预览，松手自动保存。</div>
    <hr class=sep>
    <div class=grid2>
      <div><label>夜间开始（0–23 时）</label><input type=number id=nightStart min=0 max=23></div>
      <div><label>夜间结束（0–23 时）</label><input type=number id=nightEnd min=0 max=23></div>
    </div>
    <label>夜间亮度 <b id=nightVal>—</b></label>
    <input type=range id=nightBrightness min=0 max=100 step=5>
    <div class=actions><button class=primary id=saveDisplay>保存显示设置</button></div>
  </div>
</section>

<section class=panel id=tab-quota>
  <div class=card>
    <div class=card-head><h2>MAGPIE 额度</h2><button class="ghost sm" data-act=refresh>立即刷新</button></div>
    <div id=quotaFull></div>
    <hr class=sep>
    <label>额度地址</label>
    <input id=magpieUrl placeholder="http://192.168.0.3:3425/v1/magpie/quotas?kept=1&holds=0">
    <div class=grid2>
      <div><label>刷新间隔（秒）</label><input type=number id=refreshSec min=15 max=3600></div>
      <div><label>magpie 密钥</label><input id=magpieKey type=password placeholder="留空不改" autocomplete=new-password></div>
    </div>
    <div class=actions><button class=primary id=saveMagpie>保存 magpie 设置</button></div>
  </div>

  <div class=card>
    <div class=card-head><h2>CLI PROXY（CODEX）</h2><button class="ghost sm" data-act=clipRefresh>立即刷新</button></div>
    <div id=clipFull></div>
    <hr class=sep>
    <label>CLIProxyAPI 地址</label>
    <input id=clipUrl placeholder="https://your-cliproxy.example.com">
    <label>Management Key</label>
    <input id=clipKey type=password placeholder="management key" autocomplete=new-password>
    <div class=grid2 style="margin-top:10px">
      <div><label style="margin-top:0">刷新间隔（秒）</label><input type=number id=clipRefreshSec min=60 max=3600></div>
    </div>
    <div class=actions><button class=primary id=saveClip>保存 CLI Proxy 设置</button></div>
    <div class=hint>设备直接通过 HTTPS 请求 CLIProxyAPI，Management Key 保存在设备本地配置中。</div>
  </div>
</section>

<section class=panel id=tab-network>
  <div class=card>
    <div class=card-head><h2>WIFI</h2><span class=sub id=currentSsid></span></div>
    <div class=grid2>
      <div><label>WiFi 名称</label><input id=wifiSsid placeholder="留空不改" autocomplete=off></div>
      <div><label>WiFi 密码</label><input id=wifiPass type=password placeholder="留空不改" autocomplete=new-password></div>
    </div>
    <div class=hint>修改后设备会断开重连；20 秒连不上会自动开热点 <b>ZWIOO-Setup</b>（<b>192.168.4.1</b>）。</div>
  </div>
  <div class=card>
    <div class=card-head><h2>管理密码</h2><span class=sub>HTTP Basic Auth · 用户 admin</span></div>
    <label>新密码</label>
    <input id=adminPass type=password placeholder="留空不改" autocomplete=new-password>
    <label style="display:flex;gap:8px;align-items:center;color:var(--text);margin-top:12px">
      <input type=checkbox id=clearAdmin> 清除管理密码（恢复局域网免密）
    </label>
    <div class=actions><button class=primary id=saveNetwork>保存网络设置</button></div>
    <div class=hint>设置或修改密码后，浏览器会要求重新登录一次。</div>
  </div>
</section>

<section class=panel id=tab-system>
  <div class=card>
    <div class=card-head><h2>设备信息</h2></div>
    <div class=kv id=sysInfo></div>
  </div>
  <div class=card>
    <div class=card-head><h2>固件升级</h2><span class=sub>OTA</span></div>
    <label class=filebox for=file>
      <input type=file id=file accept=".bin,application/octet-stream" hidden>
      <b id=fileName>选择 firmware.bin</b>
      <span>只上传 PlatformIO 生成的固件，升级后自动重启</span>
    </label>
    <div class=actions><button class=primary id=ota>上传并升级</button></div>
    <progress id=prog value=0 max=100 style="display:none"></progress>
    <div class=hint id=otaMsg></div>
  </div>
  <div class=card>
    <div class=card-head><h2>设备操作</h2><span class=sub>配置和额度数据不会丢失</span></div>
    <div class=row>
      <button class=ghost id=reboot>重启设备</button>
      <button class="ghost danger" id=reset>恢复默认设置</button>
    </div>
  </div>
</section>
</main>

<footer>ZWIOO · ESP8266 · ST7789 240×240</footer>
</div>
<div id=toast></div>
<script>
const $=s=>document.querySelector(s);
const $$=s=>Array.from(document.querySelectorAll(s));
let pollTimer=null, pluginList=[], pluginNames={}, cfg={};

const esc=s=>String(s==null?'':s).replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));
const color=p=>p<=20?'var(--red)':p<=50?'var(--amber)':'var(--accent)';
function toast(msg){const t=$('#toast');t.textContent=msg;t.classList.add('show');clearTimeout(t._t);t._t=setTimeout(()=>t.classList.remove('show'),2400);}
function bar(p){p=Math.max(0,Math.min(100,p|0));return `<div class=bar><i style="width:${p}%;background:${color(p)}"></i></div>`;}
function stamp(s){return `<div class=stamp>${s}</div>`;}
function fmtUp(sec){sec=sec|0;if(sec<60)return sec+' 秒';const m=Math.floor(sec/60);if(m<60)return m+' 分钟';const h=Math.floor(m/60);if(h<24)return h+' 小时 '+(m%60)+' 分';return Math.floor(h/24)+' 天 '+(h%24)+' 小时';}

async function api(url,opt){
  const r=await fetch(url,opt);
  if(r.status===401)throw new Error('需要登录');
  if(!r.ok)throw new Error('HTTP '+r.status);
  return (r.headers.get('content-type')||'').includes('json')?r.json():r.text();
}
const post=(url,body)=>api(url,{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(body||{})});

function magpieH(q,mini){
  if(!q||!q.ok||!q.accounts||!q.accounts.length)return '<div class=empty>还没有额度数据</div>';
  return q.accounts.map(a=>`
    <div class=acct><b title="${esc(a.p)}">${esc(a.p)}</b>${bar(a.pct)}<em style="color:${color(a.pct)}">${a.pct}%</em></div>
    ${mini?'':(a.w||[]).map(w=>`<div class=wline>${esc(w.l)} · ${esc(w.a)} · 剩 ${w.p}%</div>`).join('')}
  `).join('') + stamp(`读取于 ${esc(q.last||'—')}${q.age>=0?' · '+q.age+' 秒前':''}`);
}
function clipH(c,mini){
  if(!c||!c.configured)return '<div class=empty>未配置 CLIProxyAPI</div>';
  if(!c.ok||!c.accounts||!c.accounts.length){
    const em=c.error||'';
    let msg='等待数据';
    if(em==='not configured')msg='请填写 Management Key';
    else if(em.startsWith('auth'))msg='认证失败 / IP 被封禁';
    else if(em.startsWith('no codex')||em.startsWith('no credentials')||em.startsWith('no quota'))msg='没有可用的额度数据';
    else if(em.includes('network')||em.includes('credentials HTTP')||em.startsWith('bad api'))msg='网络错误，检查 API 地址';
    else if(em)msg=em;
    return `<div class=empty>${esc(msg)}</div>`;
  }
  return c.accounts.map(a=>{
    if(a.failed)return `<div class=acct><b>${esc(a.n)}</b><span class=sub>读取失败</span><em>—</em></div>`;
    if(mini){
      const w=(a.w&&a.w[0])||{l:'5h',r:0};
      return `<div class=acct><b title="${esc(a.n)}">${esc(a.n)}</b>${bar(w.r)}<em style="color:${color(w.r)}">${w.r}%</em></div>`+
        `<div class=wline>${(a.w||[]).map(x=>esc(x.l)+' 剩 '+x.r+'%').join(' · ')}</div>`;
    }
    const first=(a.w&&a.w.length)?a.w[0].r:0;
    return `<div class=acct><b title="${esc(a.n)}">${esc(a.n)}</b><span class=sub>${esc(a.plan||'codex')}</span><em style="color:${color(first)}">${first}%</em></div>`+
      (a.w||[]).map(w=>`<div class=acct><b class=wlab>${esc(w.l)}</b>${bar(w.r)}<em style="color:${color(w.r)}">${w.r}%</em></div>`).join('');
  }).join('') + stamp(`更新于 ${esc(c.last||'—')}${c.age>=0?' · '+c.age+' 秒前':''}`);
}

async function loadStatus(){
  const s=await api('/api/status');
  $('#sub').textContent=s.ap?('配置热点 · '+(s.ip||'192.168.4.1')):(s.ip||'无网络')+(s.ssid?' · '+s.ssid:'');
  $('#fw').textContent='v'+s.fw;
  const live=$('#live');
  live.textContent=s.ap?'热点':'在线';
  live.classList.toggle('bad',!!s.ap);
  $('#apBanner').hidden=!s.ap;

  $('#tWifi').textContent=s.ap?'ZWIOO-Setup':(s.ssid||'—');
  $('#tRssi').textContent=s.ap?'等待配置':(s.rssi?s.rssi+' dBm':'未连接');
  $('#tIp').textContent=s.ip||'—';
  $('#tAp').textContent=s.ap?'配置热点':'';
  $('#tHeap').textContent=(s.heap/1024).toFixed(1)+' KB';
  $('#tUp').textContent=fmtUp(s.uptime);
  $('#tPlugin').textContent=pluginNames[s.plugin]||s.plugin;
  $('#tLevel').textContent=s.level+'%';
  $('#tNight').textContent=s.night?'夜间模式':'';

  $('#qMini').innerHTML=magpieH(s.quota,true);
  $('#cMini').innerHTML=clipH(s.clip,true);
  $('#quotaFull').innerHTML=magpieH(s.quota,false);
  $('#clipFull').innerHTML=clipH(s.clip,false);
  $('#sysInfo').innerHTML=`
    <span>固件版本</span><span>v${esc(s.fw)}</span>
    <span>设备 IP</span><span>${esc(s.ip||'—')}</span>
    <span>WiFi</span><span>${esc(s.ssid||'—')}${s.rssi?' · '+s.rssi+' dBm':''}</span>
    <span>剩余内存</span><span>${(s.heap/1024).toFixed(1)} KB</span>
    <span>运行时间</span><span>${fmtUp(s.uptime)}</span>
    <span>当前插件</span><span>${esc(pluginNames[s.plugin]||s.plugin)}</span>`;
  document.querySelector('.tab[data-tab=quota]').classList.toggle('warn', !!(s.clip&&s.clip.configured&&!s.clip.ok));
  $$('.plugin').forEach(b=>b.classList.toggle('on',b.dataset.id===s.plugin));
}

async function loadPlugins(){
  const r=await api('/api/plugins');
  pluginList=r.plugins||[];
  pluginNames={};
  pluginList.forEach(p=>pluginNames[p.id]=p.name);
  $('#plugins').innerHTML=pluginList.map(p=>`<button class=plugin data-id="${esc(p.id)}">${esc(p.name)}</button>`).join('');
  $$('.plugin').forEach(b=>{
    b.onclick=async()=>{
      try{await post('/api/config',{plugin:b.dataset.id});$$('.plugin').forEach(x=>x.classList.toggle('on',x===b));toast('已切换到 '+b.textContent);loadStatus().catch(()=>{});}
      catch(e){toast(e.message);}
    };
  });
}

async function loadConfig(){
  const c=await api('/api/config');
  cfg=c;
  $('#brightness').value=c.brightness;
  $('#nightBrightness').value=c.nightBrightness;
  $('#nightStart').value=c.nightStart;
  $('#nightEnd').value=c.nightEnd;
  $('#refreshSec').value=c.refreshSec;
  $('#wifiSsid').value=c.wifiSsid||'';
  $('#currentSsid').textContent='当前：'+(c.wifiSsid||'—');
  $('#magpieUrl').value=c.magpieUrl||'';
  $('#wifiPass').placeholder=c.wifiPassSet?'已设置，留空不改':'留空不改';
  $('#magpieKey').placeholder=c.keySet?'已设置，留空不改':'sk-...';
  $('#adminPass').placeholder=c.adminSet?'已设置，留空不改':'不设置则局域网免密';
  $('#clipUrl').value=c.clipUrl||'';
  $('#clipKey').value='';
  $('#clipKey').placeholder=c.clipKeySet?'已设置，留空不改':'management key';
  $('#clipRefreshSec').value=c.clipRefreshSec||300;
  updateLabels();
}
function updateLabels(){
  $('#briVal').textContent=$('#brightness').value+'%';
  $('#nightVal').textContent=$('#nightBrightness').value+'%';
}

async function saveFields(body,msg){
  try{
    const r=await post('/api/config',body);
    toast(r.reconnect?'已保存，正在连接新 WiFi…':msg);
    if(r.reconnect){stopPolling();setTimeout(()=>{waitBack();startPolling();},1500);}
    else setTimeout(()=>loadStatus().catch(()=>{}),600);
    return r;
  }catch(e){toast(e.message);return null;}
}

$('#saveDisplay').onclick=async()=>{
  await saveFields({
    brightness:+$('#brightness').value,
    nightBrightness:+$('#nightBrightness').value,
    nightStart:+$('#nightStart').value,
    nightEnd:+$('#nightEnd').value
  },'显示设置已保存');
};

$('#saveMagpie').onclick=async()=>{
  const body={magpieUrl:$('#magpieUrl').value.trim(),refreshSec:+$('#refreshSec').value};
  const k=$('#magpieKey').value.trim(); if(k)body.magpieKey=k;
  const r=await saveFields(body,'magpie 设置已保存');
  if(r)$('#magpieKey').value='';
};

$('#saveClip').onclick=async()=>{
  const url=$('#clipUrl').value.trim();
  if(!url)return toast('请填写 CLIProxyAPI 地址');
  const body={clipUrl:url,clipRefreshSec:+$('#clipRefreshSec').value};
  const k=$('#clipKey').value.trim(); if(k)body.clipKey=k;
  const r=await saveFields(body,'CLI Proxy 设置已保存');
  if(r){
    $('#clipKey').value='';
    if(k)$('#clipKey').placeholder='已设置，留空不改';
  }
};

$('#saveNetwork').onclick=async()=>{
  const body={};
  const ssid=$('#wifiSsid').value.trim(); if(ssid&&ssid!==cfg.wifiSsid)body.wifiSsid=ssid;
  const wp=$('#wifiPass').value; if(wp)body.wifiPass=wp;
  const ap=$('#adminPass').value; if(ap)body.adminPass=ap;
  if($('#clearAdmin').checked)body.clearAdmin=true;
  if(!Object.keys(body).length)return toast('没有需要保存的修改');
  const r=await saveFields(body,'网络设置已保存');
  if(r){
    $('#wifiPass').value='';$('#adminPass').value='';$('#clearAdmin').checked=false;
    loadConfig().catch(()=>{});
  }
};

let briTimer=null;
$('#brightness').addEventListener('input',()=>{
  updateLabels();
  clearTimeout(briTimer);
  briTimer=setTimeout(()=>post('/api/config',{brightness:+$('#brightness').value}).catch(e=>toast(e.message)),250);
});
$('#nightBrightness').addEventListener('input',updateLabels);

$$('[data-act=refresh]').forEach(b=>b.onclick=async()=>{
  try{await post('/api/refresh');toast('已请求刷新 magpie 额度');setTimeout(()=>loadStatus().catch(()=>{}),1500);}catch(e){toast(e.message);}
});
$$('[data-act=clipRefresh]').forEach(b=>b.onclick=async()=>{
  try{await post('/api/clip/refresh');toast('已请求刷新 CLI Proxy 额度');setTimeout(()=>loadStatus().catch(()=>{}),2000);}catch(e){toast(e.message);}
});
$$('[data-goto]').forEach(b=>b.onclick=()=>showTab(b.dataset.goto));
function showTab(name){
  $$('.tab').forEach(t=>t.classList.toggle('on',t.dataset.tab===name));
  $$('.panel').forEach(p=>p.classList.toggle('on',p.id==='tab-'+name));
  try{history.replaceState(null,'','#'+name);}catch(e){}
}
$$('.tab').forEach(t=>t.onclick=()=>showTab(t.dataset.tab));
const initial=(location.hash||'').slice(1);
if(initial&&document.getElementById('tab-'+initial))showTab(initial);

function startPolling(){
  stopPolling();
  const tick=async()=>{
    try{await loadStatus();}catch(e){}
    pollTimer=setTimeout(tick,3000);
  };
  pollTimer=setTimeout(tick,3000);
}
function stopPolling(){clearTimeout(pollTimer);pollTimer=null;}
async function waitBack(){
  for(let i=0;i<40;i++){
    try{await loadStatus();toast('设备已恢复');return;}catch(e){}
    await new Promise(r=>setTimeout(r,1000));
  }
  toast('设备没有响应，请手动刷新');
}

$('#reboot').onclick=async()=>{
  if(!confirm('确定重启设备？'))return;
  try{await post('/api/reboot');toast('设备重启中…');stopPolling();setTimeout(()=>{waitBack().then(startPolling);},1500);}catch(e){toast(e.message);}
};
$('#reset').onclick=async()=>{
  if(!confirm('恢复默认设置？WiFi、密钥和插件配置都会重置。'))return;
  if(!confirm('真的要恢复默认吗？'))return;
  try{await post('/api/reset');toast('恢复中，设备将重启…');stopPolling();setTimeout(()=>{waitBack().then(startPolling);},1500);}catch(e){toast(e.message);}
};

$('#file').onchange=()=>{
  const f=$('#file').files[0];
  $('#fileName').textContent=f?f.name:'选择 firmware.bin';
};
$('#ota').onclick=()=>{
  const f=$('#file').files[0];
  if(!f)return toast('先选择 firmware.bin');
  if(!confirm('上传 '+f.name+'（'+(f.size/1024).toFixed(0)+' KB）并升级？'))return;
  const fd=new FormData(); fd.append('firmware',f);
  const xhr=new XMLHttpRequest();
  xhr.open('POST','/update');
  $('#ota').disabled=true;
  $('#prog').style.display='block';$('#prog').value=0;$('#otaMsg').textContent='上传中…';
  stopPolling();
  xhr.upload.onprogress=e=>{if(e.lengthComputable)$('#prog').value=e.loaded/e.total*100;};
  xhr.onload=()=>{
    const ok=xhr.status===200&&xhr.responseText.trim()==='OK';
    $('#ota').disabled=false;
    if(ok){$('#otaMsg').textContent='升级成功，设备重启中…';setTimeout(()=>{waitBack().then(startPolling);},2500);}
    else{$('#otaMsg').textContent='升级失败：'+(xhr.responseText||('HTTP '+xhr.status));startPolling();}
  };
  xhr.onerror=()=>{$('#ota').disabled=false;$('#otaMsg').textContent='上传失败，检查网络后重试';startPolling();};
  xhr.send(fd);
};

(async()=>{
  try{
    await loadPlugins();
    await loadConfig();
    await loadStatus();
    startPolling();
  }catch(e){toast(e.message);}
})();
</script>
</body>
</html>)HTML";
