'use strict';
const $ = id => document.getElementById(id);
// The browser handles the HttpOnly cookie. Probe it on load before asking for a PIN.
let connection = {renewAt:0};
const pairingHint = $('hint').textContent;
let pinDeadline = 0;
let pending = 0, version = 0;
// Library, playback and yt-dlp state. Details load only when a revision changes.
let library = {revision:-1,tracks:[],playlists:[]}, tracksById = new Map();
let music = null, musicAt = 0, audioAvailable = false;
let yt = {revision:-1}, editingSource = false, codeDeadline = 0;
let openPlaylist = null, lastPlaylist = null, picking = null, editingTrack = null;
let outputJob = null, outputTimer = 0;
const ranges = [
  ['heat', 'Intensity', 50, 140], ['brightness', 'Brightness', 30, 125],
  ['speed', 'Speed', 50, 150], ['sparks', 'Sparks', 0, 200],
  ['crackle', 'Crackle intensity', 0, 100], ['volume', 'Volume', 0, 100],
  ['musicVolume', 'Music volume', 0, 100]
];

function paired(ready) {
  $('pair').hidden = ready;
  $('controls').hidden = $('online').hidden = !ready;
  if (!ready) {
    ++version;
    connection = null;
    $('show').hidden = $('hint').hidden = false;
    $('pairError').textContent = '';
    pinDeadline = 0;
    $('editor').close();
    $('confirm').close();
    updateList([]);
    editSchedule(false);
    screenState = null;
    $('screenPanel').hidden = true;
    $('startupPanel').hidden = true;
    for (const id of ['libraryDialog','trackEditor','playlistPicker','outputDialog']) $(id).close();
    library = {revision:-1,tracks:[],playlists:[]};
    tracksById = new Map();
    music = null;
    yt = {revision:-1};
    editingSource = false;
    openPlaylist = null;
    resetSource();
    for (const id of ['track','source','jobs','trackList','playlistList','entryList','tools']) $(id).replaceChildren();
    $('track').dataset.key = $('source').dataset.key = '';
    $('uploadStatus').textContent = $('ytdlpMessage').textContent = $('videoUrl').value = '';
    $('buttonSetup').open = false;
    $('buttonUrl').value = '';
    updates.clear();
    $('login').hidden = true;
    $('show').className = 'primary';
    $('show').textContent = 'Show PIN';
    $('pairTitle').textContent = 'Connect to your fire';
    $('hint').textContent = pairingHint;
    $('compose').reset();
    updateSchedule();
    $('count').textContent = '0 / 40';
    $('pin').value = '';
  }
}

// `errors` maps status codes to messages for this request. They take
// precedence over the shared messages below.
async function request(path, data, errors={}) {
  const headers = {'X-Fireplace':'1'};
  const current = connection;
  const renew = path==='messages' && current && Date.now()>=current.renewAt;
  if (renew) headers['X-Fireplace-Renew'] = '1';
  const options = {headers,credentials:'same-origin',signal:AbortSignal.timeout(6000)};
  if (path==='upload') {
    headers['Content-Type'] = 'audio/mpeg';
    headers['X-Filename'] = encodeURIComponent(data.name);
    Object.assign(options,{method:'POST',body:data,signal:AbortSignal.timeout(300000)});
  } else if (data) Object.assign(options,{method:'POST',body:new URLSearchParams(data)});
  let response;
  try { response = await fetch('/api/'+path,options); }
  catch { throw Error('Can’t reach the fire. Check your connection and try again.'); }
  if (errors[response.status] && response.status!==401) throw Error(errors[response.status]);
  const media = /^(library|playlist|ytdlp|music)/.test(path);
  if (path==='upload') {
    if (response.status===409) throw Error('Already in your library.');
    if (response.status===415) throw Error('Can’t decode this MP3.');
    if (response.status===400) throw Error('Check the filename and try again.');
    if (response.status===500) throw Error('Can’t save this file on the fireplace.');
  }
  if (path==='login' && response.status===500) throw Error('Can’t save the pairing on the fireplace. Check storage permissions.');
  if (path==='logout' && response.status===500) throw Error('Couldn’t sign out. Check storage permissions on the fireplace.');
  if (path==='screen' && response.status===500) throw Error('Can’t save the schedule on the Pi.');
  if (path==='settings' && data.name==='autostart' && response.status===500)
    throw Error('Can’t save startup settings. Check the Pi user’s autostart folder and permissions.');
  if (path==='settings' && response.status===409) throw Error('Add wood to light the fire.');
  if (response.status === 404 && !media) throw Error('That message has expired or was removed.');
  if (response.status === 409 && !media) throw Error('All 32 message slots are in use. Remove a message first.');
  if (response.status === 429 && !media) throw Error('Too many attempts. Wait 30 seconds, then show a new PIN.');
  if (response.status === 410) {
    pinDeadline = Date.now();
    throw Error('This PIN has expired or been used. Show a new PIN.');
  }
  if (response.status === 401) {
    if (path === 'login') throw Error('Incorrect PIN. Check the fireplace and try again.');
    if (current===connection) paired(false);
    if (path==='messages' || path==='logout') return null;
    throw Error('Please pair this device again.');
  }
  if (!response.ok) throw Error('Couldn’t apply that change. Check the values and try again.');
  if (renew) current.renewAt = Date.now()+86400000;
  if (path.startsWith('ytdlp/log')) return response.text();
  return response.status === 204 || response.status === 202 ? null : response.json();
}

function report(error) {
  $(connection ? 'error' : 'pairError').textContent = error.message;
  if (connection) setTimeout(()=>{if ($('error').textContent===error.message) $('error').textContent=''},5000);
}

function duration(seconds) {
  const h = Math.floor(seconds/3600);
  const m = Math.floor(seconds/60)%60;
  const s = Math.round(seconds%60*10)/10;
  return [h && h+'h', m && m+'m', s && s+'s'].filter(Boolean).join(' ') || '0s';
}

function frequency() {
  return $('compose').elements.visibility.value === 'always' ? 100 : Number($('frequency').value);
}

function queueHint() {
  const effect = $('compose').elements.effect.value;
  $('queueHint').hidden = !Array.from(rows.values()).some(({message:m})=>
    m.id!==editing && m.status!=='paused' && m.effect===effect);
}

function updateSchedule() {
  queueHint();
  const percent = frequency();
  paint($('frequency'));
  $('intervals').hidden = percent === 100;
  $('frequencyValue').value = percent+'%';
  $('frequency').setAttribute('aria-valuetext',percent+'%');
  const total = Number($('minutes').value)*60;
  if (!$('minutes').validity.valid) {
    $('scheduleHint').textContent = 'Choose 1 to 240 whole minutes.';
    return;
  }
  const visible = total*percent/100;
  const flames = $('compose').elements.effect.value === 'flames';
  const needed = flames ? Array.from($('text').value.trim()).length : 3;
  let hint = 'Visible for '+duration(visible)+' total over '+duration(total)+'.';
  if (visible < needed) {
    const suggested = Math.ceil(needed*100/(percent*60));
    hint += ' Try '+suggested+' min or a higher frequency for easier reading.';
  }
  $('scheduleHint').textContent = hint;
}
$('compose').addEventListener('input',updateSchedule);

