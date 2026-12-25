#include "util/WebRemote.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
using NativeSock = SOCKET;
using SockLen = int;
static NativeSock toNativeSock(intptr_t s) { return static_cast<SOCKET>(s); }
static void closeSock(intptr_t s) { closesocket(toNativeSock(s)); }
static bool sockValid(intptr_t s) { return toNativeSock(s) != INVALID_SOCKET; }
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
using NativeSock = int;
using SockLen = socklen_t;
static NativeSock toNativeSock(intptr_t s) { return static_cast<int>(s); }
static void closeSock(intptr_t s) { close(toNativeSock(s)); }
static bool sockValid(intptr_t s) { return s >= 0; }
#endif

namespace it {

namespace {

const char* kRemoteHtml = R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Image Tunnel Settings</title>
<style>
*{box-sizing:border-box}
:root{--bg:#0b0f17;--card:#141b27;--card2:#1a2333;--bdr:#263248;--txt:#eaf0fa;--mut:#8d9bb2;--acc:#3b7bf6;--acc2:#5a95ff;--ok:#3fd683;--warn:#f5b841;--err:#ff6b57}
body{margin:0;padding:12px 14px 48px;font-family:-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,sans-serif;background:var(--bg);color:var(--txt);max-width:760px;margin:0 auto;line-height:1.35}
header{position:sticky;top:0;z-index:20;background:rgba(11,15,23,.94);backdrop-filter:blur(10px);padding:10px 0 8px;border-bottom:1px solid var(--bdr);margin-bottom:12px}
.hdr-top{display:flex;justify-content:space-between;align-items:center;gap:8px;flex-wrap:wrap}
h1{font-size:1.15rem;margin:0;font-weight:650;letter-spacing:.01em}
.pills{display:flex;gap:6px;flex-wrap:wrap;font-size:.76rem}
.pill{padding:3px 9px;border-radius:999px;background:var(--card2);color:#a8c7ff;border:1px solid var(--bdr)}
.pill.ok{color:var(--ok)}
.pill.warn{color:var(--warn)}
.actbar{display:flex;gap:6px;flex-wrap:wrap;margin-top:8px}
.tabs{display:flex;gap:6px;margin-top:8px;overflow-x:auto;padding-bottom:2px}
.tab{flex:1;min-width:74px;padding:8px 10px;border-radius:8px;border:1px solid var(--bdr);background:var(--card);color:var(--mut);font-size:.86rem;font-weight:600;cursor:pointer;text-align:center}
.tab.active{background:var(--acc);border-color:var(--acc2);color:#fff}
.card{background:var(--card);border:1px solid var(--bdr);border-radius:12px;padding:13px 14px;margin-bottom:12px}
.sec{font-size:.74rem;text-transform:uppercase;letter-spacing:.07em;color:var(--mut);margin:0 0 10px;font-weight:650}
.row{display:flex;gap:8px;flex-wrap:wrap;align-items:center}
.grid2{display:grid;grid-template-columns:repeat(auto-fit,minmax(220px,1fr));gap:8px 14px}
.ctrl{display:flex;flex-direction:column;gap:4px;margin-bottom:10px}
.ctrl-inline{display:flex;justify-content:space-between;align-items:center;gap:10px;padding:6px 0;border-bottom:1px solid rgba(38,50,72,.45)}
.ctrl-inline:last-child{border-bottom:0}
.lbl{display:flex;justify-content:space-between;align-items:center;font-size:.86rem;color:#d2dceb;gap:8px}
.val{color:#9cc2ff;font-variant-numeric:tabular-nums;font-size:.82rem;font-weight:600}
button{padding:7px 11px;border-radius:8px;border:1px solid #2f3f5c;background:var(--card2);color:var(--txt);font-size:.84rem;font-weight:550;cursor:pointer}
button:hover{border-color:#4b6796}
button.active{background:var(--acc);border-color:var(--acc2);color:#fff}
button.primary{background:#2357bd;border-color:var(--acc2);color:#fff}
button.danger{background:#4d1e24;border-color:#8a333d;color:#ffd0d5}
button.sm{padding:5px 9px;font-size:.78rem}
input[type=range]{width:100%;accent-color:var(--acc2);margin:2px 0}
input[type=text],input[type=number],select{width:100%;padding:7px 9px;border-radius:7px;border:1px solid #30405c;background:#0e1420;color:var(--txt);font-size:.86rem}
input[type=checkbox]{width:18px;height:18px;accent-color:var(--acc2);cursor:pointer;flex:0 0 auto}
.chk{display:flex;align-items:center;gap:8px;font-size:.86rem;color:#d5dfee;cursor:pointer;padding:4px 0}
.btn-grid{display:flex;gap:6px;flex-wrap:wrap}
.btn-grid button{flex:1;min-width:80px}
.models-grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(135px,1fr));gap:4px 10px;margin-top:8px}
.note{font-size:.8rem;color:var(--mut);margin-top:4px;word-break:break-word}
.err{font-size:.82rem;color:var(--err);margin-top:6px;word-break:break-word}
.toast{position:fixed;bottom:16px;left:50%;transform:translateX(-50%);background:#1c2940;border:1px solid var(--acc2);color:#fff;padding:8px 16px;border-radius:999px;font-size:.84rem;opacity:0;pointer-events:none;transition:opacity .2s;z-index:50}
.toast.show{opacity:1}
</style></head><body>
<header>
  <div class="hdr-top">
    <h1>Image Tunnel</h1>
    <div class="pills" id="pills"><span class="pill">Connecting...</span></div>
  </div>
  <div class="actbar">
    <button class="primary" onclick="act('save')">Save</button>
    <button id="pauseBtn" onclick="act('pause')">Pause</button>
    <button onclick="act('next_mode')">Next Mode</button>
    <button onclick="act('favorite')">Favorite</button>
    <button onclick="act('reload_server')">Reload Server</button>
  </div>
  <div class="tabs" id="tabs"></div>
</header>
<main id="app"><div class="card">Loading settings...</div></main>
<div class="toast" id="toast"></div>
)HTML" R"HTML(<script>
let S=null, tab='mode', dirtyUntil=0, toastTimer=null;
const TABS=[['mode','Mode'],['sources','Sources'],['fx','Light FX'],['quality','Quality'],['system','System']];
const MODES=['floating','tunnel','grid','maze','Christmas','random'];
const MOODS=['museum','neon','cinema','chaos','classic','custom'];
const COZY=new Set(['lantern','candle','lava_lamp','desk_lamp','flashlight','lighthouse','teapot','campfire','chandelier','bulb','torch']);
const SCIFI=new Set(['ufo','rocket','planet','saturn','raygun','satellite','robot','comet','star','crystal','orb']);

function showToast(m){const t=document.getElementById('toast');t.textContent=m;t.classList.add('show');clearTimeout(toastTimer);toastTimer=setTimeout(()=>t.classList.remove('show'),2000);}
function esc(s){return String(s??'').replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]));}
function isEditing(){const a=document.activeElement;return a&&(a.tagName==='INPUT'||a.tagName==='SELECT')||Date.now()<dirtyUntil;}
function markBusy(){dirtyUntil=Date.now()+900;}

async function act(type,value=''){
  try{
    await fetch('/api/action',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({type,value})});
    if(type==='save')showToast('Saved config');
    else if(type==='favorite')showToast('Favorited current image');
    else if(type==='regenerate_tree')showToast('Generating new tree...');
    setTimeout(()=>poll(true),180);
  }catch(e){showToast('Action failed');}
}

async function patch(obj){
  markBusy();
  try{
    await fetch('/api/config',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(obj)});
    setTimeout(()=>poll(true),220);
  }catch(e){showToast('Update failed');}
}

function setModeField(key,val,flags={}){
  const m=S.activeMode;
  const o={modes:{[m]:{[key]:val}},...flags};
  if(S.config?.modes?.[m])S.config.modes[m][key]=val;
  patch(o);
}
function setPi(key,val,flags={}){
  const o={globals:{pi:{[key]:val}},...flags};
  if(S.config?.globals?.pi)S.config.globals.pi[key]=val;
  patch(o);
}
function setFx(key,val,flags={}){
  const o={globals:{fx:{[key]:val}},...flags};
  if(S.config?.globals?.fx)S.config.globals.fx[key]=val;
  patch(o);
}
function setGlob(key,val,flags={}){
  const o={globals:{[key]:val},...flags};
  if(S.config?.globals)S.config.globals[key]=val;
  patch(o);
}

function sliderHtml(id,label,val,min,max,step,dec,onCommit){
  const num=Number(val??0);
  return `<div class="ctrl"><div class="lbl"><span>${esc(label)}</span><span class="val" id="v_${id}">${num.toFixed(dec)}</span></div>
  <input type="range" min="${min}" max="${max}" step="${step}" value="${num}"
    oninput="markBusy();document.getElementById('v_${id}').textContent=(+this.value).toFixed(${dec})"
    onchange="${onCommit}"></div>`;
}
function selectHtml(label,val,opts,onChange){
  const os=opts.map(o=>{const[v,t]=Array.isArray(o)?o:[o,o];return `<option value="${esc(v)}"${String(v)===String(val)?' selected':''}>${esc(t)}</option>`;}).join('');
  return `<div class="ctrl"><div class="lbl"><span>${esc(label)}</span></div><select onchange="${onChange}">${os}</select></div>`;
}
function chkHtml(label,checked,onChange){
  return `<label class="chk"><input type="checkbox"${checked?' checked':''} onchange="${onChange}"><span>${esc(label)}</span></label>`;
}

function renderTabs(){
  document.getElementById('tabs').innerHTML=TABS.map(([k,n])=>`<button class="tab${tab===k?' active':''}" onclick="tab='${k}';render(true)">${n}</button>`).join('');
}

function renderHeader(){
  const rt=S.runtime||{};
  const t=S.tempC>=0?` · ${S.tempC.toFixed(0)}°C`:'';
  const g=S.gpuMs>0?` · GPU ${S.gpuMs.toFixed(1)} ms`:'';
  const hdr=rt.hdrActive?'HDR':'SDR';
  document.getElementById('pills').innerHTML=
    `<span class="pill ok">${(S.fps||0).toFixed(0)} fps${g}${t}</span>`+
    `<span class="pill">${esc(S.activeMode||'')} · ${hdr}</span>`+
    (S.nowPlaying?`<span class="pill">${esc(S.nowPlaying)}</span>`:'');
  const pb=document.getElementById('pauseBtn');
  pb.textContent=S.paused?'Resume':'Pause';
  pb.className=S.paused?'active':'';
}

function renderModeTab(cfg,pi,m,caps){
  const mode=S.activeMode;
  const curSel=pi.randomMode?'random':mode;
  let h=`<div class="card"><div class="sec">Display Mode</div>
    <div class="btn-grid">${MODES.map(x=>`<button class="${curSel===x?'active':''}" onclick="act('switch_mode','${x}')">${esc(x)}</button>`).join('')}</div>`;
  if(pi.randomMode){
    h+=`<div style="margin-top:12px">`+
      sliderHtml('rint','Switch Every (s)',pi.randomInterval,10,600,5,0,"setPi('randomInterval',+this.value)")+
      selectHtml('Mode Transition',pi.randomTransition,['crossfade','fade','warp'],"setPi('randomTransition',this.value)")+
      chkHtml('Include Christmas in Random',pi.includeChristmasInRandom,"setPi('includeChristmasInRandom',this.checked)")+
      `<div class="note">Active mode: <b>${esc(mode)}</b> (settings below apply to it)</div></div>`;
  }
  h+=`</div><div class="card"><div class="sec">Mood Preset &amp; Common</div>
    <div class="btn-grid" style="margin-bottom:10px">${MOODS.filter(x=>x!=='custom').map(x=>`<button class="${pi.moodPreset===x?'active':''}" onclick="act('mood','${x}')">${esc(x)}</button>`).join('')}</div>`+
    sliderHtml('spd','Speed',m.cameraSpeed,0.1,4.0,0.05,2,"setModeField('cameraSpeed',+this.value)")+
    sliderHtml('fog','Fog Density',m.fogDensity,0,0.02,0.0005,4,"setModeField('fogDensity',+this.value)")+
    sliderHtml('opc','Opacity',S.opacity??1,0,1,0.02,2,"patch({opacity:+this.value})")+
    chkHtml('Card Bevel / 3D Slab',pi.cardBevel,"setPi('cardBevel',this.checked)")+`</div>`;

  h+=`<div class="card"><div class="sec">${esc(mode)} Settings</div>`;
  if(mode==='floating'){
    h+=sliderHtml('frad','Float Radius',m.tunnelRadius,10,100,1,1,"setModeField('tunnelRadius',+this.value,{rebuild:true})")+
      sliderHtml('fimg','Image Size',m.imageSize,30,90,1,1,"setModeField('imageSize',+this.value,{rebuild:true})")+
      sliderHtml('fcnt','Float Count',m.totalImages,10,caps.maxFloating||150,1,0,"setModeField('totalImages',+this.value,{resetReload:true})")+
      selectHtml('Collisions',m.floatingCollisions,['off','makeway','physics'],"setModeField('floatingCollisions',this.value)")+
      sliderHtml('fspn','Spin Speed',m.rotationSpeed,0,5,0.05,2,"setModeField('rotationSpeed',+this.value)")+
      chkHtml('Stop Rotation',m.noRotation,"setModeField('noRotation',this.checked)");
  }else if(mode==='tunnel'){
    h+=sliderHtml('trad','Tunnel Radius',m.tunnelRadius,10,100,1,1,"setModeField('tunnelRadius',+this.value,{rebuild:true})")+
      sliderHtml('timg','Image Size',m.imageSize,30,90,1,1,"setModeField('imageSize',+this.value,{rebuild:true})")+
      sliderHtml('tdep','Tunnel Depth',m.tunnelRows,1,caps.maxTunnelRows||20,1,0,"setModeField('tunnelRows',+this.value,{rebuild:true})")+
      selectHtml('Image Rotation',m.tunnelRotation,[0,90,180,270],"setModeField('tunnelRotation',+this.value,{rebuild:true})")+
      chkHtml('Wormhole Curve',pi.tunnelCurve,"setPi('tunnelCurve',this.checked)")+
      (pi.tunnelCurve?sliderHtml('tcrv','Curve Strength',pi.tunnelCurveStrength,0,1,0.02,2,"setPi('tunnelCurveStrength',+this.value)"):'');
  }else if(mode==='grid'){
    h+=sliderHtml('gimg','Image Size',m.imageSize,30,90,1,1,"setModeField('imageSize',+this.value,{rebuild:true})")+
      sliderHtml('gw','Grid Width',m.gridCols,2,caps.maxGridDim||12,1,0,"setModeField('gridCols',+this.value,{rebuild:true})")+
      sliderHtml('gh','Grid Height',m.gridRows,2,caps.maxGridDim||12,1,0,"setModeField('gridRows',+this.value,{rebuild:true})")+
      sliderHtml('gsp','Grid Spacing',m.gridSpacing,100,1000,10,0,"setModeField('gridSpacing',+this.value,{rebuild:true})")+
      sliderHtml('grnd','Path Randomness',m.pathRandomness,0,1,0.02,2,"setModeField('pathRandomness',+this.value)")+
      sliderHtml('gebg','Edge Buffer',m.gridEdgeBuffer,0,5,1,0,"setModeField('gridEdgeBuffer',+this.value)")+
      chkHtml('Wave & Banking',pi.gridWave,"setPi('gridWave',this.checked)");
  }else if(mode==='maze'){
    const tex=cfg.globals.availableTextures||[];
    const regOpts=caps.desktop?['fade','warp','flip','cut']:['fade','warp','cut'];
    h+=chkHtml('Show Minimap',m.showMazeMap,"setModeField('showMazeMap',this.checked)")+
      sliderHtml('msz','Maze Size',m.mazeComplexity,11,caps.maxMazeComplexity||31,2,0,"setModeField('mazeComplexity',+this.value,{rebuild:true})")+
      sliderHtml('mimg','Image Count',m.mazeImageCount,5,caps.maxMazeImages||120,1,0,"setModeField('mazeImageCount',+this.value,{rebuild:true})")+
      sliderHtml('mwlk','Walking Speed',m.mazeWalkingSpeed,0.2,5.0,0.1,1,"setModeField('mazeWalkingSpeed',+this.value)")+
      selectHtml('Nav Style',m.navStyle,['win95','modern','curator'],"setModeField('navStyle',this.value)")+
      sliderHtml('mspt','Spotlight Size',m.mazeSpotlightAngle,0.1,1.57,0.02,2,"setModeField('mazeSpotlightAngle',+this.value)")+
      sliderHtml('msph','Spotlight Height',m.mazeSpotlightHeight,2,15,0.2,1,"setModeField('mazeSpotlightHeight',+this.value)")+
      sliderHtml('mtil','Texture Tiling',m.mazeTextureTiling,0.5,8,0.1,1,"setModeField('mazeTextureTiling',+this.value)")+
      selectHtml('Regen Transition',pi.regenTransition,regOpts,"setPi('regenTransition',this.value)")+
      selectHtml('Wall Texture',m.mazeWallTexture,tex,"setModeField('mazeWallTexture',this.value,{materialsChanged:true})")+
      selectHtml('Floor Texture',m.mazeFloorTexture,tex,"setModeField('mazeFloorTexture',this.value,{materialsChanged:true})")+
      selectHtml('Ceiling Texture',m.mazeCeilingTexture,tex,"setModeField('mazeCeilingTexture',this.value,{materialsChanged:true})");
  }else if(mode==='Christmas'){
    h+=`<div class="row" style="margin-bottom:10px"><button class="primary" onclick="act('regenerate_tree')">Generate New Tree</button>`+
      chkHtml('Include in Random Mode',pi.includeChristmasInRandom,"setPi('includeChristmasInRandom',this.checked)")+`</div>`+
      sliderHtml('creg','New Tree Every (s)',pi.treeRegenInterval,20,600,5,0,"setPi('treeRegenInterval',+this.value)")+
      selectHtml('Tree Theme',pi.treeTheme,['random','classic','winter','jewel','peppermint','woodland','adaptive'],"setPi('treeTheme',this.value,{rebuild:true})")+
      selectHtml('Light Style',pi.treeLightStyle,['random','string','fairy','cluster','cascade'],"setPi('treeLightStyle',this.value,{rebuild:true})")+
      selectHtml('Light Pattern',pi.treeBlinkPattern||'random',[['random','Random'],['combination','Combination (Auto)'],['waves','In Waves'],['sequential','Sequential'],['slo_glo','Slo-Glo'],['chasing','Chasing / Flash'],['slow_fade','Slow Fade'],['twinkle','Twinkle / Flash'],['steady','Steady On'],['red_tip','Retro: Red-Tip Series'],['red_tip_parallel','Retro: Red-Tip Random'],['thermal_flasher','Retro: Plug-In Thermal'],['marquee','Retro: Marquee Chaser']],"setPi('treeBlinkPattern',this.value)")+
      (caps.desktop?selectHtml('Pine Needles',pi.treeNeedles||'high',['off','medium','high','ultra'],"setPi('treeNeedles',this.value,{rebuild:true})"):'')+
      sliderHtml('cdns','Ornament Density',pi.treeOrnamentDensity,0.4,1.6,0.05,2,"setPi('treeOrnamentDensity',+this.value,{rebuild:true})")+
      sliderHtml('cpho','Photo Ornaments',m.totalImages,8,caps.maxChristmasImages||44,1,0,"setModeField('totalImages',+this.value,{resetReload:true})")+
      selectHtml('Regen Transition',pi.regenTransition,['fade','warp','cut'],"setPi('regenTransition',this.value)");
  }
  return h+`</div>`;
}

function renderSourcesTab(cfg,pi,caps,rt){
  const g=cfg.globals;
  let h=`<div class="card"><div class="sec">Server Source</div>
    <div class="ctrl"><div class="lbl"><span>Server / Root URL or Path</span></div>
      <div class="row"><input id="srcInp" type="text" style="flex:1" value="${esc(pi.source)}" placeholder="http://server:port/ or /path/to/root">
      <button class="primary" onclick="setPi('source',document.getElementById('srcInp').value,{sourceChanged:true})">Apply</button></div></div>`+
    selectHtml('Server Folder',g.serverPath,g.imageFolders||[], "setGlob('serverPath',this.value,{reloadSequence:true})") +
    selectHtml('Server Quality',g.quality,['full','half','quarter'],"setGlob('quality',this.value,{reloadSequence:true})") +
    `<div class="grid2">
      <div class="ctrl"><div class="lbl"><span>Start #</span></div><input id="sStart" type="number" value="${g.serverStart}"></div>
      <div class="ctrl"><div class="lbl"><span>End #</span></div><input id="sEnd" type="number" value="${g.serverEnd}"></div>
    </div>
    <div class="row">
      <button onclick="patch({globals:{serverStart:+document.getElementById('sStart').value,serverEnd:+document.getElementById('sEnd').value},reloadSequence:true})">Reload Range</button>
      <button onclick="act('reload_server')">Reload Server Config</button>
    </div></div>`;

  h+=`<div class="card"><div class="sec">Local Image Folder (Recursive)</div>
    <div class="ctrl"><div class="row"><input id="locInp" type="text" style="flex:1" value="${esc(pi.localFolder)}" placeholder="/path/to/photos">
      <button onclick="setPi('localFolder',document.getElementById('locInp').value,{reloadSequence:true})">Set</button></div></div>`+
    chkHtml('Use Local Image Folder',pi.useLocalFolder,"patch({globals:{pi:{useLocalFolder:this.checked,useVideoFolder:this.checked?false:S.config.globals.pi.useVideoFolder,useVideoFile:this.checked?false:S.config.globals.pi.useVideoFile}},reloadSequence:true})") + `</div>`;

  if(caps.video){
    h+=`<div class="card"><div class="sec">Local Video Source (Folder or Single File)</div>
      <div class="ctrl"><div class="lbl"><span>Video Folder</span></div><div class="row"><input id="vidInp" type="text" style="flex:1" value="${esc(pi.videoFolder)}" placeholder="/path/to/videos">
        <button onclick="setPi('videoFolder',document.getElementById('vidInp').value,{reloadSequence:true})">Set</button></div></div>`+
      chkHtml('Use Local Video Folder',pi.useVideoFolder,"patch({globals:{pi:{useVideoFolder:this.checked,useVideoFile:this.checked?false:S.config.globals.pi.useVideoFile,useLocalFolder:this.checked?false:S.config.globals.pi.useLocalFolder}},reloadSequence:true})") +
      `<div class="ctrl" style="margin-top:8px"><div class="lbl"><span>Single Video File</span></div><div class="row"><input id="vidFileInp" type="text" style="flex:1" value="${esc(pi.videoFile)}" placeholder="/path/to/movie.mkv">
        <button onclick="setPi('videoFile',document.getElementById('vidFileInp').value,{reloadSequence:true})">Set</button></div></div>`+
      chkHtml('Use Single Video File',pi.useVideoFile,"patch({globals:{pi:{useVideoFile:this.checked,useVideoFolder:this.checked?false:S.config.globals.pi.useVideoFolder,useLocalFolder:this.checked?false:S.config.globals.pi.useLocalFolder}},reloadSequence:true})") +
      chkHtml('Avoid Intros & Credits',pi.videoSkipEnds,"setPi('videoSkipEnds',this.checked,{videoOptionsChanged:true})") +
      (pi.videoSkipEnds?selectHtml('Skip Amount',pi.videoSkipMode,['auto','custom'],"setPi('videoSkipMode',this.value,{videoOptionsChanged:true})"):'') +
      (pi.videoSkipEnds&&pi.videoSkipMode==='custom'?
        sliderHtml('vst','Skip Start (min)',pi.videoSkipStartMin,0,30,0.5,1,"setPi('videoSkipStartMin',+this.value,{videoOptionsChanged:true})") +
        sliderHtml('ven','Skip End (min)',pi.videoSkipEndMin,0,30,0.5,1,"setPi('videoSkipEndMin',+this.value,{videoOptionsChanged:true})"):'') +
      (!pi.useVideoFile?sliderHtml('vmin','Skip Shorter Than (s)',pi.videoMinLengthSec,0,600,10,0,"setPi('videoMinLengthSec',+this.value,{videoOptionsChanged:true})"):'') +
      `<div class="grid2">`+
        chkHtml('Reject Black Frames',pi.videoRejectBlack,"setPi('videoRejectBlack',this.checked,{videoOptionsChanged:true})") +
        chkHtml('Crop Letterbox',pi.videoCropLetterbox,"setPi('videoCropLetterbox',this.checked,{videoOptionsChanged:true})") +
        chkHtml('HDR Tone Map',pi.videoHdrToneMap,"setPi('videoHdrToneMap',this.checked,{videoOptionsChanged:true})") +
        chkHtml('Fast Keyframe Grab',pi.videoKeyframeOnly,"setPi('videoKeyframeOnly',this.checked,{videoOptionsChanged:true})") +
        chkHtml('HW Video Decode',pi.videoHwAccel,"setPi('videoHwAccel',this.checked,{videoOptionsChanged:true})") +
        (caps.desktop?chkHtml('Living Frames (looping clips)',pi.livingFrames,"setPi('livingFrames',this.checked,{videoOptionsChanged:true})"):'') +
      `</div>`+
      (caps.desktop&&pi.livingFrames?sliderHtml('lfc','Active Living Clips',pi.livingFramesCount,1,6,1,0,"setPi('livingFramesCount',+this.value,{videoOptionsChanged:true})"):'') +
      `<div class="row" style="margin-top:8px"><button onclick="act('rescan_videos')">Rescan Video Folder</button></div>`+
      (rt.videoStatus?`<div class="note">${esc(rt.videoStatus)}</div>`:'')+`</div>`;
  }
  return h;
}

function setModelsFilter(kind){
  const all=S.caps?.models||[];
  let dis=[];
  if(kind==='none')dis=[...all];
  else if(kind==='cozy')dis=all.filter(n=>!COZY.has(n));
  else if(kind==='scifi')dis=all.filter(n=>!SCIFI.has(n));
  setFx('disabledModels',dis,{lightsChanged:true});
}
function toggleModel(name,enabled){
  const cur=new Set(S.config?.globals?.fx?.disabledModels||[]);
  if(enabled)cur.delete(name); else cur.add(name);
  setFx('disabledModels',[...cur],{lightsChanged:true});
}

function renderFxTab(pi,fx,m,caps){
  const mode=S.activeMode;
  const hasMoving=(mode!=='maze'&&mode!=='Christmas');
  const vqOpts=caps.desktop?[[0,'Fast (Analytic)'],[1,'Medium (Raymarched)'],[2,'High (God-Rays)']]:[[0,'Fast (Analytic)'],[1,'Medium (Raymarched)']];
  let h=`<div class="card"><div class="sec">Lighting &amp; Atmosphere</div>`+
    (hasMoving?sliderHtml('lspd','Light Speed',m.lightSpeed,0,30,0.5,1,"setModeField('lightSpeed',+this.value)"):'')+
    sliderHtml('amb','Ambient Brightness',m.ambientIntensity,0,3,0.05,2,"setModeField('ambientIntensity',+this.value)")+
    (hasMoving?sliderHtml('lcnt','Light Count',m.lightCount,0,caps.maxLightCount||8,1,0,"setModeField('lightCount',+this.value,{lightsChanged:true})"):'')+
    sliderHtml('lint','Light Intensity',m.lightIntensity,0,3000,25,0,"setModeField('lightIntensity',+this.value)")+
    (mode!=='Christmas'?selectHtml('Light Color',m.lightColorMode,['white','random','adaptive'],"setModeField('lightColorMode',this.value,{lightsChanged:true})"):'')+
    chkHtml('Adaptive Image Palette',pi.adaptivePalette,"setPi('adaptivePalette',this.checked)")+
    (pi.adaptivePalette?sliderHtml('astr','Palette Strength',pi.adaptiveStrength,0,1,0.02,2,"setPi('adaptiveStrength',+this.value)"):'')+
    `<div class="grid2">`+
      chkHtml('Volumetric Light Shafts',pi.volumetricLights,"setPi('volumetricLights',this.checked)")+
      chkHtml('Dust Motes / Snow',pi.dustMotes,"setPi('dustMotes',this.checked)")+
    `</div>`+
    (pi.volumetricLights?
      sliderHtml('vint','Volumetric Intensity',pi.volumetricIntensity,0,2,0.05,2,"setPi('volumetricIntensity',+this.value)")+
      selectHtml('Volumetric Quality',pi.volumetricQuality,vqOpts,"setPi('volumetricQuality',+this.value)"):'')+
    chkHtml('Audio Reactive Pulse',pi.audioReactive,"setPi('audioReactive',this.checked,{audioChanged:true})")+
    (pi.audioReactive?sliderHtml('asns','Audio Sensitivity',pi.audioSensitivity,0,2,0.05,2,"setPi('audioSensitivity',+this.value)"):'')+
    `</div>`;

  if(hasMoving){
    const sRes=[];for(let r=256;r<=(caps.maxFxShadowRes||512);r*=2)sRes.push(r);
    const dis=new Set(fx.disabledModels||[]);
    const models=caps.models||[];
    h+=`<div class="card"><div class="sec">Light FX (Moving Orbs &amp; Models)</div>`+
      chkHtml('Light FX Enabled (off = classic orbs)',fx.enabled,"setFx('enabled',this.checked,{lightsChanged:true})")+
      (fx.enabled?
        sliderHtml('chs','Chaos',fx.chaos,0,1,0.02,2,"setFx('chaos',+this.value)")+
        `<div class="grid2">`+
          chkHtml('Flight Paths',fx.paths,"setFx('paths',this.checked,{lightsChanged:true})")+
          chkHtml('3D Models',fx.models,"setFx('models',this.checked,{lightsChanged:true})")+
          chkHtml('Particles',fx.emitters,"setFx('emitters',this.checked)")+
          chkHtml('Light Flashes',fx.flashes,"setFx('flashes',this.checked)")+
          chkHtml('Picture Hits',fx.impacts,"setFx('impacts',this.checked)")+
          chkHtml('Bloom',fx.bloom,"setFx('bloom',this.checked)")+
          chkHtml('Spotlights',fx.spotlights,"setFx('spotlights',this.checked,{lightsChanged:true})")+
          (fx.spotlights?chkHtml('Spotlight Shadows',fx.shadows,"setFx('shadows',this.checked)"):'')+
        `</div>`+
        (fx.impacts?sliderHtml('imp','Max Hits / min',fx.impactsPerMinute,0,20,0.5,1,"setFx('impactsPerMinute',+this.value)"):'')+
        (fx.emitters?sliderHtml('mp','Max Particles',fx.maxParticles,0,caps.maxParticles||4096,100,0,"setFx('maxParticles',+this.value)"):'')+
        (fx.spotlights&&fx.shadows?
          sliderHtml('ssp','Shadowed Spots',fx.maxShadowedSpots,0,caps.maxShadowedSpots||1,1,0,"setFx('maxShadowedSpots',+this.value)")+
          selectHtml('Spot Shadow Res',fx.shadowRes,sRes,"setFx('shadowRes',+this.value)"):'')+
        (fx.models&&models.length?`<div style="margin-top:10px"><div class="sec">Enabled 3D Models</div>
          <div class="row"><button class="sm" onclick="setModelsFilter('all')">All</button><button class="sm" onclick="setModelsFilter('none')">None</button>
            <button class="sm" onclick="setModelsFilter('cozy')">Cozy</button><button class="sm" onclick="setModelsFilter('scifi')">Sci-Fi</button></div>
          <div class="models-grid">${models.map(n=>chkHtml(n,!dis.has(n),`toggleModel('${esc(n)}',this.checked)`)).join('')}</div></div>`:'')
      :'')+`</div>`;
  }
  return h;
}

function renderQualityTab(pi,m,caps){
  const presets=caps.desktop?['low','medium','high','ultra']:['performance','quality'];
  const capOpts=caps.desktop?[[0,'Unlocked (VRR)'],[30,'30 fps'],[60,'60 fps'],[120,'120 fps']]:[[60,'60 fps'],[30,'30 fps']];
  const msaaOpts=caps.desktop?[0,2,4,8]:[0,4];
  const shOpts=caps.desktop?['off','nearest','all']:['off','nearest'];
  const shRes=caps.desktop?[256,512,1024,2048,4096]:[256,512];
  const edges=caps.desktop?[512,1024,2048,4096]:[256,512,1024,2048];
  const maxA=Math.max(1,Math.min(caps.maxAnisotropy||4,caps.gpuMaxAniso||16));
  const upMB=Math.max(1,Math.round((pi.uploadBytesPerFrame||6291456)/(1024*1024)));

  return `<div class="card"><div class="sec">Quality Preset &amp; Display</div>
    <div class="btn-grid" style="margin-bottom:10px">${presets.map(p=>`<button class="${pi.qualityPreset===p?'active':''}" onclick="act('quality_preset','${p}')">${esc(p)}</button>`).join('')}</div>`+
    selectHtml('Frame Cap',pi.frameCap,capOpts,"setPi('frameCap',+this.value,{frameCapChanged:true})") +
    selectHtml('Monitor Rotation (CW)',pi.rotation,[0,90,180,270],"setPi('rotation',+this.value)") +
    `</div><div class="card"><div class="sec">HDR, Shading &amp; Resolution</div>`+
    chkHtml('Linear HDR Pipeline',pi.hdrPipeline,"setPi('hdrPipeline',this.checked)") +
    (pi.hdrPipeline?
      selectHtml('Tone Mapper',pi.toneMap,['agx','pbr_neutral','aces','none'],"setPi('toneMap',this.value)") +
      sliderHtml('exp','Exposure',pi.exposure,0.25,3.0,0.05,2,"setPi('exposure',+this.value)"):'') +
    chkHtml('Soft Shadows (PCF)',pi.softShadows,"setPi('softShadows',this.checked)") +
    (caps.desktop?chkHtml('Depth of Field (Floating)',pi.dofEnabled,"setPi('dofEnabled',this.checked)") +
      (pi.dofEnabled?sliderHtml('dof','DoF Strength',pi.dofStrength,0,1,0.02,2,"setPi('dofStrength',+this.value)"):'') :'') +
    sliderHtml('rsc','Render Scale',pi.renderScale,0.5,caps.maxRenderScale||1.0,0.05,2,"setPi('renderScale',+this.value)") +
    selectHtml('MSAA',pi.msaa,msaaOpts,"setPi('msaa',+this.value)") +
    sliderHtml('ani','Anisotropy',m.anisotropyLevel,1,maxA,1,0,"setModeField('anisotropyLevel',+this.value,{anisoChanged:true})") +
    sliderHtml('lpd','Lights per Draw',pi.maxLights,1,caps.maxLightsPerDraw||4,1,0,"setPi('maxLights',+this.value)") +
    selectHtml('Maze Shadows',pi.mazeShadows,shOpts,"setPi('mazeShadows',this.value)") +
    (pi.mazeShadows!=='off'?selectHtml('Maze Shadow Res',m.mazeShadowRes,shRes,"setModeField('mazeShadowRes',+this.value)"):'') +
    `<div class="grid2">`+
      chkHtml('Normal Maps (maze)',pi.normalMaps,"setPi('normalMaps',this.checked)") +
      (caps.desktop?chkHtml('Roughness/PBR (maze)',pi.roughnessMaps,"setPi('roughnessMaps',this.checked)"):'') +
    `</div></div><div class="card"><div class="sec">Textures &amp; Streaming</div>`+
    selectHtml('Max Texture Edge',pi.maxTextureEdge,edges,"setPi('maxTextureEdge',+this.value,{resetReload:true})") +
    sliderHtml('tmb','Texture Budget (MB)',pi.textureMemoryMB,128,caps.desktop?16384:2048,64,0,"setPi('textureMemoryMB',+this.value,{resetReload:true})") +
    sliderHtml('umb','Upload MB / Frame',upMB,1,caps.desktop?128:32,1,0,"setPi('uploadBytesPerFrame',(+this.value)*1048576)") +
    sliderHtml('tpf','Textures / Frame',m.maxUploadsPerFrame,1,20,1,0,"setModeField('maxUploadsPerFrame',+this.value)") +
    chkHtml('Auto Quality',pi.autoQuality,"setPi('autoQuality',this.checked)") + `</div>`;
}

function renderSystemTab(cfg,pi,m,caps,rt){
  const g=cfg.globals;
  return `<div class="card"><div class="sec">Overlays &amp; Display</div>`+
    chkHtml('Show Performance Overlay (P)',g.showStats,"setGlob('showStats',this.checked)") +
    chkHtml('Show Now Playing Caption (I)',pi.showNowPlaying,"setPi('showNowPlaying',this.checked)") +
    sliderHtml('uis','Local UI Scale',pi.uiScale,0.75,1.5,0.05,2,"setPi('uiScale',+this.value,{uiScaleChanged:true})") +
    (caps.desktop?
      chkHtml('3D SBS Mode',g.useStereo,"setGlob('useStereo',this.checked)") +
      (g.useStereo?
        sliderHtml('sep','3D Separation',m.stereoEyeSep,0,2,0.02,2,"setModeField('stereoEyeSep',+this.value)") +
        sliderHtml('fov','SBS FOV Widen',m.stereoFOVBoost,0,80,1,0,"setModeField('stereoFOVBoost',+this.value)"):'') +
      chkHtml('Run on All Monitors (/s)',pi.multiMonitorAll,"setPi('multiMonitorAll',this.checked)")
    :'') + `</div>
    <div class="card"><div class="sec">Live Diagnostics</div>
      <div class="note">Render: <b>${rt.renderW||0}x${rt.renderH||0}</b> · Auto-Quality L${rt.autoQualityLevel||0} · Textures: <b>${rt.texturesResident||0} (${rt.textureMB||0} MB)</b></div>
      <div class="note">Source: <b>${esc(rt.source||'-')}</b>${rt.offline?' [OFFLINE CACHE]':''}</div>
      ${rt.throttled?`<div class="note">Throttle: <b>${esc(rt.throttled)}</b></div>`:''}
      ${rt.modeStatus?`<div class="note">${esc(rt.modeStatus)}</div>`:''}
      ${rt.lastError?`<div class="err">${esc(rt.lastError)}</div>`:''}
    </div>
    <div class="card"><div class="sec">Kiosk / App Control</div>
      <div class="row">
        <button class="primary" onclick="act('save')">Save Settings to Disk</button>
        <button class="danger" onclick="if(confirm('Stop Image Tunnel?'))act('quit')">${caps.desktop?'Quit App':'Stop Kiosk'}</button>
      </div>
    </div>`;
}

function render(force=false){
  if(!S||!S.config)return;
  renderHeader();
  renderTabs();
  if(!force&&isEditing())return;
  const cfg=S.config, pi=cfg.globals.pi, fx=cfg.globals.fx, m=cfg.modes[S.activeMode]||{};
  const caps=S.caps||{}, rt=S.runtime||{};
  let html='';
  if(tab==='mode')html=renderModeTab(cfg,pi,m,caps);
  else if(tab==='sources')html=renderSourcesTab(cfg,pi,caps,rt);
  else if(tab==='fx')html=renderFxTab(pi,fx,m,caps);
  else if(tab==='quality')html=renderQualityTab(pi,m,caps);
  else html=renderSystemTab(cfg,pi,m,caps,rt);
  document.getElementById('app').innerHTML=html;
}

async function poll(force=false){
  try{
    const r=await fetch('/api/state');
    S=await r.json();
    render(force);
  }catch(e){
    document.getElementById('pills').innerHTML='<span class="pill warn">Disconnected</span>';
  }
}
poll(true);setInterval(()=>poll(false),1500);
</script></body></html>)HTML";

void sendResponse(intptr_t sock, int code, const char* status, const char* contentType, const std::string& body) {
    char hdr[384];
    const int n = std::snprintf(
        hdr, sizeof(hdr),
        "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nConnection: close\r\n"
        "Access-Control-Allow-Origin: *\r\nAccess-Control-Allow-Methods: GET, POST, OPTIONS\r\n"
        "Access-Control-Allow-Headers: Content-Type\r\n\r\n",
        code, status, contentType, body.size());
    if (n > 0) {
        send(toNativeSock(sock), hdr, n, 0);
        if (!body.empty()) send(toNativeSock(sock), body.data(), static_cast<int>(body.size()), 0);
    }
}

std::string toLowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool parseHeaders(const std::string& headerBlock, size_t& contentLength, bool& expectContinue) {
    contentLength = 0;
    expectContinue = false;
    size_t pos = headerBlock.find("\r\n");
    if (pos == std::string::npos) return true;
    pos += 2;
    while (pos < headerBlock.size()) {
        size_t end = headerBlock.find("\r\n", pos);
        if (end == std::string::npos) end = headerBlock.size();
        const std::string line = headerBlock.substr(pos, end - pos);
        const size_t colon = line.find(':');
        if (colon != std::string::npos) {
            const std::string name = toLowerAscii(line.substr(0, colon));
            size_t v0 = colon + 1;
            while (v0 < line.size() && (line[v0] == ' ' || line[v0] == '\t')) ++v0;
            const std::string val = line.substr(v0);
            if (name == "content-length") {
                char* endp = nullptr;
                const long long parsed = std::strtoll(val.c_str(), &endp, 10);
                if (endp == val.c_str() || parsed < 0) return false;
                contentLength = static_cast<size_t>(parsed);
            } else if (name == "expect") {
                if (toLowerAscii(val).find("100-continue") != std::string::npos) expectContinue = true;
            }
        }
        pos = end + 2;
    }
    return true;
}

}  // namespace

WebRemote::~WebRemote() { stop(); }

void WebRemote::configure(bool enabled, int port) {
    if (!enabled) {
        stop();
        return;
    }
    if (running_.load() && port_ == port) return;
    stop();
#if defined(_WIN32)
    static const bool wsa = [] {
        WSADATA wd;
        return WSAStartup(MAKEWORD(2, 2), &wd) == 0;
    }();
    (void)wsa;
#endif
    const intptr_t s = static_cast<intptr_t>(socket(AF_INET, SOCK_STREAM, 0));
    if (!sockValid(s)) return;
    int yes = 1;
    setsockopt(toNativeSock(s), SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&yes), sizeof(yes));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(static_cast<uint16_t>(port));
    if (bind(toNativeSock(s), reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 ||
        listen(toNativeSock(s), 8) != 0) {
        std::fprintf(stderr, "[remote] could not listen on port %d\n", port);
        closeSock(s);
        return;
    }
    listenSock_ = s;
    port_ = port;
    stopFlag_.store(false);
    running_.store(true);
    std::printf("[remote] web remote listening on http://0.0.0.0:%d/\n", port_);
    thread_ = std::thread(&WebRemote::serverLoop, this);
}

void WebRemote::stop() {
    if (!running_.load() && !thread_.joinable()) return;
    stopFlag_.store(true);
    if (thread_.joinable()) thread_.join();
    if (sockValid(listenSock_)) {
        closeSock(listenSock_);
        listenSock_ = -1;
    }
    running_.store(false);
    port_ = 0;
}

void WebRemote::publishState(const RemoteSnapshot& s) {
    std::lock_guard<std::mutex> lk(stateMu_);
    state_ = s;
}

std::vector<RemoteCommand> WebRemote::pollCommands() {
    std::lock_guard<std::mutex> lk(cmdMu_);
    std::vector<RemoteCommand> out(cmds_.begin(), cmds_.end());
    cmds_.clear();
    return out;
}

void WebRemote::serverLoop() {
    while (!stopFlag_.load()) {
        fd_set fds;
        FD_ZERO(&fds);
        const NativeSock listenFd = toNativeSock(listenSock_);
        FD_SET(listenFd, &fds);
        timeval tv{0, 50000};
#if defined(_WIN32)
        const int nfds = 0;
#else
        const int nfds = listenFd + 1;
#endif
        const int r = select(nfds, &fds, nullptr, nullptr, &tv);
        if (r <= 0) continue;
        sockaddr_in peer{};
        SockLen len = sizeof(peer);
        const intptr_t client =
            static_cast<intptr_t>(accept(listenFd, reinterpret_cast<sockaddr*>(&peer), &len));
        if (!sockValid(client)) continue;
        handleClient(client);
        closeSock(client);
    }
}

void WebRemote::handleClient(intptr_t sock) {
    constexpr size_t kMaxHeaderBytes = 8192;
    constexpr size_t kMaxBodyBytes = 65536;
    const NativeSock fd = toNativeSock(sock);
#if defined(_WIN32)
    const DWORD timeoutMs = 2000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeoutMs), sizeof(timeoutMs));
#else
    const timeval timeout{2, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
#endif

    std::string req;
    char buf[4096];
    size_t bodyPos = std::string::npos;
    while (bodyPos == std::string::npos && req.size() < kMaxHeaderBytes) {
        const int n = recv(fd, buf, sizeof(buf), 0);
        if (n <= 0) break;
        req.append(buf, static_cast<size_t>(n));
        bodyPos = req.find("\r\n\r\n");
    }
    if (req.empty() || bodyPos == std::string::npos) return;

    const size_t sp1 = req.find(' ');
    const size_t sp2 = sp1 == std::string::npos ? std::string::npos : req.find(' ', sp1 + 1);
    if (sp1 == std::string::npos || sp2 == std::string::npos || sp2 > bodyPos) return;
    const std::string method = req.substr(0, sp1);
    const std::string path = req.substr(sp1 + 1, sp2 - sp1 - 1);

    size_t contentLength = 0;
    bool expectContinue = false;
    if (!parseHeaders(req.substr(0, bodyPos), contentLength, expectContinue)) {
        sendResponse(sock, 400, "Bad Request", "application/json", "{\"ok\":false}");
        return;
    }
    if (contentLength > kMaxBodyBytes) {
        sendResponse(sock, 413, "Payload Too Large", "application/json", "{\"ok\":false}");
        return;
    }

    const size_t bodyStart = bodyPos + 4;
    if (expectContinue && req.size() - bodyStart < contentLength) {
        static constexpr char kContinue[] = "HTTP/1.1 100 Continue\r\n\r\n";
        send(fd, kContinue, static_cast<int>(sizeof(kContinue) - 1), 0);
    }
    while (req.size() - bodyStart < contentLength) {
        const size_t remaining = contentLength - (req.size() - bodyStart);
        const int want = static_cast<int>(std::min(sizeof(buf), remaining));
        const int n = recv(fd, buf, want, 0);
        if (n <= 0) break;
        req.append(buf, static_cast<size_t>(n));
    }
    const std::string body =
        contentLength > 0 ? req.substr(bodyStart, std::min(contentLength, req.size() - bodyStart))
                          : req.substr(bodyStart);

    if (method == "OPTIONS") {
        sendResponse(sock, 204, "No Content", "text/plain", "");
        return;
    }

    if (method == "GET" && (path == "/" || path == "/index.html")) {
        sendResponse(sock, 200, "OK", "text/html; charset=utf-8", kRemoteHtml);
        return;
    }
    if (method == "GET" && path == "/api/state") {
        RemoteSnapshot s;
        {
            std::lock_guard<std::mutex> lk(stateMu_);
            s = state_;
        }
        nlohmann::json j = {
            {"activeMode", s.activeMode},           {"randomMode", s.randomMode},
            {"paused", s.paused},                   {"fps", s.fps},
            {"gpuMs", s.gpuMs},                     {"tempC", s.tempC},
            {"nowPlaying", s.nowPlaying},           {"qualityPreset", s.qualityPreset},
            {"moodPreset", s.moodPreset},           {"chaos", s.chaos},
            {"speed", s.speed},                     {"fxEnabled", s.fxEnabled},
            {"adaptivePalette", s.adaptivePalette}, {"volumetricLights", s.volumetricLights},
            {"tunnelCurve", s.tunnelCurve},         {"hdrPipeline", s.hdrPipeline},
            {"opacity", s.opacity},
        };
        if (s.config.is_object()) j["config"] = s.config;
        if (s.caps.is_object()) j["caps"] = s.caps;
        if (s.runtime.is_object()) j["runtime"] = s.runtime;
        sendResponse(sock, 200, "OK", "application/json", j.dump());
        return;
    }
    if (method == "POST" && path == "/api/action") {
        try {
            const auto j = nlohmann::json::parse(body);
            RemoteCommand cmd;
            cmd.type = j.value("type", "");
            cmd.value = j.value("value", "");
            if (!cmd.type.empty()) {
                std::lock_guard<std::mutex> lk(cmdMu_);
                if (cmds_.size() < 32) cmds_.push_back(std::move(cmd));
            }
            sendResponse(sock, 200, "OK", "application/json", "{\"ok\":true}");
        } catch (...) {
            sendResponse(sock, 400, "Bad Request", "application/json", "{\"ok\":false}");
        }
        return;
    }
    if (method == "POST" && path == "/api/config") {
        try {
            const auto j = nlohmann::json::parse(body);
            RemoteCommand cmd;
            cmd.type = "config_patch";
            cmd.patch = j;
            {
                std::lock_guard<std::mutex> lk(cmdMu_);
                if (cmds_.size() < 32) cmds_.push_back(std::move(cmd));
            }
            sendResponse(sock, 200, "OK", "application/json", "{\"ok\":true}");
        } catch (...) {
            sendResponse(sock, 400, "Bad Request", "application/json", "{\"ok\":false}");
        }
        return;
    }
    sendResponse(sock, 404, "Not Found", "text/plain", "not found");
}

}  // namespace it
