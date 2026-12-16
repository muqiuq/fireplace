'use strict';
const $ = id => document.getElementById(id);
// The browser handles the HttpOnly cookie. Probe it on load before asking for a PIN.
let connection = {renewAt:0};
const pairingHint = $('hint').textContent;
let pinDeadline = 0;
let pending = 0, version = 0;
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
    $('track').replaceChildren();
    $('uploadStatus').textContent = '';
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

async function request(path, data) {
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
  if (response.status === 404) throw Error('That message has expired or was removed.');
  if (response.status === 409) throw Error('All 32 message slots are in use. Remove a message first.');
  if (response.status === 429) throw Error('Too many attempts. Wait 30 seconds, then show a new PIN.');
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
  return response.status === 204 ? null : response.json();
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
  $(key==='musicVolume'?'library':sound?'sound':'picture').append(div);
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

function updateMusic(m,available) {
  $('music').hidden = !m;
  if (!m) return;
  const select = $('track');
  if (select.length!==m.tracks.length || m.tracks.some((name,i)=>select.options[i].value!==name)) {
    select.replaceChildren(...m.tracks.map(name=>new Option(name.slice(0,-4),name)));
  }
  select.value = m.track;
  $('repeat').value = m.repeat;
  $('library').hidden = !m.tracks.length;
  $('noMusic').hidden = !!m.tracks.length;
  $('trackCount').textContent = m.tracks.length+' track'+(m.tracks.length===1?'':'s');
  $('musicStatus').textContent = !available ? 'Audio unavailable' : m.failed ? 'Can’t play this file' :
    m.playing ? 'Playing' : m.paused ? 'Paused' : 'Stopped';
  $('play').disabled = $('musicVolume').disabled = !available;
  const action = m.playing ? 'Pause' : m.paused ? 'Resume' : 'Play';
  $('play').setAttribute('aria-label',action);
  $('play').title = action;
  $('play').dataset.action = m.playing ? 'pause' : 'play';
  $('play').innerHTML = icon(m.playing?'pause':'resume');
  $('previous').disabled = $('next').disabled = m.tracks.length<2;
  $('stop').disabled = !m.playing && !m.paused;
}
async function musicCommand(action,value='') {
  ++pending;
  ++version;
  try { await request('music',{action,value}); }
  catch (e) { report(e); }
  finally { --pending; refresh(); }
}
$('play').onclick = () => musicCommand($('play').dataset.action);
for (const action of ['previous','next','stop']) {
  $(action).onclick = () => musicCommand(action);
}
$('repeat').onchange = () => musicCommand('repeat',$('repeat').value);
$('track').onchange = () => musicCommand('select',$('track').value);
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
setInterval(updateTimers,250);
setInterval(refresh,1500);
document.addEventListener('visibilitychange',()=>{
  if (document.hidden) return;
  // Another tab may have paired since the login page opened.
  if (!connection && !pinDeadline) connection = {renewAt:0};
  refresh();
});
refresh();