function updateTimers() {
  if (pinDeadline && !connection) {
    const seconds = Math.ceil((pinDeadline - Date.now()) / 1000);
    $('hint').textContent = seconds > 0
      ? 'Look at the fireplace. The PIN expires in ' + seconds + 's.'
      : 'The PIN has expired. Show a new one to connect.';
    $('connect').disabled = seconds <= 0;
  }
  for (const {message:m,node,received} of rows.values()) {
    const running = m.status==='showing' || m.status==='resting';
    const elapsed = fireOn && running ? (performance.now()-received)/1000 : 0;
    const left = Math.max(0,Math.ceil(m.remaining-elapsed));
    const label = node.querySelector('.left');
    const value = duration(left)+' left';
    if (label.textContent!==value) label.textContent = value;
    node.querySelector('progress').value = 100*left/m.seconds;
  }
  updateElapsed();
  updateCode();
}

$('show').onclick = async () => {
  $('pairError').textContent = '';
  $('show').disabled = true;
  try {
    const {seconds} = await request('pin',{});
    $('pairTitle').textContent = 'Enter the PIN';
    pinDeadline = Date.now() + seconds*1000;
    $('login').hidden = false;
    $('show').className = 'secondary';
    $('show').textContent = 'Show PIN again';
    $('pin').value = '';
    $('pin').focus();
    updateTimers();
  } catch (e) { report(e); }
  finally { $('show').disabled = false; }
};
$('login').onsubmit = async event => {
  event.preventDefault();
  $('pairError').textContent = '';
  try {
    await request('login',{pin:$('pin').value,remember:1});
    $('pin').value = '';
    connection = {renewAt:Date.now()+86400000};
    pinDeadline = 0;
    await refresh();
    if (!connection) report(Error('Allow cookies for this address to stay connected.'));
  } catch (e) { report(e); $('pin').select(); }
};
$('logout').onclick = async () => {
  $('logout').disabled = true;
  try {
    await request('logout',{});
    paired(false);
  } catch (e) { report(e); }
  finally { $('logout').disabled = false; }
};

let refreshing = false;
async function refresh() {
  if (!connection || pending || refreshing) return;
  refreshing = true;
  const previous = version;
  try {
    const state = await request('messages');
    if (previous !== version || !connection) return;
    paired(true);
    $('online').classList.remove('off');
    $('online').querySelector("span").textContent = 'Connected';
    updateBurn(state);
    updateScreen(state.screen);
    $('startupPanel').hidden = state.autostart===undefined;
    $('autostart').disabled = state.autostart===null;
    $('autostart').setAttribute('aria-checked',state.autostart===1);
    $('startupError').textContent = state.autostart===null ?
      'Check the Pi’s autostart folder. Fireplace can’t manage its startup entry.' : '';
    updateMusic(state.music,state.audioAvailable);
    state.musicVolume = state.music?.volume ?? 0;
    if (state.music && state.music.libraryRevision!==library.revision) loadLibrary();
    $('ytdlp').hidden = !state.ytdlp;
    if (state.ytdlp && state.ytdlp.revision!==yt.revision) loadYtdlp();
    for (const [key] of ranges) {
      $(key).value = state[key];
      paint($(key));
      $(key+'Value').value = state[key] + '%';
    }
    $('pause').classList.toggle('paused',!!state.paused);
    $('pause').querySelector('b').textContent = state.paused ? 'Resume' : 'Pause';
    $('fullscreen').setAttribute('aria-checked',!!state.fullscreen);
    $('crackle').disabled = $('volume').disabled = !state.audioAvailable;
    soundStatus(state);
    const resets = state.crackleRecoveries;
    const recovery = $('soundRecovery');
    recovery.hidden = !resets;
    const notice = resets ? 'Crackle restarted automatically ' +
      (resets===1 ? 'once' : resets+' times') + ' since startup.' : '';
    if (recovery.textContent!==notice) recovery.textContent = notice;
    updateList(state.messages);
  } catch (e) {
    $('online').classList.add('off');
    $('online').querySelector('span').textContent = 'Offline';
    if ($('controls').hidden && connection) $('pairError').textContent = e.message;
    else report(e);
  } finally { refreshing = false; }
}

// Serialize slider writes. Keep the latest value during a fast drag.
const updates = new Map();
let writing = false;
async function setValue(name,value) {
  ++version;
  updates.set(name,value);
  if (writing) return;
  writing = true;
  ++pending;
  try {
    while (updates.size && connection) {
      const [name,value] = updates.entries().next().value;
      updates.delete(name);
      await request('settings',{name,value});
    }
  } catch (e) { report(e); updates.clear(); }
  finally { --pending; writing = false; refresh(); }
}

const icons = {
  crackle:'M3 12h1m3-4v8m5-13v18m5-15v12m4-8v4',
  volume:'M3 9h4l5-4v14l-5-4H3ZM16 9a5 5 0 0 1 0 6m3-9a9 9 0 0 1 0 12',
  heat:'M12 2c0 5-7 8-7 13a7 7 0 1 0 14 0c0-3-1-6-4-8 1 3-1 4-1 4s1-5-2-9Z',
  brightness:'M16 12a4 4 0 1 0-8 0 4 4 0 0 0 8 0M12 2v2m0 16v2M2 12h2m16 0h2M5 5l1 1m12 12 1 1M5 19l1-1M18 6l1-1',
  speed:'M3 18a10 10 0 1 1 18 0H3Zm9-5 5-5M13 14a1.5 1.5 0 1 1-3 0 1.5 1.5 0 1 1 3 0',
  sparks:'m10 4 2 6 6 2-6 2-2 6-2-6-6-2 6-2Zm9-2v5m-2.5-2.5h5M19 18v3m-1.5-1.5h3',
  smoke:'M3 9h12c6 0 6-6 2-6-2 0-3 1-3 2M5 13h14M3 17h9c5 0 4 6 0 4',
  pause:'M8 5v14M16 5v14', resume:'M6 4v16l13-8Z',
  add:'M12 5v14M5 12h14', download:'M12 3v12m-5-5 5 5 5-5M4 20h16',
  up:'m6 15 6-6 6 6', down:'m6 9 6 6 6-6', cancel:'m6 6 12 12M6 18 18 6',
  retry:'M4 12a8 8 0 1 0 3-6.2M4 4v4h4', output:'M3 5h18v14H3ZM7 10l3 2-3 2m5 0h4',
  edit:'m4 16-1 5 5-1L21 7l-4-4ZM14 6l4 4',
  remove:'M3 6h18m-15 0 1 15h10l1-15M9 6V3h6v3m-5 4v7m4-7v7'
};
function icon(key) {
  return '<svg class="icon" viewBox="0 0 24 24" aria-hidden="true"><path d="'+icons[key]+'"/></svg>';
}
function paint(slider) {
  slider.style.setProperty('--fill',100*(slider.value-slider.min)/(slider.max-slider.min)+'%');
}
function soundStatus(state) {
  const muted = !$('volume').valueAsNumber || !$('crackle').valueAsNumber;
  const seconds = Math.floor(state?.crackleQuietMs/1000);
  $('soundStatus').textContent = $('volume').disabled ? 'Audio unavailable' :
    !fireOn ? 'Fire off' : muted ? 'Muted' : $('pause').classList.contains('paused') ? 'Paused' :
    !state ? '' : seconds>=2 ? 'Quiet for '+seconds+'s' : 'Active';
}
for (const [key,title,min,max] of ranges) {
  const div = document.createElement('div');
  div.className = 'slider';
  div.innerHTML = '<div class="row"><label for="'+key+'">'+title+'</label>'+
    '<output for="'+key+'" id="'+key+'Value"></output></div>'+
    '<input type="range" id="'+key+'" min="'+min+'" max="'+max+'" step="1">';
  div.querySelector('label').insertAdjacentHTML('afterbegin',icon(key==='musicVolume'?'volume':key));
  const sound = key==='crackle' || key==='volume';
  $(key==='musicVolume'?'player':sound?'sound':'picture').append(div);
  $(key).oninput = e => {
    paint(e.target);
    $(key+'Value').value = e.target.value + '%';
    if (sound) soundStatus();
    setValue(key,e.target.value);
  };
}
$('pause').onclick = () => setValue('paused',$('pause').classList.contains('paused')?0:1);
$('fullscreen').onclick = () => {
  const enabled = $('fullscreen').getAttribute('aria-checked')!=='true';
  $('fullscreen').setAttribute('aria-checked',enabled);
  setValue('fullscreen',Number(enabled));
};

$('text').oninput = () => {
  const chars = Array.from($('text').value.replace(/[\r\n\t]/g,' ')).slice(0,40);
  $('text').value = chars.join('');
  $('count').textContent = chars.length + ' / 40';
  $('text').setCustomValidity(chars.join('').trim() ? '' : 'Enter a message.');
};

let screenState = null;
function updateScreen(screen) {
  screenState = screen;
  $('screenPanel').hidden = !screen;
  if (!screen) return;
  $('screenOn').setAttribute('aria-pressed',screen.power===1);
  $('screenOff').setAttribute('aria-pressed',screen.power===0);
  $('screenOn').disabled = $('screenOff').disabled = !!screen.pending;
  $('screenStatus').textContent = screen.pending ? 'Switching screen…' :
    screen.power===null ? 'Can’t read screen power. Check display support on the Pi.' :
    screen.failed ? 'The display didn’t confirm the change. Try again.' : '';
  $('screenPlan').textContent = screen.enabled ? screen.on+' – '+screen.off : 'Off';
  $('piTime').textContent = 'Pi local time · '+screen.now;
}
function editSchedule(open) {
  $('editScreen').setAttribute('aria-expanded',open);
  $('screenForm').hidden = !open;
  if (open) {
    $('screenEnabled').checked = !!screenState.enabled;
    $('wakeTime').value = screenState.on;
    $('sleepTime').value = screenState.off;
    $('sleepTime').setCustomValidity('');
  }
}
async function screenCommand(data) {
  ++pending;
  ++version;
  $('screenOn').disabled = $('screenOff').disabled = $('saveScreen').disabled = true;
  try {
    await request('screen',data);
    if (data.action==='schedule') editSchedule(false);
  } catch (e) { report(e); }
  finally {
    --pending;
    $('screenOn').disabled = $('screenOff').disabled = $('saveScreen').disabled = false;
    refresh();
  }
}
$('screenOn').onclick = () => screenCommand({action:'power',value:1});
$('screenOff').onclick = () => screenCommand({action:'power',value:0});
$('autostart').onclick = () => setValue('autostart',$('autostart').getAttribute('aria-checked')==='true'?0:1);
$('editScreen').onclick = () => editSchedule($('screenForm').hidden);
$('cancelScreen').onclick = () => editSchedule(false);
$('screenForm').oninput = () => $('sleepTime').setCustomValidity('');
$('screenForm').onsubmit = event => {
  event.preventDefault();
  const on = $('wakeTime').value, off = $('sleepTime').value;
  if (on===off) {
    $('sleepTime').setCustomValidity('Choose different on and off times.');
    $('sleepTime').reportValidity();
    return;
  }
  screenCommand({action:'schedule',enabled:Number($('screenEnabled').checked),on,off});
};

let fireOn = true;
function updateBurn(state) {
  fireOn = !!state.power;
  $('fire').classList.toggle('off',!fireOn);
  $('power').setAttribute('aria-checked',fireOn);
  $('power').querySelector('span').textContent = fireOn ? 'Fire on' : 'Fire off';
  $('power').disabled = !state.fuel;
  $('pause').disabled = !fireOn;
  $('mode').value = state.manual;
  $('wood').hidden = false;
  $('burnTime').hidden = !state.manual;
  $('burnMinutes').value = state.burnMinutes;
  $('logCount').textContent = state.logs ? state.logs+' of '+state.logLimit+' logs' : 'Out of wood';
  $('addWood').textContent = state.logs>=state.logLimit ? '+ Sawdust' : '+ Add log';
  $('fuel').hidden = $('woodStatus').hidden = !state.manual || !state.fuel;
  $('fuel').value = state.fuel;
  $('woodStatus').textContent = Math.ceil(state.fuel)+'% · '+duration(state.woodRemaining)+' left';
}
$('power').onclick = () => setValue('power',Number(!fireOn));
$('mode').onchange = () => setValue('manual',$('mode').value);
$('burnMinutes').onchange = () => setValue('burnMinutes',$('burnMinutes').value);
$('addWood').onclick = async () => {
  $('addWood').disabled = true;
  ++version;
  ++pending;
  try { await request('add-log',{}); }
  catch (e) { report(e); }
  finally { --pending; $('addWood').disabled = false; refresh(); }
};

let buttonRequest=0;
async function buttonUrl(action) {
  const id=++buttonRequest;
  const field=$('buttonUrl');
  field.value='';
  field.hidden=$('copyButton').disabled=$('renewButton').disabled=true;
  $('buttonInfo').textContent='';
  if (!$('buttonSetup').open) return;
  try {
    const data=await request('button',{action});
    if (id!==buttonRequest || !connection) return;
    field.value=data.url;
    field.hidden=$('copyButton').disabled=false;
    if (action==='rotate') $('buttonInfo').textContent='Old URL disabled. Update your button.';
  } catch (e) {
    if (id===buttonRequest) $('buttonInfo').textContent='Could not load the URL. Check storage permissions and reconnect.';
  } finally { if (id===buttonRequest) $('renewButton').disabled=false; }
}
$('buttonSetup').ontoggle = () => buttonUrl('show');
$('renewButton').onclick = () => {
  if (window.confirm('Disable the current URL? Any button using it will need the new URL.')) buttonUrl('rotate');
};
$('copyButton').onclick = async () => {
  const field=$('buttonUrl');
  field.focus();
  field.select();
  let copied=false;
  try {
    await navigator.clipboard.writeText(field.value);
    copied=true;
  } catch {
    // Plain HTTP may lack the Clipboard API, and some browsers deny access.
    try { copied=document.execCommand('copy'); } catch {}
  }
  $('buttonInfo').textContent=copied ? 'URL copied.' : 'Select and copy the URL above.';
};

function clock(seconds) {
  if (!(seconds>=0)) return '';
  seconds = Math.floor(seconds);
  const h = Math.floor(seconds/3600), m = Math.floor(seconds/60)%60, s = String(seconds%60).padStart(2,'0');
  return h ? h+':'+String(m).padStart(2,'0')+':'+s : m+':'+s;
}
function size(bytes) {
  if (!(bytes>=0)) return '';
  const units = ['B','KB','MB','GB','TB'];
  let i = 0;
  while (bytes>=1000 && i<units.length-1) { bytes /= 1000; i++; }
  return (i ? bytes.toFixed(bytes<10 ? 1 : 0) : bytes)+' '+units[i];
}

function updateMusic(m,available) {
  $('music').hidden = !m;
  if (!m) return;
  music = m;
  musicAt = performance.now();
  audioAvailable = available;
  // Older servers report only filenames.
  const count = m.count ?? m.tracks.length;
  const any = count>0 || library.tracks.length>0;
  $('player').hidden = !any;
  $('noMusic').hidden = any;
  $('nowTitle').textContent = m.title || (count ? 'Choose a track' : 'This playlist is empty');
  $('nowArtist').textContent = m.artist || '';
  $('musicStatus').textContent = !available ? 'Audio unavailable' : m.failed ? 'Can’t play this file' :
    m.playing ? 'Playing' : m.paused ? 'Paused' : 'Stopped';
  $('play').disabled = !available || !count;
  $('musicVolume').disabled = !available;
  const action = m.playing ? 'Pause' : m.paused ? 'Resume' : 'Play';
  $('play').setAttribute('aria-label',action);
  $('play').title = action;
  $('play').dataset.action = m.playing ? 'pause' : 'play';
  $('play').innerHTML = icon(m.playing?'pause':'resume');
  $('previous').disabled = $('next').disabled = count<2;
  $('stop').disabled = !m.playing && !m.paused;
  $('shuffle').setAttribute('aria-pressed',!!m.shuffle);
  $('repeat').value = m.repeat;
  updateSources();
  updateElapsed();
}
function updateElapsed() {
  if (!music) return;
  let elapsed = music.elapsed || 0;
  if (music.playing) elapsed += (performance.now()-musicAt)/1000;
  const total = music.duration>0 ? music.duration : 0;
  if (total) elapsed = Math.min(elapsed,total);
  const text = clock(elapsed);
  if ($('elapsed').textContent!==text) $('elapsed').textContent = text;
  $('total').textContent = total ? clock(total) : '';
  $('trackProgress').value = total ? elapsed/total : 0;
}
function sourceTracks() {
  if (!music || music.source==='library') return sortedTracks('title');
  const playlist = library.playlists.find(p=>String(p.id)===music.source);
  return playlist ? playlist.tracks.map(id=>tracksById.get(id)).filter(Boolean) : [];
}
function updateSources() {
  const select = $('source');
  const options = [['library','Whole library'],...library.playlists.map(p=>[String(p.id),p.name])];
  const key = JSON.stringify(options);
  if (select.dataset.key!==key) {
    select.replaceChildren(...options.map(([value,text])=>new Option(text,value)));
    select.dataset.key = key;
  }
  if (music && document.activeElement!==select) select.value = music.source;
  const tracks = sourceTracks();
  const list = $('track');
  const names = JSON.stringify(tracks.map(t=>[t.id,t.title,t.artist]));
  if (list.dataset.key!==names) {
    list.replaceChildren(...tracks.map(t=>new Option(t.artist ? t.title+' — '+t.artist : t.title,t.id)));
    list.dataset.key = names;
  }
  if (music && music.current && document.activeElement!==list) list.value = music.current;
  list.hidden = !tracks.length;
}
async function musicCommand(action,value='') {
  ++pending;
  ++version;
  try {
    await request('music',{action,value},{400:'That track or playlist is no longer available.',
                                          503:'Audio isn’t available on the fireplace.'});
    return true;
  } catch (e) { report(e); return false; }
  finally { --pending; refresh(); }
}
$('play').onclick = () => musicCommand($('play').dataset.action);
for (const action of ['previous','next','stop']) {
  $(action).onclick = () => musicCommand(action);
}
$('repeat').onchange = () => musicCommand('repeat',$('repeat').value);
$('track').onchange = () => musicCommand('select',$('track').value);
$('source').onchange = () => musicCommand('source',$('source').value);
$('shuffle').onclick = () => musicCommand('shuffle',$('shuffle').getAttribute('aria-pressed')==='true' ? 0 : 1);
$('upload').onclick = () => $('files').click();
$('files').onchange = async () => {
  const files = Array.from($('files').files);
  $('files').value = '';
  if (!files.length) return;
  const session = connection;
  $('upload').disabled = true;
  const errors = [];
  let count = 0;
  try {
    for (const file of files) {
      if (!session || session!==connection) return;
      $('uploadStatus').textContent = 'Uploading '+file.name+'…';
      try {
        if (!/^[^.].*\.mp3$/i.test(file.name) || !file.size) throw Error('Choose an MP3 file.');
        if (file.size>64*1024*1024) throw Error('File exceeds 64 MB.');
        await request('upload',file);
        count++;
      } catch (e) {
        if (session!==connection) { report(e); return; }
        errors.push(file.name+' — '+e.message);
      }
    }
    if (session!==connection) return;
    $('uploadStatus').textContent = [count ? 'Added '+count+' track'+(count===1?'':'s')+'.' : '',...errors].join(' ');
    refresh();
  } finally { $('upload').disabled = false; }
};

function expand(open) {
  $('expand').setAttribute('aria-expanded',open);
  $('sliders').hidden = !open;
}
$('expand').onclick = () => expand($('sliders').hidden);
expand(!matchMedia('(max-width:790px)').matches);

const effects = {flames:'Flames',embers:'Embers',smoke:'Smoke'};
const statuses = {showing:'Showing',paused:'Paused',resting:'Resting',queued:'Queued'};
const rows = new Map();
let editing = null;
let changing = false;
function updateList(messages) {
  const live = new Set(messages.map(m=>m.id));
  for (const [id,entry] of rows) {
    if (live.has(id)) continue;
    entry.node.remove();
    rows.delete(id);
  }
  for (const m of messages) {
    let entry = rows.get(m.id);
    if (!entry) {
      const node = $('noteRow').content.firstElementChild.cloneNode(true);
      entry = {node};
      rows.set(m.id,entry);
      $('messages').append(node);
      node.querySelectorAll('button').forEach(button=>{
        const action = button.dataset.action;
        button.onclick = () => act(entry.message,action);
      });
    }
    const {node} = entry;
    entry.message = m;
    entry.received = performance.now();
    node.dataset.status = fireOn ? m.status : 'paused';
    const method = node.querySelector('.method');
    method.className = 'method '+m.effect;
    method.innerHTML = icon({flames:'heat',embers:'sparks',smoke:'smoke'}[m.effect])+effects[m.effect];
    node.querySelector('.mode').textContent = m.frequency===100 ? 'Always' : m.frequency+'%';
    node.querySelector('.state').textContent = !fireOn && m.status!=='paused' ? 'Fire off' : statuses[m.status];
    const heading = node.querySelector('h2');
    heading.classList.toggle('private',!m.text);
    heading.textContent = m.text || 'Private message #'+m.id;
    node.querySelector('progress').setAttribute('aria-label','Time remaining for message '+m.id);
    node.querySelectorAll('button').forEach(button=>{
      let action = button.dataset.action;
      button.hidden = action==='edit' && !m.text;
      if (action==='pause' && m.status==='paused') action='resume';
      const name = action[0].toUpperCase()+action.slice(1)+' message';
      button.title = name;
      button.setAttribute('aria-label',name+' '+m.id);
      if (button.dataset.icon!==action) {
        button.dataset.icon = action;
        button.innerHTML = icon(action);
      }
    });
  }
  if ($('editor').open) queueHint();
  $('empty').hidden = messages.length>0;
  $('number').textContent = messages.length;
  $('summary').hidden = !messages.length;
  const showing = messages.filter(m=>m.status==='showing').length;
  const queued = messages.filter(m=>m.status==='queued').length;
  $('summaryText').textContent = !fireOn ? 'Timers held while fire is off' : showing+' showing'+(queued?' · '+queued+' queued':'');
  updateTimers();
}

function editor(m) {
  editing = m ? m.id : null;
  $('formError').textContent = '';
  $('noteTitle').textContent = m ? 'Edit message' : 'New message';
  $('send').textContent = m ? 'Save changes' : 'Send to fire';
  $('editHint').hidden = !m;
  $('compose').reset();
  if (m) {
    $('text').value = m.text;
    $('minutes').value = Math.ceil(m.seconds/60);
    $('compose').elements.effect.value = m.effect;
    if (m.frequency<100) {
      $('compose').elements.visibility.value = 'sometimes';
      $('frequency').value = m.frequency;
    }
  }
  $('text').oninput();
  updateSchedule();
  $('editor').showModal();
  $('editor').scrollTop = 0;
  $('text').focus();
}
$('new').onclick = $('first').onclick = () => editor(null);
$('closeEditor').onclick = () => $('editor').close();
$('editor').onclose = () => {
  $('compose').reset();
  $('text').setCustomValidity('');
  editing=null;
};
async function change(path,data) {
  if (changing) return;
  ++pending;
  ++version;
  changing=true;
  $('error').textContent = $('formError').textContent = '';
  $('send').disabled = $('remove').disabled = true;
  try {
    await request(path,data);
    $('editor').close();
    $('confirm').close();
  } catch (e) {
    $('confirm').close();
    if ($('editor').open) $('formError').textContent = e.message;
    else report(e);
  } finally {
    --pending;
    changing=false;
    $('send').disabled = $('remove').disabled = false;
    refresh();
  }
}
function confirmRemoval(m) {
  $('confirmTitle').textContent = m ? 'Remove message?' : 'Clear all messages?';
  $('confirmBody').textContent = m ? (m.text || 'Private message #'+m.id)
    : 'This removes all messages, including paused and queued notes from other devices.';
  $('remove').textContent = m ? 'Remove' : 'Clear all';
  $('remove').onclick = () => m ? change('manage',{id:m.id,action:'remove'}) : change('clear',{});
  $('confirm').showModal();
}
function act(m,action) {
  if (action==='edit') return editor(m);
  if (action==='remove') return confirmRemoval(m);
  change('manage',{id:m.id,action:m.status==='paused'?'resume':'pause'});
}
$('cancel').onclick = () => $('confirm').close();
$('confirm').onclose = () => {
  $('confirmBody').textContent = '';
  $('remove').onclick = null;
};
$('clear').onclick = () => confirmRemoval(null);
$('compose').onsubmit = e => {
  e.preventDefault();
  const data = {text:$('text').value.trim(),effect:$('compose').elements.effect.value,
                minutes:$('minutes').value,frequency:frequency()};
  if (editing!==null) data.id = editing;
  change('message',data);
};
// Library: tracks, playlists, uploads and downloads to this device.
let loadingLibrary = false, libraryAgain = false;
async function loadLibrary() {
  if (loadingLibrary) { libraryAgain = true; return; }
  loadingLibrary = true;
  const session = connection;
  try {
    do {
      libraryAgain = false;
      const data = await request('library');
      if (session!==connection || !data) return;
      library = data;
      tracksById = new Map(data.tracks.map(t=>[t.id,t]));
      renderLibrary();
      if (music) updateMusic(music,audioAvailable);
    } while (libraryAgain);
  } catch (e) { if (session===connection) report(e); }
  finally { loadingLibrary = false; }
}
function sortedTracks(order) {
  const text = (t,key) => (t[key]||'').toLocaleLowerCase();
  const byTitle = (a,b) => text(a,'title').localeCompare(text(b,'title')) || a.file.localeCompare(b.file);
  const compare = {
    title:byTitle,
    artist:(a,b) => text(a,'artist').localeCompare(text(b,'artist')) || byTitle(a,b),
    added:(a,b) => b.added-a.added || b.id-a.id,
    duration:(a,b) => b.duration-a.duration || byTitle(a,b)
  }[order] || byTitle;
  return [...library.tracks].sort(compare);
}
function describeTrack(t) {
  return [t.artist,t.album,t.duration>=0 ? clock(t.duration) : '',t.source||t.url ? 'yt-dlp' : 'Upload']
    .filter(Boolean).join(' · ');
}
function iconButton(node,action,label,onclick) {
  node.title = label;
  node.setAttribute('aria-label',label);
  node.innerHTML = icon(action);
  if (onclick) node.onclick = onclick;
  return node;
}
function renderLibrary() {
  $('trackTotal').textContent = library.tracks.length;
  $('playlistTotal').textContent = library.playlists.length || '';
  $('usage').textContent = size(library.bytes)+' of music'+(library.free!=null ? ' · '+size(library.free)+' free' : '');
  if (!$('libraryDialog').open) return;
  renderTracks();
  renderPlaylists();
}
function renderTracks() {
  const query = $('search').value.trim().toLocaleLowerCase();
  const list = sortedTracks($('sort').value).filter(t=>!query ||
    [t.title,t.artist,t.album,t.file].some(value=>value.toLocaleLowerCase().includes(query)));
  $('trackList').replaceChildren(...list.map(t=>{
    const node = $('trackRow').content.firstElementChild.cloneNode(true);
    node.querySelector('strong').textContent = t.title;
    node.querySelector('.sub').textContent = describeTrack(t);
    node.classList.toggle('current',music?.current===t.id);
    const labels = {play:'Play',add:'Add to playlist',download:'Download MP3',edit:'Edit details',remove:'Delete'};
    for (const control of node.querySelectorAll('[data-action]')) {
      const action = control.dataset.action;
      iconButton(control,action==='play' ? 'resume' : action,labels[action]+': '+t.title,
                 action==='download' ? null : () => trackAction(t,action));
      control.title = labels[action];
      if (action==='download') control.href = '/api/download?id='+t.id;
    }
    return node;
  }));
  $('noTracks').hidden = list.length>0;
  $('noTracks').textContent = library.tracks.length ? 'No tracks match your search.' :
    'No tracks yet. Upload MP3s or download them with yt-dlp.';
}
function confirmAction(title,body,label,action) {
  $('confirmTitle').textContent = title;
  $('confirmBody').textContent = body;
  $('remove').textContent = label;
  $('remove').onclick = () => { $('confirm').close(); action(); };
  $('confirm').showModal();
}
// Returns the response, or undefined after showing the error in `target`.
async function libraryCommand(path,data,errors={},target='libraryError') {
  ++pending;
  ++version;
  $(target).textContent = '';
  try {
    const result = await request(path,data,errors);
    loadLibrary();
    return result;
  } catch (e) {
    if ($(target).closest('dialog')?.open) $(target).textContent = e.message;
    else report(e);
    return undefined;
  } finally { --pending; refresh(); }
}
function trackAction(t,action) {
  if (action==='play') return musicCommand('play',t.id);
  if (action==='add') return pickPlaylist(t);
  if (action==='edit') return editTrack(t);
  confirmAction('Delete track?','“'+t.title+'” will be deleted from the fireplace and removed from every playlist.',
    'Delete',() => libraryCommand('library',{action:'delete',id:t.id},{404:'This track was already deleted.',
                                    500:'Fireplace can’t delete the file. Check the music folder’s permissions.'}));
}
function editTrack(t) {
  editingTrack = t;
  $('trackTitle').value = t.title;
  $('trackArtist').value = t.artist;
  $('trackAlbum').value = t.album;
  $('trackFile').textContent = 'File: '+t.file;
  $('trackError').textContent = '';
  $('trackEditor').showModal();
  $('trackTitle').focus();
}
$('trackForm').onsubmit = async event => {
  event.preventDefault();
  $('saveTrack').disabled = true;
  const result = await libraryCommand('library',{action:'edit',id:editingTrack.id,title:$('trackTitle').value,
    artist:$('trackArtist').value,album:$('trackAlbum').value},
    {400:'Enter a title. Each field can have up to 200 characters.',404:'This track is no longer in the library.'},
    'trackError');
  $('saveTrack').disabled = false;
  if (result!==undefined) $('trackEditor').close();
};
$('cancelTrack').onclick = () => $('trackEditor').close();

function pickPlaylist(t) {
  picking = t;
  $('pickerTrack').textContent = t.title;
  const select = $('pickerList');
  select.replaceChildren(...library.playlists.map(p=>new Option(p.name+' ('+p.tracks.length+')',p.id)),
                         new Option('New playlist…','new'));
  select.value = library.playlists.some(p=>p.id===lastPlaylist) ? lastPlaylist :
    library.playlists.length ? library.playlists[0].id : 'new';
  $('pickerName').value = '';
  $('pickerName').hidden = select.value!=='new';
  $('pickerError').textContent = '';
  $('playlistPicker').showModal();
  if (select.value==='new') $('pickerName').focus();
}
$('pickerList').onchange = () => {
  $('pickerName').hidden = $('pickerList').value!=='new';
  if (!$('pickerName').hidden) $('pickerName').focus();
};
const playlistErrors = {400:'Enter a name with up to 60 characters.',404:'This playlist no longer exists.',
                        409:'You can have up to 100 playlists.'};
$('pickerForm').onsubmit = async event => {
  event.preventDefault();
  let id = $('pickerList').value;
  $('addToPlaylist').disabled = true;
  try {
    if (id==='new') {
      const created = await libraryCommand('playlist',{action:'create',name:$('pickerName').value},
                                           playlistErrors,'pickerError');
      if (!created) return;
      id = created.id;
    }
    const added = await libraryCommand('playlist',{action:'add',id,tracks:picking.id},
      {400:'This track is no longer in the library.',404:'This playlist no longer exists.',
       409:'A playlist can hold up to 1000 tracks.'},'pickerError');
    if (added===undefined) return;
    lastPlaylist = Number(id);
    $('playlistPicker').close();
  } finally { $('addToPlaylist').disabled = false; }
};
$('cancelPicker').onclick = () => $('playlistPicker').close();

function renderPlaylists() {
  const view = library.playlists.find(p=>p.id===openPlaylist);
  if (!view) openPlaylist = null;
  $('playlistIndex').hidden = !!view;
  $('playlistView').hidden = !view;
  if (!view) {
    $('playlistList').replaceChildren(...library.playlists.map(p=>{
      const item = document.createElement('li');
      const button = document.createElement('button');
      button.className = 'info open';
      const name = document.createElement('strong');
      name.textContent = p.name;
      name.dir = 'auto';
      const count = document.createElement('span');
      count.className = 'muted sub';
      count.textContent = p.tracks.length+' track'+(p.tracks.length===1 ? '' : 's');
      button.append(name,count);
      button.onclick = () => { openPlaylist = p.id; renderPlaylists(); };
      const play = iconButton(document.createElement('button'),'resume','Play '+p.name,() => playPlaylist(p.id));
      play.className = 'iconBtn';
      play.disabled = !p.tracks.length;
      item.append(button,play);
      return item;
    }));
    $('noPlaylists').hidden = library.playlists.length>0;
    return;
  }
  $('playlistTitle').textContent = view.name;
  const total = view.tracks.reduce((sum,id)=>sum+Math.max(0,tracksById.get(id)?.duration||0),0);
  $('playlistInfo').textContent = view.tracks.length+' track'+(view.tracks.length===1 ? '' : 's')+
    (total ? ' · '+clock(total) : '');
  $('playPlaylist').disabled = !view.tracks.length;
  $('entryList').replaceChildren(...view.tracks.map((id,index)=>{
    const t = tracksById.get(id);
    const item = document.createElement('li');
    const info = document.createElement('div');
    info.className = 'info';
    const title = document.createElement('strong');
    title.dir = 'auto';
    title.textContent = t ? t.title : 'Missing track';
    const line = document.createElement('span');
    line.className = 'muted sub';
    line.textContent = t ? describeTrack(t) : '';
    info.append(title,line);
    const actions = document.createElement('div');
    actions.className = 'actions';
    const move = to => libraryCommand('playlist',{action:'move',id:view.id,from:index,to},playlistErrors);
    const up = iconButton(document.createElement('button'),'up','Move up',() => move(index-1));
    const down = iconButton(document.createElement('button'),'down','Move down',() => move(index+1));
    const drop = iconButton(document.createElement('button'),'cancel','Remove from playlist',
      () => libraryCommand('playlist',{action:'remove',id:view.id,index},playlistErrors));
    up.disabled = index===0;
    down.disabled = index===view.tracks.length-1;
    for (const button of [up,down,drop]) {
      button.className = 'iconBtn';
      button.setAttribute('aria-label',button.title+': '+title.textContent);
    }
    actions.append(up,down,drop);
    item.append(info,actions);
    return item;
  }));
  $('noEntries').hidden = view.tracks.length>0;
}
async function playPlaylist(id) {
  if (await musicCommand('source',id)) musicCommand('play');
}
$('playPlaylist').onclick = () => playPlaylist(openPlaylist);
$('backToPlaylists').onclick = () => { openPlaylist = null; renderPlaylists(); };
$('renamePlaylist').onclick = () => {
  const view = library.playlists.find(p=>p.id===openPlaylist);
  const name = view && window.prompt('Rename playlist',view.name);
  if (name) libraryCommand('playlist',{action:'rename',id:view.id,name},playlistErrors);
};
$('deletePlaylist').onclick = () => {
  const view = library.playlists.find(p=>p.id===openPlaylist);
  if (view) confirmAction('Delete playlist?','“'+view.name+'” will be deleted. Its tracks stay in your library.',
    'Delete',() => libraryCommand('playlist',{action:'delete',id:view.id},playlistErrors));
};
$('newPlaylist').onsubmit = async event => {
  event.preventDefault();
  const created = await libraryCommand('playlist',{action:'create',name:$('playlistName').value},playlistErrors);
  if (created) {
    $('playlistName').value = '';
    openPlaylist = created.id;
  }
};
function showTab(playlists) {
  $('tracksTab').setAttribute('aria-selected',!playlists);
  $('playlistsTab').setAttribute('aria-selected',playlists);
  $('tracksPanel').hidden = playlists;
  $('playlistsPanel').hidden = !playlists;
}
$('tracksTab').onclick = () => showTab(false);
$('playlistsTab').onclick = () => showTab(true);
$('search').oninput = $('sort').onchange = renderTracks;
$('openLibrary').onclick = () => {
  $('libraryError').textContent = '';
  $('libraryDialog').showModal();
  renderLibrary();
  loadLibrary();
};
$('closeLibrary').onclick = () => $('libraryDialog').close();
$('rescan').onclick = async () => {
  $('rescan').disabled = true;
  await libraryCommand('library',{action:'rescan'});
  $('rescan').disabled = false;
};

// yt-dlp downloads: a confirmed source, its installed release and the queue.
let loadingYtdlp = false, ytdlpAgain = false;
async function loadYtdlp() {
  if (loadingYtdlp) { ytdlpAgain = true; return; }
  loadingYtdlp = true;
  const session = connection;
  try {
    do {
      ytdlpAgain = false;
      const data = await request('ytdlp');
      if (session!==connection || !data) return;
      renderYtdlp(data);
    } while (ytdlpAgain);
  } catch (e) { if (session===connection) $('ytdlpMessage').textContent = e.message; }
  finally { loadingYtdlp = false; }
}
function resetSource() {
  codeDeadline = 0;
  $('codeStep').hidden = true;
  $('sourceCode').required = false;
  $('sourceCode').value = '';
  $('sourceSubmit').textContent = 'Install';
}
const jobLabels = {queued:'Queued',downloading:'Downloading',converting:'Converting to MP3',added:'Added to your library',
                   duplicate:'Already in your library',failed:'Failed',canceled:'Canceled'};
function renderYtdlp(s) {
  yt = s;
  const installed = !!s.release, busy = !!s.task;
  $('ytdlpVersion').textContent = installed ? s.release.tag : '';
  $('sourceForm').hidden = !s.platform || (installed && !editingSource) || (busy && !editingSource);
  $('cancelSource').hidden = !editingSource && $('codeStep').hidden;
  if (s.source && !$('sourceUrl').value && document.activeElement!==$('sourceUrl')) $('sourceUrl').value = s.source;
  $('ytdlpInstalled').hidden = !installed || editingSource;
  if (installed) {
    const repository = s.source ? s.source.replace('https://github.com/','') : 'a removed source';
    $('ytdlpRelease').textContent = 'Release '+s.release.tag+' from '+repository+' · yt-dlp '+s.release.version+
      ' · SHA-256 '+s.release.sha256.slice(0,12)+'…';
    const newer = s.latest && s.latest!==s.release.tag;
    $('updateYtdlp').hidden = !newer;
    $('updateYtdlp').textContent = 'Update to '+s.latest;
  }
  for (const id of ['checkUpdates','updateYtdlp','changeSource','removeYtdlp','sourceSubmit','retryInstall'])
    $(id).disabled = busy;
  $('ytdlpTask').textContent = !s.platform ? 'yt-dlp has no standalone build for this computer.' :
    busy ? {install:'Installing yt-dlp…',update:'Updating yt-dlp…',check:'Checking for updates…'}[s.task] || 'Working…' :
    s.message || '';
  $('ytdlpProblem').hidden = !s.error || busy;
  $('ytdlpError').textContent = s.error || '';
  $('ytdlpTaskLog').hidden = !s.hasLog;
  $('retryInstall').hidden = installed || !s.source;
  renderTools(s);
  $('queueForm').hidden = !installed;
  renderJobs(s.jobs);
}
function renderTools(s) {
  const t = s.tools;
  const rows = [];
  const add = (state,label,detail) => {
    const item = document.createElement('li');
    const mark = document.createElement('span');
    mark.className = state;
    mark.textContent = state==='ok' ? '✓' : state==='warn' ? '!' : '✗';
    mark.setAttribute('aria-hidden','true');
    const text = document.createElement('span');
    text.textContent = label+(detail ? ' — '+detail : '');
    item.append(mark,text);
    rows.push(item);
  };
  if (!s.detected) return $('tools').replaceChildren();
  for (const name of ['ffmpeg','ffprobe']) {
    if (t[name]) add('ok',name,t[name].path);
    else add('missing',name,'required to create MP3s. Install it with “brew install ffmpeg” on a Mac or “sudo apt install ffmpeg” on the Pi.');
  }
  const js = t.runtime;
  if (js && js.ok) add('ok','JavaScript runtime',[js.name,js.version].filter(Boolean).join(' ')+' · '+js.path);
  else if (js) add('warn','JavaScript runtime',js.name+' '+js.version+' is too old. YouTube needs Deno 2.3 or Node 22 or later.');
  else add('warn','JavaScript runtime','not found. YouTube and some other sites need Deno 2.3 or later (deno.com).');
  const again = document.createElement('li');
  const button = document.createElement('button');
  button.className = 'small';
  button.textContent = 'Check again';
  button.onclick = () => ytCommand({action:'detect'});
  again.append(button);
  rows.push(again);
  $('tools').replaceChildren(...rows);
}
function renderJobs(jobs) {
  const list = [...jobs].reverse();
  let position = 0;
  const queuePositions = new Map(jobs.filter(j=>j.state==='queued').map(j=>[j.id,++position]));
  $('jobs').replaceChildren(...list.map(j=>{
    const item = document.createElement('li');
    item.dataset.state = j.state;
    const info = document.createElement('div');
    info.className = 'info';
    const title = document.createElement('strong');
    title.dir = 'auto';
    title.textContent = j.title || j.url;
    const line = document.createElement('span');
    line.className = 'muted sub';
    let detail = jobLabels[j.state] || j.state;
    if (j.state==='queued') detail += ' · '+queuePositions.get(j.id)+' in line';
    if (j.state==='downloading' && j.total>0) {
      detail += ' · '+Math.floor(100*j.done/j.total)+'% of '+size(j.total)+(j.eta>0 ? ' · '+clock(j.eta)+' left' : '');
    }
    if (j.state==='failed' && j.error) {
      detail = j.error;
      line.classList.add('failure');
    }
    line.textContent = detail;
    info.append(title,line);
    if (j.state==='downloading' || j.state==='converting') {
      const bar = document.createElement('progress');
      bar.max = 1;
      if (j.state==='downloading' && j.total>0) bar.value = j.done/j.total;
      else bar.removeAttribute('value');
      bar.setAttribute('aria-label','Progress of '+title.textContent);
      info.append(bar);
    }
    const actions = document.createElement('div');
    actions.className = 'actions';
    const button = (action,label,run) => {
      const b = iconButton(document.createElement('button'),action,label,run);
      b.className = 'iconBtn';
      b.setAttribute('aria-label',label+': '+title.textContent);
      actions.append(b);
    };
    const active = ['queued','downloading','converting'].includes(j.state);
    if (j.state==='added' && tracksById.has(j.track)) button('resume','Play',() => musicCommand('play',j.track));
    if (j.state!=='queued') button('output','Show output',() => showOutput(j.id,title.textContent));
    if (active) button('cancel','Cancel',() => ytCommand({action:'cancel',id:j.id},{409:'This download already finished.'}));
    else {
      button('retry','Try again',() => ytCommand({action:'retry',id:j.id},{412:'Install yt-dlp first.'}));
      button('remove','Remove from list',() => ytCommand({action:'remove',id:j.id}));
    }
    item.append(info,actions);
    return item;
  }));
  const finished = jobs.filter(j=>!['queued','downloading','converting'].includes(j.state)).length;
  $('jobSummary').hidden = !jobs.length;
  $('jobCount').textContent = jobs.length+' download'+(jobs.length===1 ? '' : 's');
  $('clearJobs').disabled = !finished;
}
// Returns the response, or undefined after showing the error.
async function ytCommand(data,errors={}) {
  ++pending;
  ++version;
  $('ytdlpMessage').textContent = '';
  try { return await request('ytdlp',data,{404:'This download is no longer in the list.',
                                           409:'Another yt-dlp task is running. Try again when it finishes.',...errors}); }
  catch (e) { $('ytdlpMessage').textContent = e.message; return undefined; }
  finally { --pending; loadYtdlp(); refresh(); }
}
function updateCode() {
  if (!codeDeadline) return;
  const seconds = Math.ceil((codeDeadline-Date.now())/1000);
  if (seconds>0) {
    $('codeHint').textContent = 'Look at the fire. The code expires in '+seconds+'s.';
    return;
  }
  resetSource();
  $('ytdlpMessage').textContent = 'The code expired. Tap Install to show a new one.';
}
const sourcePattern = /^https:\/\/github\.com\/[A-Za-z0-9][A-Za-z0-9-]{0,38}\/[A-Za-z0-9._-]{1,100}\/?$/;
const sourceErrors = {400:'Enter a GitHub repository address like https://github.com/owner/repository.',
  403:'That code doesn’t match. Check the fire and try again.',410:'The code expired. Tap Install to show a new one.',
  429:'Too many wrong codes. Wait 30 seconds and try again.',500:'Fireplace can’t save the address. Check storage permissions.'};
$('sourceForm').onsubmit = async event => {
  event.preventDefault();
  const url = $('sourceUrl').value.trim();
  if (!sourcePattern.test(url)) {
    $('ytdlpMessage').textContent = sourceErrors[400];
    return;
  }
  $('sourceSubmit').disabled = true;
  try {
    if ($('codeStep').hidden) {
      const shown = await ytCommand({action:'code'},sourceErrors);
      if (!shown) return;
      codeDeadline = Date.now()+shown.seconds*1000;
      $('codeStep').hidden = false;
      $('sourceCode').required = true;
      $('sourceSubmit').textContent = 'Confirm and install';
      $('cancelSource').hidden = false;
      updateCode();
      $('sourceCode').focus();
      return;
    }
    const saved = await ytCommand({action:'source',url,code:$('sourceCode').value.trim()},sourceErrors);
    if (saved===undefined) {
      if (!$('ytdlpMessage').textContent.startsWith('That code')) resetSource();
      return;
    }
    resetSource();
    editingSource = false;
  } finally { $('sourceSubmit').disabled = false; }
};
$('sourceCode').oninput = () => { $('sourceCode').value = $('sourceCode').value.replace(/\D/g,'').slice(0,6); };
$('cancelSource').onclick = () => {
  resetSource();
  editingSource = false;
  $('ytdlpMessage').textContent = '';
  $('sourceUrl').value = yt.source || '';
  renderYtdlp(yt);
};
$('changeSource').onclick = () => {
  editingSource = true;
  renderYtdlp(yt);
  $('sourceUrl').focus();
  $('sourceUrl').select();
};
$('checkUpdates').onclick = () => ytCommand({action:'check'},{412:'Enter the yt-dlp GitHub address first.'});
$('updateYtdlp').onclick = () => ytCommand({action:'update'},{412:'Install yt-dlp first.'});
$('retryInstall').onclick = () => ytCommand({action:'install'},{412:'Enter the yt-dlp GitHub address first.'});
$('removeYtdlp').onclick = () => confirmAction('Remove yt-dlp?',
  'Fireplace deletes the installed yt-dlp and forgets its GitHub address. Your music and the download list stay.',
  'Remove',() => ytCommand({action:'uninstall'}));
$('clearJobs').onclick = () => ytCommand({action:'clear'});
$('ytdlpTaskLog').onclick = () => showOutput(0,'Last install or update check');
$('queueForm').onsubmit = async event => {
  event.preventDefault();
  $('queueButton').disabled = true;
  const queued = await ytCommand({action:'queue',url:$('videoUrl').value.trim()},
    {400:'Enter a full http or https URL.',409:'This URL is already in the queue.',412:'Install yt-dlp first.',
     413:'This URL is too long.',429:'The queue is full. Wait for some downloads to finish.'});
  $('queueButton').disabled = false;
  if (queued!==undefined) $('videoUrl').value = '';
};

async function loadOutput() {
  const id = outputJob;
  try {
    const text = await request('ytdlp/log?id='+id,undefined,{404:'No output is available for this download.'});
    if (id!==outputJob) return;
    const pre = $('output');
    const atEnd = pre.scrollTop+pre.clientHeight>=pre.scrollHeight-8;
    pre.textContent = text || 'No output yet.';
    if (atEnd) pre.scrollTop = pre.scrollHeight;
  } catch (e) { if (id===outputJob) $('output').textContent = e.message; }
}
function showOutput(id,title) {
  outputJob = id;
  $('outputTitle').textContent = title;
  $('output').textContent = 'Loading…';
  $('outputInfo').textContent = '';
  $('outputDialog').showModal();
  loadOutput();
  clearInterval(outputTimer);
  // Follow a running download.
  outputTimer = setInterval(() => {
    const job = yt.jobs?.find(j=>j.id===outputJob);
    if (job && ['downloading','converting'].includes(job.state)) loadOutput();
  },2000);
}
$('outputDialog').onclose = () => { clearInterval(outputTimer); outputJob = null; };
$('closeOutput').onclick = () => $('outputDialog').close();
$('copyOutput').onclick = async () => {
  const text = $('output').textContent;
  let copied = false;
  try {
    await navigator.clipboard.writeText(text);
    copied = true;
  } catch {
    // Plain HTTP may lack the Clipboard API. Select the text and copy it instead.
    const range = document.createRange();
    range.selectNodeContents($('output'));
    getSelection().removeAllRanges();
    getSelection().addRange(range);
    try { copied = document.execCommand('copy'); } catch {}
  }
  $('outputInfo').textContent = copied ? 'Output copied.' : 'Select the output above and copy it.';
};

setInterval(updateTimers,250);
setInterval(refresh,1500);
document.addEventListener('visibilitychange',()=>{
  if (document.hidden) return;
  // Another tab may have paired since the login page opened.
  if (!connection && !pinDeadline) connection = {renewAt:0};
  refresh();
});
refresh();
