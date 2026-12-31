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
let videos = {revision:-1,videos:[]}, video = null, videoAt = 0;
let slot = null, slotTimer = 0;
// Without an admin PIN, everybody who is paired may do everything.
let admin = {active:0,me:0}, cashier = 0;
const trusted = () => !admin.active || !!admin.me;
// The game master has sent this player, and the casino belongs to the visit. The page starts with only the casino.
// Without a pairing (`guest`), the visit also opens the rest of the page. `over` says why it has ended.
let player = false, onlyCasino = false, guest = false, back = '', over = '';
let yt = {revision:-1}, editingSource = false, codeDeadline = 0;
// The library dialog shows a tab or one artist, album or playlist inside it.
let view = {tab:'tracks',detail:null}, selecting = false, selection = new Set(), addingTo = null;
let lastPlaylist = null, picking = [], editingTrack = null;
let outputJob = null, outputTimer = 0;
const ranges = [
  ['heat', 'Intensity', 50, 140], ['brightness', 'Brightness', 30, 125],
  ['speed', 'Speed', 50, 150], ['sparks', 'Sparks', 0, 200],
  ['crackle', 'Crackle intensity', 0, 100], ['volume', 'Volume', 0, 100],
  ['musicVolume', 'Music volume', 0, 100], ['videoVolume', 'Video volume', 0, 100],
  ['slotVolume', 'Casino volume', 0, 100]
];

function paired(ready) {
  $('pair').hidden = ready || !!over;
  $('visitOver').hidden = ready || !over;
  $('visitText').textContent = over;
  $('controls').hidden = $('online').hidden = !ready;
  if (!ready) {
    ++version;
    connection = null;
    leaveVisit();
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
    updateAdmin();
    for (const id of ['adminDialog','libraryDialog','videoDialog','trackMenu','trackEditor','playlistPicker','outputDialog','moneyDialog','accountsDialog','accountDialog']) $(id).close();
    library = {revision:-1,tracks:[],playlists:[]};
    tracksById = new Map();
    music = video = slot = null;
    videos = {revision:-1,videos:[]};
    yt = {revision:-1};
    editingSource = false;
    view = {tab:'tracks',detail:null};
    selecting = false;
    selection.clear();
    addingTo = null;
    resetSource();
    for (const id of ['nextList','jobs','items','tools','videoList','videoJobs']) $(id).replaceChildren();
    $('uploadStatus').textContent = $('ytdlpMessage').textContent = $('videoUrl').value = '';
    $('videoMessage').textContent = $('videoLibraryError').textContent = $('videoSource').value = $('videoSearch').value = '';
    $('slotMessage').textContent = $('moneyError').textContent = $('moneyValue').value = '';
    $('endpointDialog').close();
    collapseEndpoint();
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
  const options = {headers,credentials:'same-origin',signal:AbortSignal.timeout(data?.action==='cash' ? 20000 : 6000)};
  if (path==='upload') {
    headers['Content-Type'] = 'audio/mpeg';
    headers['X-Filename'] = encodeURIComponent(data.name);
    Object.assign(options,{method:'POST',body:data,signal:AbortSignal.timeout(300000)});
  } else if (data) Object.assign(options,{method:'POST',body:new URLSearchParams(data)});
  let response;
  // Only closing the casino is up to an admin, who needs the pairing for it.
  try { response = await fetch('/api/'+(player && path==='slot' && data?.action!=='close' ? 'play' : path),options); }
  catch { throw Error('Can’t reach the fire. Check your connection and try again.'); }
  if (errors[response.status] && response.status!==401) throw Error(errors[response.status]);
  const media = /^(library|playlist|ytdlp|music|video|slot)/.test(path);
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
  if (response.status === 423) throw Error('Somebody is playing in the casino. Wait, or ask an admin.');
  if (response.status === 409 && !media) throw Error('All 32 message slots are in use. Remove a message first.');
  if (response.status === 429 && !media) throw Error('Too many attempts. Wait 30 seconds, then show a new PIN.');
  if (response.status === 410) {
    pinDeadline = Date.now();
    throw Error('This PIN has expired or been used. Show a new PIN.');
  }
  if (response.status === 401 && (path==='play' || (player && path==='slot'))) {
    if (player) endVisit();
    throw Error(visitEnd);
  }
  if (response.status === 401) {
    if (path === 'login') throw Error('Incorrect PIN. Check the fireplace and try again.');
    if (current===connection) {
      if (player) over = visitEnd;
      paired(false);
    }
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
  updateVideoElapsed();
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
$('logout').onclick = () => slot?.me?.credit && !player ? confirmAction('Sign out with '+credits(slot.me.credit)+'?',
  'Your credits belong to this browser. After signing out, only an admin can still see them.','Sign out',signOut) : signOut();
async function signOut() {
  $('logout').disabled = true;
  try {
    await request('logout',{});
    // A visit goes on without the pairing.
    if (player) { ++version; await refresh(); } else paired(false);
  } catch (e) { report(e); }
  finally { $('logout').disabled = false; }
}

// The program on the fireplace. A new launch means it has restarted.
let app = null, restartUntil = 0;
function updateApp(state) {
  $('appPanel').hidden = !state;
  if (!state) return;
  if (app && app.launch!==state.launch) {
    // Load the page that belongs to the new version, but never while somebody is typing.
    const typing = document.querySelector('dialog[open]') || document.activeElement?.matches('input,textarea,select');
    if (restartUntil || (app.version!==state.version && !typing)) { location.reload(); return; }
    if (app.version!==state.version) return;
  }
  app = state;
  $('appVersion').textContent = 'Fireplace '+state.version;
  $('appUpdate').textContent = restartUntil ? 'Restarting…' : state.updated ? 'An update is installed. Restart to use it.' : '';
  $('appPanel').classList.toggle('ready',!!state.updated);
}
$('restart').onclick = () => confirmAction('Restart Fireplace?',
  'The newest installed version starts in a few seconds. Music, videos and games stop, messages disappear and the fire controls go back to their defaults.',
  'Restart',async () => {
    $('restart').disabled = true;
    $('restartError').textContent = '';
    $('appUpdate').textContent = 'Restarting…';
    try {
      await request('restart',{},{500:'The installed program doesn’t start, so the current one keeps running. Install it again.'});
      restartUntil = Date.now()+45000;
    } catch (e) {
      $('restartError').textContent = e.message;
      $('appUpdate').textContent = '';
      $('restart').disabled = false;
    }
  });

// Admins log in with a PIN. The fireplace checks every request, this only tidies the page.
function updateAdmin(state={active:0,me:0}) {
  const before = trusted();
  admin = state;
  const on = !!state.active, me = on && !!state.me;
  $('adminButton').hidden = !on || guest;
  $('logout').hidden = guest;
  $('adminButton').textContent = me ? 'Log out as admin' : 'Log in as admin';
  $('openEndpoints').hidden = $('openMoney').hidden = !trusted();
  // Without a PIN there are no admins, and no debug mode.
  $('openDebug').hidden = $('openAccounts').hidden = !me;
  if (!me) for (const id of ['debugDialog','accountsDialog']) $(id).close();
  $('adminHeading').textContent = on ? 'Admin PIN is on' : 'Admin PIN';
  $('adminText').textContent = on ? 'Only admins can open this window, add credits, manage the casino’s accounts or delete music. A new PIN logs out all other admins.' :
    'With a PIN, only admins can open this window, add credits or delete music. They can also give everybody their own account in the casino.';
  $('adminSetup').textContent = on ? 'Change PIN' : 'Turn on admin PIN';
  $('adminOff').hidden = !on;
  if (before===trusted()) return;
  drawMain();
  if (!before) { $('adminDialog').close(); renderLibrary(true); return; }
  for (const id of ['endpointDialog','moneyDialog','trackMenu']) $(id).close();
  updateSelection();
}
async function adminCommand(data,target,errors={}) {
  $(target).textContent = '';
  try {
    await request('admin',data,{403:'Wrong PIN.',409:'The admin PIN is turned off.',400:'Choose four digits.',
      429:'Too many wrong PINs. Wait 30 seconds.',500:'Fireplace can’t save this. Check the disk and permissions.',...errors});
    ++version; // An answer that is already on its way is out of date
    updateAdmin({active:data.action!=='deactivate',me:['login','activate'].includes(data.action)});
    return true;
  } catch (e) { $(target).textContent = e.message; return false; }
}
$('adminButton').onclick = () => {
  if (admin.me) return confirmAction('Log out as admin?','You need the PIN to become an admin again.','Log out',
    () => adminCommand({action:'logout'},'error'));
  $('adminLogin').reset();
  $('adminLoginError').textContent = '';
  $('adminDialog').showModal();
};
$('closeAdmin').onclick = () => $('adminDialog').close();
$('adminDialog').onclose = () => $('adminLogin').reset();
$('adminLogin').onsubmit = async event => {
  event.preventDefault();
  $('adminEnter').disabled = true;
  if (await adminCommand({action:'login',pin:$('adminPin').value},'adminLoginError')) $('adminDialog').close();
  else $('adminPin').select();
  $('adminEnter').disabled = false;
};
function setupAdmin(open) {
  $('adminForm').hidden = !open;
  $('adminSetup').setAttribute('aria-expanded',open);
  $('adminForm').reset();
  $('adminError').textContent = '';
  if (open) $('newPin').focus();
}
$('adminSetup').onclick = () => setupAdmin($('adminForm').hidden);
$('adminForm').onsubmit = async event => {
  event.preventDefault();
  if ($('newPin').value!==$('repeatPin').value) {
    $('adminError').textContent = 'The two PINs are different.';
    $('repeatPin').select();
    return;
  }
  $('adminSave').disabled = true;
  if (await adminCommand({action:'activate',pin:$('newPin').value},'adminError',{403:'Only an admin can change the PIN.'})) setupAdmin(false);
  $('adminSave').disabled = false;
};
$('adminOff').onclick = async () => {
  const mode = !!slot?.controller;
  let lost = [];
  $('adminError').textContent = '';
  if (mode) {
    try { lost = (await loadController()).games; }
    catch (e) { $('adminError').textContent = e.message; return; }
  }
  if (window.confirm('Turn off the admin PIN? Everybody who is paired can then do everything, and the settings for cashing out are deleted.'+
      (mode ? ' The casino stops playing with the game master controller.' : '')+lostGames(lost))) {
    setupAdmin(false);
    adminCommand({action:'deactivate',lose:lost.map(g => g.id).join()},'adminError',{403:'Only an admin can turn it off.',409:'Another game is not settled yet. Try again.'});
  }
};

let refreshing = false;
async function refresh() {
  if (!connection || pending || refreshing || onlyCasino) return;
  refreshing = true;
  const previous = version;
  try {
    const state = await request('messages');
    if (previous !== version || !connection || onlyCasino) return;
    guest = !state.paired;
    if (state.slot?.visit) {
      // Another tab may have opened the visit.
      if (!player && guest && sessionStorage.getItem('player')!=='all') { openVisit(state.slot,false); return; }
      player = true;
    } else if (player) leaveVisit(visitEnd);
    if (over) report(Error(over));
    over = '';
    paired(true);
    $('online').classList.remove('off');
    $('online').querySelector("span").textContent = 'Connected';
    updateBurn(state);
    updateChemistry(state);
    updateScreen(state.screen);
    updateApp(state.app);
    $('startupPanel').hidden = state.autostart===undefined;
    $('autostart').disabled = state.autostart===null;
    $('autostart').setAttribute('aria-checked',state.autostart===1);
    $('startupError').textContent = state.autostart===null ?
      'Check the Pi’s autostart folder. Fireplace can’t manage its startup entry.' : '';
    updateAdmin(guest ? {active:1,me:0} : state.admin);
    cashier = state.cashier;
    updateVideo(state.video);
    state.videoVolume = state.video?.volume ?? 0;
    if (state.video && state.video.libraryRevision!==videos.revision) loadVideos();
    updateSlot(state.slot);
    state.slotVolume = state.slot?.volume ?? 0;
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
    $('online').querySelector('span').textContent = restartUntil ? 'Restarting…' : 'Offline';
    if (restartUntil) {
      if (Date.now()<restartUntil) return;
      restartUntil = 0;
      $('restart').disabled = false;
      $('appUpdate').textContent = '';
      $('restartError').textContent = 'Fireplace hasn’t come back. Check it at its screen.';
    }
    if ($('controls').hidden && connection) {
      $('pair').hidden = false;
      $('pairError').textContent = e.message;
    }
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
  display:'M4 4h16a2 2 0 0 1 2 2v8a2 2 0 0 1-2 2H4a2 2 0 0 1-2-2V6a2 2 0 0 1 2-2ZM12 16v4m-4 0h8',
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
  more:'M5 11.2a.8.8 0 1 0 0 1.6.8.8 0 1 0 0-1.6Zm7 0a.8.8 0 1 0 0 1.6.8.8 0 1 0 0-1.6Zm7 0a.8.8 0 1 0 0 1.6.8.8 0 1 0 0-1.6Z',
  coin:'M21 12a9 9 0 1 1-18 0 9 9 0 0 1 18 0ZM12 7v10m3-7.5a3 2 0 0 0-6 0c0 3 6 2 6 5a3 2 0 0 1-6 0',
  grip:'M5 8h14M5 12h14M5 16h14',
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
    video?.active ? 'Waiting for the video' : slot?.open ? 'Waiting for the casino' : !fireOn ? 'Fire off' : muted ? 'Muted' : $('pause').classList.contains('paused') ? 'Paused' :
    !state ? '' : seconds>=2 ? 'Quiet for '+seconds+'s' : 'Active';
}
for (const [key,title,min,max] of ranges) {
  const div = document.createElement('div');
  div.className = 'slider';
  div.innerHTML = '<div class="row"><label for="'+key+'">'+title+'</label>'+
    '<output for="'+key+'" id="'+key+'Value"></output></div>'+
    '<input type="range" id="'+key+'" min="'+min+'" max="'+max+'" step="1">';
  div.querySelector('label').insertAdjacentHTML('afterbegin',icon(key.endsWith('Volume')?'volume':key));
  const sound = key==='crackle' || key==='volume';
  $(key==='musicVolume'?'player':key==='videoVolume'?'videoNow':key==='slotVolume'?'slotPanel':sound?'sound':'picture').append(div);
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

// Flame colors. The coals hold a few scoops of all chemicals together.
const chemicalNames = {
  strontium:'Strontium chloride · crimson', sodium:'Table salt · yellow', boron:'Boric acid · green',
  copper:'Copper chloride · blue', potassium:'Potassium chloride · lilac'
};
const chemicalErrors = {409:'The coals can’t take more right now. Switch on the fire, or wait for a color to burn off.'};
function chemicalRow(item) {
  const row = document.createElement('li');
  row.className = 'chem-'+item.name;
  const dot = document.createElement('i');
  dot.setAttribute('aria-hidden','true');
  const info = document.createElement('div');
  info.className = 'time';
  const line = document.createElement('div');
  line.className = 'row';
  line.append(text('span',chemicalNames[item.name] ?? item.name),text('span',duration(item.seconds)+' left'));
  const bar = document.createElement('progress');
  bar.max = 5;
  bar.value = item.scoops;
  bar.setAttribute('aria-label',(chemicalNames[item.name] ?? item.name)+' remaining');
  info.append(line,bar);
  row.append(dot,info);
  return row;
}
function updateChemistry(state) {
  const c = state.chemicals;
  $('chemistry').hidden = !c;
  if (!c) return;
  const room = c.capacity-c.load;
  const lit = !!state.power && state.fuel>0;
  $('chemLoad').textContent = c.load+' of '+c.capacity+' scoops';
  for (const option of $('scoops').options) {
    const n = Number(option.value);
    const minutes = Math.max(1,Math.round(n*120*100/state.heat*100/state.speed/60));
    option.textContent = n+(n===1 ? ' scoop' : ' scoops')+' · '+minutes+' min';
    option.disabled = n>Math.max(room,1);
  }
  if (room>0 && Number($('scoops').value)>room) $('scoops').value = String(room);
  $('scoops').disabled = $('throwChemical').disabled = !lit || room<=0;
  $('chemHint').textContent = !lit ? 'Switch on the fire to add colors.' : room<=0 ?
    'The coals hold up to '+c.capacity+' scoops. Wait for a color to burn off, or clean up.' : '';
  $('chemList').replaceChildren(...c.items.map(chemicalRow));
  $('cleanUp').hidden = !c.items.length;
}
async function chemicalCommand(button,data) {
  button.disabled = true;
  ++version;
  ++pending;
  try { await request('chemicals',data,chemicalErrors); }
  catch (e) { report(e); }
  finally { --pending; button.disabled = false; refresh(); }
}
$('throwChemical').onclick = () => chemicalCommand($('throwChemical'),{action:'add',
  chemical:document.querySelector('input[name=chemical]:checked').value,scoops:$('scoops').value});
$('cleanUp').onclick = () => chemicalCommand($('cleanUp'),{action:'clear'});

// The list contains only availability and enabled flags. Fetch a private URL
// only when requested and discard it when the row or window closes.
const endpointGroups = [
  ['Automation','output',[
    ['status','Current status · GET','Returns JSON with power, paused, logs, fuel, sound, music, screen and messageCount. Message text and PINs stay private.'],
    ['message','Send message · POST','Use application/x-www-form-urlencoded with text (1–40 characters), effect (flames, embers or smoke), seconds (1–14400) or minutes (1–240), and frequency (1–100%). Only text is required. Defaults are flames, 60 seconds and 100%.']
  ]],
  ['Fire','heat',[
    ['add-log','Add log','At five logs, another press adds sawdust.'],
    ['fire-on','Fire on','Resume the fire. If the hearth is empty, add a log first.'],
    ['fire-off','Fire off','Keep the remaining wood for later. Music continues.'],
    ['chemicals-clear','Clean up colors','Remove all chemicals. The flames return to their natural color within seconds.']
  ]],
  ['Music','volume',[
    ['music-on','Music on','Play or resume the current selection.'],
    ['music-off','Music off','Stop playback and return to the start of the track.'],
    ['music-next','Next track','Advance in the current playback order.'],
    ['music-volume','Music volume','Change the last number in the URL to any whole percentage from 0 to 100.']
  ]],
  ['Screen','display',[
    ['screen-on','Screen on','Wake all displays until the next scheduled change.'],
    ['screen-off','Screen off','Put all displays in standby. The fire and music continue.']
  ]],
  ['Casino','coin',[
    ['slot-main','Main button','Opens the machine, then spins. In the games: shoo, take him out, throw, push, cluck, cheer, hop or chop. At roulette without a bet, it repeats the last ones.'],
    ['slot-1','Button 1','Pick lemon, hold the first wheel, or lane 1. Throws the chicken with less force. At roulette, 100 C on red.'],
    ['slot-2','Button 2','Pick grapes, hold the second wheel, or lane 2. Throws the chicken with more force. At roulette, 100 C on black.'],
    ['slot-3','Button 3','Pick melon, hold the third wheel, or lane 3. Throws the chicken flatter. At roulette, 100 C on odd.'],
    ['slot-4','Button 4','Pick strawberry, or lane 4. Throws the chicken steeper. At roulette, 100 C on even.'],
    ['slot-credit','Add credits','Change the last number in the URL to 100 to 100000 credits, in steps of 100. This URL needs no PIN, so whoever has it can add credits. With personal accounts, they go to whoever is playing.']
  ]]
];
// These URLs end with a number.
const endpointLevels = {'music-volume':['Music volume','%',0,100,'50'],'slot-credit':['Amount','C',100,100000,'1000',100]};
const endpointErrors = {403:'Only an admin can manage URLs.',500:'Can’t access the URL. Check storage permissions on the fireplace.',
  503:'This action is unavailable on this device.'};
let endpointRequest=0, endpointRow=null, endpointUrl='';
function collapseEndpoint() {
  ++endpointRequest;
  if (endpointRow) {
    endpointRow.setAttribute('aria-expanded','false');
    endpointRow.querySelector('span').textContent=endpointRow.dataset.label;
  }
  endpointRow=null;
  endpointUrl=$('buttonUrl').value=$('buttonInfo').textContent='';
  $('endpointDetail').hidden=true;
  $('endpointDialog').append($('endpointDetail'));
  $('haToggle').setAttribute('aria-expanded','false');
  $('haBody').hidden=true;
  $('haYaml').value=$('haStatus').textContent='';
}

function homeAssistantPackage(urls) {
  const lines=[
    '# Home Assistant package. Save as packages/fireplace.yaml and keep these URLs private.',
    '# In configuration.yaml, merge the following into your Home Assistant configuration:',
    '# homeassistant:',
    '#   packages: !include_dir_named packages',
    '# Status uses GET. Messages use POST with URL-encoded form data.',
    '',
    'rest_command:'
  ];
  const command=key=>'fireplace_'+(key==='add-log' ? 'fire_add_log' : key.replaceAll('-','_'));
  for (const key of ['screen-on','screen-off','music-on','music-off','music-next','music-volume',
                     'fire-on','fire-off','add-log','chemicals-clear','status','message',
                     'slot-main','slot-1','slot-2','slot-3','slot-4','slot-credit']) {
    if (!urls[key]) continue;
    const url=key==='music-volume'
      ? urls[key].replace(/\d+$/, '{{ [[volume | int, 0] | max, 100] | min }}')
      : key==='slot-credit' ? urls[key].replace(/\d+$/, '{{ [[amount | int // 100 * 100, 100] | max, 100000] | min }}') : urls[key];
    lines.push('  '+command(key)+':','    url: '+JSON.stringify(url));
    if (key==='message') {
      lines.push('    method: post','    content_type: application/x-www-form-urlencoded',
        '    payload: >-', "      {{ {'text': text | default(''), 'effect': effect | default('flames'),",
        "          'seconds': seconds | default(60), 'frequency': frequency | default(100)} | urlencode }}");
    }
  }

  // A partially enabled pair still exposes its REST command, but no broken switch.
  let group='';
  function entity(type,key,name,icon) {
    if (!group) lines.push('','template:');
    if (group!==type) lines.push('  - '+type+':');
    group=type;
    const id=command(key);
    lines.push('      - name: Fireplace '+name,'        unique_id: '+id,
      '        default_entity_id: '+type+'.'+id,'        icon: mdi:'+icon);
  }
  function action(field,key) {
    lines.push('        '+field+':','          - action: rest_command.'+command(key));
  }
  for (const [key,name,icon] of [['screen','Screen','monitor'],['music','Music','music'],['fire','Fire','fireplace']]) {
    if (!urls[key+'-on'] || !urls[key+'-off']) continue;
    entity('switch',key,name,icon);
    lines.push('        optimistic: true');
    action('turn_on',key+'-on');
    action('turn_off',key+'-off');
  }
  for (const [key,name,icon] of [['music-next','Next Track','skip-next'],['add-log','Add Log','tree'],
                                 ['chemicals-clear','Clean Up Colors','broom'],['slot-main','Slot Main Button','slot-machine'],
                                 ['slot-1','Slot Button 1','numeric-1-box'],['slot-2','Slot Button 2','numeric-2-box'],
                                 ['slot-3','Slot Button 3','numeric-3-box'],['slot-4','Slot Button 4','numeric-4-box']]) {
    if (!urls[key]) continue;
    entity('button',key,name,icon);
    action('press',key);
  }
  if (urls['music-volume']) {
    entity('number','music-volume','Music Volume','volume-high');
    lines.push('        min: 0','        max: 100','        step: 1',"        unit_of_measurement: '%'",
      '        optimistic: true');
    action('set_value','music-volume');
    lines.push('            data:',"              volume: '{{ value | int }}'");
  }
  return lines.join('\n')+'\n';
}

function showAutomationExample() {
  const kind=$('haExample').value;
  const read=['action: rest_command.fireplace_status','response_variable: fireplace'];
  const send=['action: rest_command.fireplace_message','data:','  text: "Welcome home!"',
              '  effect: flames','  seconds: 60','  frequency: 100'];
  const lines=kind==='status' ? read : kind==='message' ? send : [
    'alias: Evening fireplace greeting','triggers:','  - trigger: time','    at: "19:00:00"',
    'actions:',
    '  - '+read[0],'    '+read[1],
    '  - condition: template','    value_template: >-',
    '      {{ fireplace.status == 200 and fireplace.content.power == 1',
    '         and fireplace.content.paused == 0 }}',
    '  - '+send[0],...send.slice(1).map(line=>'    '+line)
  ];
  $('haExampleHint').textContent=(kind==='both'
    ? 'Paste into a new automation in YAML mode. Change the time and greeting.'
    : 'Paste into a single action in YAML mode.')+(kind==='status'
    ? ' Later actions can read {{ fireplace.content.logs }} or {{ fireplace.content.fuel }}.'
    : ' Use up to 40 characters and choose flames, embers or smoke. Frequency is the percentage of time visible.');
  $('haSnippet').value=lines.join('\n')+'\n';
  $('haSnippet').scrollTop=$('haSnippet').scrollLeft=0;
  $('haCopied').textContent='';
}
$('haExample').onchange=showAutomationExample;

async function loadHomeAssistant(create) {
  const id=++endpointRequest;
  $('haToggle').setAttribute('aria-expanded','true');
  $('haBody').hidden=false;
  $('haExport').hidden=$('haCreate').hidden=true;
  $('haYaml').value=$('haStatus').textContent='';
  $('haSummary').textContent='Preparing package…';
  try {
    const urls=await request('button',{action:'export',create:Number(create)},endpointErrors);
    if (id!==endpointRequest || !$('endpointDialog').open) return;
    const available=Object.values(urls).filter(url=>url!==null);
    const count=available.filter(Boolean).length;
    for (const row of $('endpointList').querySelectorAll('.endpointRow')) {
      row.querySelector('span').textContent=row.dataset.label=urls[row.dataset.control] ? 'Show URL' : 'Create URL';
    }
    $('haSummary').textContent=count===0
      ? 'Create URLs to download a package with switches, buttons and a volume control. Choose individual actions below or enable all available commands.'
      : count+' of '+available.length+' commands included. Keep the package private.'+
        (count<available.length ? ' Switches need both on and off URLs. Creating missing URLs enables all available commands.' : '');
    $('haCreate').hidden=count===available.length;
    if (count) {
      $('haExport').hidden=false;
      const examples=$('haExample');
      $('haExamples').hidden=!urls.status && !urls.message;
      for (const option of examples.options) {
        option.disabled=option.value==='both' ? !urls.status || !urls.message : !urls[option.value];
      }
      examples.value=urls.status && urls.message ? 'both' : urls.message ? 'message' : 'status';
      if (!$('haExamples').hidden) showAutomationExample();
      $('haYaml').value=homeAssistantPackage(urls);
      $('haYaml').scrollTop=$('haYaml').scrollLeft=0;
      if (available.some(url=>url && url.startsWith('http://127.0.0.1:')))
        $('haStatus').textContent='These URLs only work on this computer. For another device, start Fireplace without --local-only.';
    }
  } catch (e) {
    if (id===endpointRequest) $('haSummary').textContent=e.message;
  }
}
$('haToggle').onclick=()=>{
  const closing=!$('haBody').hidden;
  collapseEndpoint();
  if (!closing) loadHomeAssistant(false);
};
$('haCreate').onclick=()=>loadHomeAssistant(true);
$('haDownload').onclick=()=>{
  const link=document.createElement('a');
  link.download='fireplace.yaml';
  link.href=URL.createObjectURL(new Blob([$('haYaml').value],{type:'application/yaml'}));
  link.click();
  setTimeout(()=>URL.revokeObjectURL(link.href),1000);
};

function showEndpointUrl() {
  const percent=$('endpointPercent');
  const level=endpointLevels[endpointRow?.dataset.control];
  const valid=!level || percent.checkValidity();
  $('buttonUrl').value=!valid ? '' : level ? endpointUrl.replace(/\d+$/,String(percent.valueAsNumber)) : endpointUrl;
  $('copyButton').disabled=!valid;
  $('buttonInfo').textContent=valid ? '' : 'Enter a whole number from '+level[2]+' to '+level[3]+(level[5] ? ', in steps of '+level[5] : '')+'.';
}
$('endpointPercent').oninput=showEndpointUrl;

async function manageEndpoint(row,action) {
  const control=row.dataset.control;
  const id=++endpointRequest;
  const detail=$('endpointDetail');
  $('buttonInfo').textContent='Working…';
  detail.querySelectorAll('button').forEach(b=>b.disabled=true);
  try {
    const data=await request('button',{action,control},endpointErrors);
    if (id!==endpointRequest || !$('endpointDialog').open) return;
    if (action==='revoke') {
      row.dataset.label='Create URL';
      collapseEndpoint();
      row.focus();
      return;
    }
    row.dataset.label='Show URL';
    endpointUrl=data.url;
    const level=endpointLevels[control];
    $('endpointLevel').hidden=!level;
    if (level) {
      [$('endpointLevelName').textContent,$('endpointUnit').textContent,$('endpointPercent').min,$('endpointPercent').max]=level;
      $('endpointPercent').step=level[5] || 1;
      if (action==='show') $('endpointPercent').value=control==='music-volume' && music ? music.volume : level[4];
    }
    detail.querySelectorAll('button').forEach(b=>b.disabled=false);
    showEndpointUrl();
    if (action==='rotate') $('buttonInfo').textContent='Old URL disabled. Update your button.';
    detail.scrollIntoView({block:'nearest'});
  } catch (e) {
    if (id!==endpointRequest) return;
    $('buttonInfo').textContent=e.message;
    detail.scrollIntoView({block:'nearest'});
  }
}

function endpointButton([control,title,hint],enabled) {
  const row=document.createElement('button');
  row.className='endpointRow';
  row.dataset.control=control;
  row.setAttribute('aria-expanded','false');
  row.setAttribute('aria-controls','endpointDetail');
  const state=document.createElement('span');
  state.textContent=row.dataset.label=enabled ? 'Show URL' : 'Create URL';
  row.append(title,state);
  row.insertAdjacentHTML('beforeend',icon('down'));
  row.onclick=()=>{
    const closing=endpointRow===row;
    collapseEndpoint();
    if (closing) return;
    endpointRow=row;
    row.setAttribute('aria-expanded','true');
    state.textContent='Hide';
    $('endpointHint').textContent=hint;
    $('endpointLevel').hidden=true;
    row.after($('endpointDetail'));
    $('endpointDetail').hidden=false;
    manageEndpoint(row,'show');
  };
  return row;
}

$('openEndpoints').onclick=async()=>{
  collapseEndpoint();
  const id=endpointRequest;
  const list=$('endpointList');
  list.replaceChildren();
  $('haPanel').hidden=$('adminPanel').hidden=true;
  setupAdmin(false);
  $('endpointStatus').textContent='Loading…';
  $('endpointDialog').showModal();
  $('endpointDialog').scrollTop=0;
  try {
    const state=await request('button',{action:'list'},endpointErrors);
    if (id!==endpointRequest || !$('endpointDialog').open) return;
    $('endpointStatus').textContent='';
    $('haPanel').hidden=$('adminPanel').hidden=false;
    for (const [title,symbol,items] of endpointGroups) {
      const section=document.createElement('section');
      const heading=document.createElement('h2');
      heading.innerHTML=icon(symbol);
      heading.append(title);
      section.append(heading);
      if (state[items[0][0]]==null) {
        const note=document.createElement('div');
        note.className='muted';
        note.textContent=title==='Screen' ? 'Screen controls are available on Raspberry Pi.' : title+' is unavailable.';
        section.append(note);
      } else for (const item of items) section.append(endpointButton(item,state[item[0]]));
      list.append(section);
    }
  } catch (e) { if (id===endpointRequest) $('endpointStatus').textContent=e.message; }
};
$('closeEndpoints').onclick=()=>$('endpointDialog').close();
$('endpointDialog').onclose=collapseEndpoint;
$('renewButton').onclick=()=>{
  if (window.confirm('Replace this URL? Buttons using the old URL will stop working.')) manageEndpoint(endpointRow,'rotate');
};
$('revokeButton').onclick=()=>{
  if (window.confirm('Disable this URL? Buttons using it will stop working.')) manageEndpoint(endpointRow,'revoke');
};
async function copyEndpointText(field,status,label) {
  const id=endpointRequest;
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
  if (id===endpointRequest) status.textContent=copied ? label+' copied.' : 'Select and copy the '+label+' above.';
}
$('copyButton').onclick=()=>copyEndpointText($('buttonUrl'),$('buttonInfo'),'URL');
$('haCopy').onclick=()=>copyEndpointText($('haYaml'),$('haStatus'),'YAML');
$('haCopyExample').onclick=()=>copyEndpointText($('haSnippet'),$('haCopied'),'Example');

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
    m.playing && video?.active ? 'Waiting for the video' :
    m.playing && slot?.solo ? 'Waiting for the chickens' :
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
  updateQueue();
  updateElapsed();
}
// The position sliders follow playback unless someone is dragging them.
let trackSeek = null, videoSeek = null;
function updateElapsed() {
  if (!music) return;
  let elapsed = music.elapsed || 0;
  if (music.playing && !video?.active && !slot?.solo) elapsed += (performance.now()-musicAt)/1000;
  const total = music.duration>0 ? music.duration : 0;
  if (total) elapsed = Math.min(elapsed,total);
  const slider = $('trackPosition');
  // Seeking needs the length, which the fireplace measures after a track is added.
  slider.disabled = !total || !music.current;
  slider.max = total || 1;
  $('total').textContent = total ? clock(total) : '';
  if (trackSeek.active) return;
  slider.value = elapsed;
  paint(slider);
  const text = clock(elapsed);
  if ($('elapsed').textContent!==text) $('elapsed').textContent = text;
  slider.setAttribute('aria-valuetext',text+(total ? ' of '+clock(total) : ''));
}
// `commit` sends the new position and resolves once the state reflects it.
function seekBar(slider,label,commit,update) {
  const state = {active:false};
  let committing = false;
  // A click on the current position fires no change event. Let go after it.
  const release = () => setTimeout(() => { if (!committing) state.active = false; },0);
  slider.addEventListener('pointerdown',() => { state.active = true; });
  slider.addEventListener('pointerup',release);
  slider.addEventListener('pointercancel',release);
  slider.addEventListener('blur',release);
  slider.oninput = () => {
    state.active = true;
    paint(slider);
    label.textContent = clock(slider.valueAsNumber);
  };
  slider.onchange = async () => {
    state.active = committing = true;
    await commit(slider.valueAsNumber);
    state.active = committing = false;
    update();
  };
  return state;
}
trackSeek = seekBar($('trackPosition'),$('elapsed'),async position => {
  if (await musicCommand('seek',Math.round(position*1000)) && music) {
    // Show the new position at once instead of waiting for the next status.
    music.elapsed = position;
    musicAt = performance.now();
  }
},updateElapsed);
function sourceLabel(source) {
  if (!source || source==='library') return 'Whole library';
  if (source.startsWith('artist:')) return 'Artist · '+(source.slice(7) || 'Unknown artist');
  if (source.startsWith('album:')) return 'Album · '+source.slice(6);
  const playlist = library.playlists.find(p=>String(p.id)===source);
  return playlist ? 'Playlist · '+playlist.name : 'Playlist';
}
// The source and a short preview of what plays next.
function updateQueue() {
  if (!music) return;
  $('sourceName').textContent = sourceLabel(music.source);
  const next = (music.next || []).map(id=>tracksById.get(id)).filter(Boolean).slice(0,3);
  const key = next.map(t=>t.id+t.title+t.artist).join('|');
  const list = $('nextList');
  if (list.dataset.key!==key) {
    list.replaceChildren(...next.map(t=>{
      const item = document.createElement('li');
      const button = document.createElement('button');
      button.append(text('span',t.title),text('span',t.artist,'muted'));
      button.title = 'Play now';
      button.onclick = () => musicCommand('play',t.id);
      item.append(button);
      return item;
    }));
    list.dataset.key = key;
  }
  $('upNext').hidden = !next.length;
  for (const row of $('items').querySelectorAll('li.track'))
    row.classList.toggle('current',Number(row.dataset.id)===music.current);
}
function text(tag,value,className) {
  const node = document.createElement(tag);
  node.textContent = value;
  node.dir = 'auto';
  if (className) node.className = className;
  return node;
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
$('playingFrom').onclick = () => {
  const source = music?.source || 'library';
  if (source.startsWith('artist:')) openLibrary({tab:'artists',detail:{kind:'artist',key:source.slice(7)}});
  else if (source.startsWith('album:')) openLibrary({tab:'albums',detail:{kind:'album',key:source.slice(6)}});
  else if (source!=='library') openLibrary({tab:'playlists',detail:{kind:'playlist',key:Number(source)}});
  else openLibrary({tab:'tracks',detail:null});
};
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
// Library: browse by track, artist, album or playlist. Lists render in chunks
// while they scroll, so a large library stays quick on a phone.
let libraryLoad = null, libraryAgain = false, dragging = false;
let currentTracks = [], detailSource = 'library';
// Resolves once the newest library has loaded, including a reload requested
// while one was already in flight.
function loadLibrary() {
  if (libraryLoad) {
    libraryAgain = true;
    return libraryLoad;
  }
  libraryLoad = (async () => {
    const session = connection;
    try {
      do {
        libraryAgain = false;
        const data = await request('library');
        if (session!==connection || !data) return;
        library = data;
        tracksById = new Map(data.tracks.map(t=>[t.id,t]));
        renderLibrary(true);
        if (music) updateMusic(music,audioAvailable);
      } while (libraryAgain);
    } catch (e) { if (session===connection) report(e); }
    finally { libraryLoad = null; }
  })();
  return libraryLoad;
}
const lower = value => (value||'').toLocaleLowerCase();
const plural = (n,word) => n+' '+word+(n===1 ? '' : 's');
function byTitle(a,b) { return lower(a.title).localeCompare(lower(b.title)) || a.file.localeCompare(b.file); }
// The order the fireplace plays an artist or album in.
function albumOrder(a,b) {
  return lower(a.album).localeCompare(lower(b.album)) || (a.number||1e9)-(b.number||1e9) || byTitle(a,b);
}
function sortedTracks(order) {
  const compare = {
    artist:(a,b) => lower(a.artist).localeCompare(lower(b.artist)) || albumOrder(a,b),
    added:(a,b) => b.added-a.added || b.id-a.id,
    duration:(a,b) => b.duration-a.duration || byTitle(a,b)
  }[order] || byTitle;
  return [...library.tracks].sort(compare);
}
function matches(t,query) {
  return !query || [t.title,t.artist,t.album,t.file].some(value=>lower(value).includes(query));
}
function totalTime(tracks) {
  const seconds = tracks.reduce((sum,t)=>sum+Math.max(0,t.duration||0),0);
  return seconds ? clock(seconds) : '';
}
function describeTrack(t,omit) {
  return [omit==='artist' ? '' : t.artist,omit==='album' ? '' : t.album,t.duration>=0 ? clock(t.duration) : '',
          t.source||t.url ? 'yt-dlp' : ''].filter(Boolean).join(' · ');
}
function groups(key) {
  const found = new Map();
  for (const t of library.tracks) {
    if (key==='album' && !t.album) continue;
    let group = found.get(t[key]);
    if (!group) found.set(t[key],group = {name:t[key],tracks:[],artists:new Set(),albums:new Set()});
    group.tracks.push(t);
    group.artists.add(t.artist);
    if (t.album) group.albums.add(t.album);
  }
  // Tracks without an artist come last.
  return [...found.values()].sort((a,b)=>!a.name-!b.name || lower(a.name).localeCompare(lower(b.name)));
}
// The title and detail line of a list row.
function labels(title,line) {
  const box = document.createElement('span');
  box.className = 'text';
  box.append(text('strong',title),text('span',line,'muted sub'));
  return box;
}
function iconButton(node,action,label,onclick) {
  node.title = label;
  node.setAttribute('aria-label',label);
  node.innerHTML = icon(action);
  if (onclick) node.onclick = onclick;
  return node;
}

// Rows are added as the sentinel at the end of the list comes into view.
const chunk = 120;
let listItems = [], listMake = null, listShown = 0;
const sentinel = document.createElement('li');
sentinel.className = 'sentinel';
sentinel.setAttribute('aria-hidden','true');
const listObserver = new IntersectionObserver(entries=>{
  if (entries.some(e=>e.isIntersecting)) appendRows(chunk);
},{root:$('libraryBody'),rootMargin:'0px 0px 800px 0px'});
function appendRows(count) {
  sentinel.remove();
  const end = Math.min(listItems.length,listShown+count);
  const fragment = document.createDocumentFragment();
  for (let i=listShown; i<end; i++) fragment.append(listMake(listItems[i]));
  listShown = end;
  $('items').append(fragment);
  if (listShown<listItems.length) {
    $('items').append(sentinel);
    // A fresh observation reports at once if the sentinel is still near the view.
    listObserver.unobserve(sentinel);
    listObserver.observe(sentinel);
  }
}
function fillList(items,make,keep,reveal) {
  const body = $('libraryBody');
  const top = body.scrollTop;
  let count = keep ? Math.max(listShown,chunk) : chunk;
  const playing = item => (item.id ?? item.t?.id)===music?.current;
  // Jump to the playing track, unless that would render a huge list at once.
  const at = reveal && music ? items.findIndex(playing) : -1;
  if (at>=0 && at<600) count = Math.max(count,at+chunk/2);
  listItems = items;
  listMake = make;
  listShown = 0;
  $('items').replaceChildren();
  appendRows(count);
  if (keep) body.scrollTop = top;
  if (at>=0 && at<600) $('items').querySelector('li.current')?.scrollIntoView({block:'center'});
}

function renderLibrary(keep=false,reveal=false) {
  $('trackTotal').textContent = library.tracks.length;
  $('playlistTotal').textContent = library.playlists.length || '';
  $('usage').textContent = size(library.bytes)+' of music'+(library.free!=null ? ' · '+size(library.free)+' free' : '');
  if (!$('libraryDialog').open || dragging) return;
  for (const tab of document.querySelectorAll('[data-tab]'))
    tab.setAttribute('aria-selected',tab.dataset.tab===view.tab ? 'true' : 'false');
  const query = lower($('search').value.trim());
  let playlist = null, members = null;
  if (view.detail?.kind==='playlist') {
    playlist = library.playlists.find(p=>p.id===view.detail.key);
    if (!playlist) view.detail = null;
  } else if (view.detail) {
    members = library.tracks.filter(t=>t[view.detail.kind]===view.detail.key).sort(albumOrder);
    if (!members.length) view.detail = null;
  }
  const detail = view.detail;
  const trackTab = view.tab==='tracks' && !detail;
  const trackList = trackTab || (detail && detail.kind!=='playlist');
  if (!trackList && selecting) { selecting = false; selection.clear(); addingTo = null; }
  $('detail').hidden = !detail;
  $('detailActions').hidden = !(trackTab || detail) || !!addingTo;
  for (const id of ['addTracks','renamePlaylist','deletePlaylist']) $(id).hidden = detail?.kind!=='playlist';
  $('sort').hidden = !trackTab;
  $('trackTools').hidden = !trackTab || !!addingTo;
  $('newPlaylist').hidden = view.tab!=='playlists' || !!detail;
  $('selectMode').hidden = !trackList || !!addingTo;
  $('selectMode').setAttribute('aria-pressed',selecting);
  $('selectMode').textContent = selecting ? 'Cancel' : 'Select';
  $('dragHint').hidden = detail?.kind!=='playlist' || playlist.tracks.length<2;
  $('dragHint').textContent = query ? 'Clear the search to reorder by dragging.' : 'Drag ≡ to reorder, or use ⋯ to move a track.';
  const target = addingTo && library.playlists.find(p=>p.id===addingTo);
  $('addingTo').hidden = !target;
  if (target) $('addingTo').textContent = 'Choose tracks to add to “'+target.name+'”.';
  $('search').placeholder = detail ? 'Search in this '+detail.kind :
    {tracks:'Search title, artist or album',artists:'Search artists',albums:'Search albums or artists',
     playlists:'Search playlists'}[view.tab];
  let empty = '';
  currentTracks = [];
  if (detail?.kind==='playlist') {
    detailSource = String(playlist.id);
    const entries = playlist.tracks.map((id,index)=>({t:tracksById.get(id),index})).filter(e=>e.t);
    $('back').textContent = '← Playlists';
    $('detailTitle').textContent = playlist.name;
    $('detailInfo').textContent = [plural(entries.length,'track'),totalTime(entries.map(e=>e.t))].filter(Boolean).join(' · ');
    const shown = entries.filter(e=>matches(e.t,query));
    const draggable = !query && entries.length>1;
    fillList(shown,e=>entryRow(e.t,e.index,playlist,draggable),keep,reveal);
    empty = entries.length ? 'No tracks match your search.' : 'This playlist is empty. Tap Add tracks to fill it.';
    $('playAll').disabled = $('shuffleAll').disabled = !entries.length;
  } else if (detail) {
    detailSource = detail.kind+':'+detail.key;
    const artists = new Set(members.map(t=>t.artist));
    const albums = new Set(members.map(t=>t.album).filter(Boolean));
    $('back').textContent = detail.kind==='artist' ? '← Artists' : '← Albums';
    $('detailTitle').textContent = detail.key || 'Unknown artist';
    $('detailInfo').textContent = [detail.kind==='album' ? (artists.size===1 ? [...artists][0] : 'Various artists') : '',
      plural(members.length,'track'),detail.kind==='artist' && albums.size ? plural(albums.size,'album') : '',
      totalTime(members)].filter(Boolean).join(' · ');
    currentTracks = members.filter(t=>matches(t,query));
    fillList(currentTracks,t=>trackRow(t,{source:detailSource,omit:detail.kind}),keep,reveal);
    empty = 'No tracks match your search.';
    $('playAll').disabled = $('shuffleAll').disabled = false;
  } else if (view.tab==='tracks') {
    detailSource = 'library';
    currentTracks = sortedTracks($('sort').value).filter(t=>matches(t,query));
    fillList(currentTracks,t=>trackRow(t,{source:'library'}),keep,reveal);
    empty = library.tracks.length ? 'No tracks match your search.' : 'No tracks yet. Upload MP3s or download them with yt-dlp.';
    $('playAll').disabled = $('shuffleAll').disabled = !library.tracks.length;
  } else if (view.tab==='playlists') {
    const shown = library.playlists.filter(p=>lower(p.name).includes(query));
    fillList(shown,playlistRow,keep);
    empty = library.playlists.length ? 'No playlists match your search.' :
      'No playlists yet. Create one, then add tracks to it.';
  } else {
    const kind = view.tab==='artists' ? 'artist' : 'album';
    const shown = groups(kind).filter(g=>lower(g.name || 'Unknown artist').includes(query) ||
      (kind==='album' && [...g.artists].some(a=>lower(a).includes(query))));
    fillList(shown,g=>groupRow(g,kind),keep);
    empty = library.tracks.length ? 'Nothing matches your search.' :
      kind==='artist' ? 'No artists yet.' : 'No albums yet. Albums come from the MP3 tags.';
  }
  $('emptyItems').hidden = listItems.length>0;
  $('emptyItems').textContent = empty;
  updateSelection();
}

function trackRow(t,context) {
  const item = document.createElement('li');
  item.className = 'track';
  item.dataset.id = t.id;
  item.classList.toggle('current',music?.current===t.id);
  const main = document.createElement('button');
  main.className = 'info';
  main.append(labels(t.title,describeTrack(t,context.omit)));
  item.append(main);
  if (selecting) {
    const mark = document.createElement('span');
    mark.className = 'check';
    mark.setAttribute('aria-hidden','true');
    main.prepend(mark);
    main.setAttribute('role','checkbox');
    const update = () => {
      main.setAttribute('aria-checked',selection.has(t.id));
      item.classList.toggle('selected',selection.has(t.id));
    };
    update();
    main.onclick = () => {
      if (selection.has(t.id)) selection.delete(t.id);
      else selection.add(t.id);
      update();
      updateSelection();
    };
    return item;
  }
  main.title = 'Play';
  main.onclick = () => playIn(context.source,t.id);
  const more = iconButton(document.createElement('button'),'more','More for '+t.title,() => openMenu(t,context));
  more.className = 'iconBtn';
  item.append(more);
  return item;
}
function entryRow(t,index,playlist,draggable) {
  const item = trackRow(t,{source:String(playlist.id),index,playlist:playlist.id});
  item.classList.add('entry');
  if (draggable) {
    const handle = iconButton(document.createElement('button'),'grip','Drag to reorder '+t.title);
    handle.className = 'iconBtn handle';
    handle.onpointerdown = event => startDrag(event,item,index,playlist.id);
    item.prepend(handle);
  }
  return item;
}
function groupRow(group,kind) {
  const item = document.createElement('li');
  const source = kind+':'+group.name;
  item.classList.toggle('current',music?.source===source);
  const main = document.createElement('button');
  main.className = 'info';
  const name = group.name || 'Unknown artist';
  const line = kind==='artist' ?
    [plural(group.tracks.length,'track'),group.albums.size ? plural(group.albums.size,'album') : ''] :
    [group.artists.size===1 ? [...group.artists][0] || 'Unknown artist' : 'Various artists',plural(group.tracks.length,'track')];
  main.append(labels(name,line.filter(Boolean).join(' · ')));
  main.onclick = () => openDetail(kind,group.name);
  const play = iconButton(document.createElement('button'),'resume','Play '+name,() => playAll(source,false));
  play.className = 'iconBtn';
  item.append(main,play);
  return item;
}
function playlistRow(p) {
  const item = document.createElement('li');
  item.classList.toggle('current',music?.source===String(p.id));
  const main = document.createElement('button');
  main.className = 'info';
  const members = p.tracks.map(id=>tracksById.get(id)).filter(Boolean);
  main.append(labels(p.name,[plural(members.length,'track'),totalTime(members)].filter(Boolean).join(' · ')));
  main.onclick = () => openDetail('playlist',p.id);
  const play = iconButton(document.createElement('button'),'resume','Play '+p.name,() => playAll(String(p.id),false));
  play.className = 'iconBtn';
  play.disabled = !members.length;
  item.append(main,play);
  return item;
}

function showView(next) {
  view = next;
  selecting = false;
  selection.clear();
  addingTo = null;
  $('search').value = '';
  renderLibrary();
  $('libraryBody').scrollTop = 0;
}
function openDetail(kind,key) {
  showView({tab:{artist:'artists',album:'albums',playlist:'playlists'}[kind],detail:{kind,key}});
}
function openLibrary(target) {
  if (target) {
    view = target;
    selecting = false;
    selection.clear();
    addingTo = null;
    $('search').value = '';
  }
  $('libraryError').textContent = '';
  if (!$('libraryDialog').open) $('libraryDialog').showModal();
  renderLibrary(false,!!target);
  loadLibrary();
}
for (const tab of document.querySelectorAll('[data-tab]'))
  tab.onclick = () => showView({tab:tab.dataset.tab,detail:null});
$('back').onclick = () => showView({tab:view.tab,detail:null});
$('search').oninput = () => renderLibrary();
$('sort').onchange = () => renderLibrary();
$('openLibrary').onclick = () => openLibrary();
$('closeLibrary').onclick = () => $('libraryDialog').close();
$('rescan').onclick = async () => {
  $('rescan').disabled = true;
  await libraryCommand('library',{action:'rescan'});
  $('rescan').disabled = false;
};

// Playback from the library. The source decides what plays after the track.
async function playIn(source,id) {
  if (music?.source!==source && !await musicCommand('source',source)) return;
  musicCommand('play',id ?? '');
}
async function playAll(source,shuffle) {
  if (!!music?.shuffle!==shuffle && !await musicCommand('shuffle',shuffle ? 1 : 0)) return;
  if (!await musicCommand('source',source)) return;
  musicCommand('play');
}
$('playAll').onclick = () => playAll(detailSource,false);
$('shuffleAll').onclick = () => playAll(detailSource,true);

function confirmAction(title,body,label,action) {
  $('confirmTitle').textContent = title;
  $('confirmBody').textContent = body;
  $('confirmBody').classList.toggle('long',body.includes('\n'));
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
    await loadLibrary();
    return result;
  } catch (e) {
    if ($(target).closest('dialog')?.open) $(target).textContent = e.message;
    else report(e);
    return undefined;
  } finally { --pending; refresh(); }
}
// Keep each request below the remote's 2048-byte limit.
function chunks(ids,count=150) {
  const parts = [];
  for (let i=0; i<ids.length; i+=count) parts.push(ids.slice(i,i+count));
  return parts;
}
function confirmDelete(ids) {
  const one = ids.length===1 && tracksById.get(ids[0]);
  confirmAction(one ? 'Delete track?' : 'Delete '+ids.length+' tracks?',
    (one ? '“'+one.title+'” will be' : 'These tracks will be')+' deleted from the fireplace and removed from every playlist.',
    'Delete',async () => {
      for (const part of chunks(ids)) {
        const done = await libraryCommand('library',{action:'delete',ids:part.join(',')},
          {403:'Only an admin can delete music.',404:'These tracks were already deleted.',500:'Fireplace can’t delete some files. Check the music folder’s permissions.'});
        if (done===undefined) return;
      }
      if (selecting) endSelection();
    });
}

function openMenu(t,context) {
  $('menuTitle').textContent = t.title;
  $('menuInfo').textContent = describeTrack(t);
  const items = [];
  const add = (label,run,className) => {
    const button = document.createElement('button');
    button.textContent = label;
    if (className) button.className = className;
    button.onclick = () => { $('trackMenu').close(); run(); };
    items.push(button);
  };
  add('Play',() => playIn(context.source,t.id));
  add('Add to playlist…',() => pickPlaylist([t.id],t.title));
  if (context.omit!=='artist') add('Go to artist',() => openDetail('artist',t.artist));
  if (t.album && context.omit!=='album') add('Go to album',() => openDetail('album',t.album));
  const link = document.createElement('a');
  link.href = '/api/download?id='+t.id;
  link.setAttribute('download','');
  link.textContent = 'Download MP3';
  link.onclick = () => $('trackMenu').close();
  items.push(link);
  add('Edit details',() => editTrack(t));
  const playlist = context.playlist!==undefined && library.playlists.find(p=>p.id===context.playlist);
  if (playlist) {
    const i = context.index, last = playlist.tracks.length-1;
    const move = to => libraryCommand('playlist',{action:'move',id:playlist.id,from:i,to},playlistErrors);
    if (i>0) {
      add('Move to top',() => move(0));
      add('Move up',() => move(i-1));
    }
    if (i<last) {
      add('Move down',() => move(i+1));
      add('Move to bottom',() => move(last));
    }
    add('Remove from playlist',() => libraryCommand('playlist',{action:'remove',id:playlist.id,index:i},playlistErrors));
  }
  if (trusted()) add('Delete from library…',() => confirmDelete([t.id]),'danger');
  $('menuItems').replaceChildren(...items);
  $('trackMenu').showModal();
}
$('closeMenu').onclick = () => $('trackMenu').close();

// Drag a playlist entry by its handle. Works with a mouse and on touch screens.
function startDrag(event,item,from,playlist) {
  if (event.button>0) return;
  event.preventDefault();
  const handle = event.currentTarget;
  handle.setPointerCapture(event.pointerId);
  const body = $('libraryBody');
  const marker = document.createElement('li');
  marker.className = 'dropMarker';
  marker.setAttribute('aria-hidden','true');
  let target = from, y = event.clientY, frame = 0;
  dragging = true;
  item.classList.add('dragging');
  const place = () => {
    const others = [...$('items').querySelectorAll('li.entry')].filter(row=>row!==item);
    let position = others.length;
    for (let i=0; i<others.length; i++) {
      const box = others[i].getBoundingClientRect();
      if (y<box.top+box.height/2) { position = i; break; }
    }
    target = position;
    if (position<others.length) others[position].before(marker);
    else (others.at(-1) || item).after(marker);
  };
  // Scroll while the pointer rests near the top or bottom edge.
  const scroll = () => {
    const box = body.getBoundingClientRect();
    const edge = 56;
    const speed = y<box.top+edge ? -(box.top+edge-y)/4 : y>box.bottom-edge ? (y-box.bottom+edge)/4 : 0;
    if (speed) {
      body.scrollTop += speed;
      place();
    }
    frame = requestAnimationFrame(scroll);
  };
  const move = e => { y = e.clientY; place(); };
  const finish = commit => {
    cancelAnimationFrame(frame);
    handle.removeEventListener('pointermove',move);
    handle.onpointerup = handle.onpointercancel = null;
    marker.remove();
    item.classList.remove('dragging');
    dragging = false;
    if (commit && target!==from)
      libraryCommand('playlist',{action:'move',id:playlist,from,to:target},playlistErrors);
    else renderLibrary(true);
  };
  handle.addEventListener('pointermove',move);
  handle.onpointerup = () => finish(true);
  handle.onpointercancel = () => finish(false);
  place();
  frame = requestAnimationFrame(scroll);
}

// Select several tracks to add them to a playlist or delete them together.
function updateSelection() {
  $('selectionBar').hidden = !selecting;
  if (!selecting) return;
  const count = selection.size;
  $('selectionCount').textContent = count ? plural(count,'track')+' selected' : 'Tap tracks to select them';
  $('bulkAdd').disabled = $('bulkDelete').disabled = !count;
  const target = addingTo && library.playlists.find(p=>p.id===addingTo);
  $('bulkAdd').textContent = target ? 'Add to “'+target.name+'”' : 'Add to playlist';
  $('bulkDelete').hidden = !!target || !trusted();
  const all = currentTracks.length>0 && currentTracks.every(t=>selection.has(t.id));
  $('selectAll').textContent = all ? 'Select none' : 'Select all';
  $('selectAll').disabled = !currentTracks.length;
}
function endSelection() {
  const back = addingTo;
  selecting = false;
  selection.clear();
  addingTo = null;
  if (back!==null) {
    view = {tab:'playlists',detail:{kind:'playlist',key:back}};
    $('search').value = '';
  }
  renderLibrary(back===null);
}
$('selectMode').onclick = () => {
  if (selecting) return endSelection();
  selecting = true;
  selection.clear();
  renderLibrary(true);
};
$('selectAll').onclick = () => {
  const all = currentTracks.every(t=>selection.has(t.id));
  for (const t of currentTracks) {
    if (all) selection.delete(t.id);
    else selection.add(t.id);
  }
  renderLibrary(true);
};
$('selectDone').onclick = endSelection;
$('bulkDelete').onclick = () => confirmDelete([...selection]);
$('bulkAdd').onclick = async () => {
  const ids = [...selection];
  if (addingTo===null) return pickPlaylist(ids);
  $('bulkAdd').disabled = true;
  if (await addTo(addingTo,ids,'libraryError')) endSelection();
  else updateSelection();
};
$('addTracks').onclick = () => {
  const playlist = view.detail.key;
  showView({tab:'tracks',detail:null});
  addingTo = playlist;
  selecting = true;
  renderLibrary();
};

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

const playlistErrors = {400:'Enter a name with up to 60 characters.',404:'This playlist no longer exists.',
                        409:'You can have up to 100 playlists.'};
async function addTo(id,ids,target) {
  for (const part of chunks(ids)) {
    const added = await libraryCommand('playlist',{action:'add',id,tracks:part.join(',')},
      {400:'Some tracks are no longer in the library.',404:'This playlist no longer exists.',
       409:'A playlist can hold up to 1000 tracks.'},target);
    if (added===undefined) return false;
  }
  lastPlaylist = Number(id);
  return true;
}
function pickPlaylist(ids,label) {
  picking = ids;
  $('pickerTrack').textContent = label || plural(ids.length,'track');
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
    if (!await addTo(id,picking,'pickerError')) return;
    $('playlistPicker').close();
    if (selecting) endSelection();
  } finally { $('addToPlaylist').disabled = false; }
};
$('cancelPicker').onclick = () => $('playlistPicker').close();

$('renamePlaylist').onclick = () => {
  const playlist = library.playlists.find(p=>p.id===view.detail?.key);
  const name = playlist && window.prompt('Rename playlist',playlist.name);
  if (name) libraryCommand('playlist',{action:'rename',id:playlist.id,name},playlistErrors);
};
$('deletePlaylist').onclick = () => {
  const playlist = library.playlists.find(p=>p.id===view.detail?.key);
  if (playlist) confirmAction('Delete playlist?','“'+playlist.name+'” will be deleted. Its tracks stay in your library.',
    'Delete',() => libraryCommand('playlist',{action:'delete',id:playlist.id},playlistErrors));
};
$('newPlaylist').onsubmit = async event => {
  event.preventDefault();
  const created = await libraryCommand('playlist',{action:'create',name:$('playlistName').value},playlistErrors);
  if (!created) return;
  $('playlistName').value = '';
  openDetail('playlist',created.id);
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
      data.again = Date.now()+data.pause*1000;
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
const activeJobs = ['queued','downloading','converting'];
const videoJobLabels = {converting:'Finishing the video',added:'Added to your videos',duplicate:'Already in your videos'};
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
  renderPause(s);
  renderTools(s);
  $('queueForm').hidden = !installed;
  $('videoSource').disabled = $('videoQueue').disabled = !installed;
  $('videoHint').textContent = installed ? 'Saved in your video library. Only download content you have the right to download.' :
    'Install yt-dlp under “yt-dlp downloads” first.';
  renderJobs(s.jobs);
}
// YouTube blocks a computer that asks too often. Its downloads wait, and those of other sites don't.
const pauseEnd = () => new Date(yt.again).toLocaleTimeString([],{hour:'2-digit',minute:'2-digit'});
function renderPause(s) {
  const waiting = s.jobs.some(j=>j.waits);
  $('youtubePause').hidden = !waiting;
  $('youtubePause').textContent = !waiting ? '' : 'YouTube is blocking downloads for now. Next try at '+pauseEnd()+'.'+
    (s.detected && !s.tools.runtime?.ok ? ' It also needs Deno, which is missing on the fireplace computer.' : '')+
    (s.cookies.state==='none' ? ' If this happens often, you can add the cookies of a spare YouTube account at '+s.cookies.path+'.' : '');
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
    else add('missing',name,'required to save and play downloads. Install it with “brew install ffmpeg” on a Mac or “sudo apt install ffmpeg” on the Pi.');
  }
  const js = t.runtime;
  if (js && js.ok) add('ok','JavaScript runtime',[js.name,js.version].filter(Boolean).join(' ')+' · '+js.path);
  else if (js) add('warn','JavaScript runtime',js.name+' '+js.version+' is too old. YouTube needs Deno 2.3 or Node 22 or later.');
  else add('missing','Deno','required for YouTube and some other sites. '+
    (s.platform==='yt-dlp_macos' ? 'Install it with “brew install deno”.' : 'Install version 2.3 or later from deno.com.'));
  // Without the file there is nothing to say.
  const cookies = {ok:'used only when YouTube blocks a download without them.',incomplete:'the file contains no YouTube login. Export it while you are logged in to YouTube.',
                   expired:'expired. Export them again.',stale:'YouTube no longer accepts them. Export them again.',unreadable:'Fireplace can’t read '+s.cookies.path+'.'}[s.cookies.state];
  if (cookies) add(s.cookies.state==='ok' ? 'ok' : 'warn','YouTube cookies',cookies);
  const again = document.createElement('li');
  const button = document.createElement('button');
  button.className = 'small';
  button.textContent = 'Check again';
  button.onclick = () => ytCommand({action:'detect'});
  again.append(button);
  rows.push(again);
  $('tools').replaceChildren(...rows);
}
// Music and videos share one queue. Each card lists its own downloads.
function renderJobs(all) {
  jobList(all,'audio',$('jobs'));
  jobList(all,'video',$('videoJobs'));
  const finished = kind => all.some(j=>(j.kind || 'audio')===kind && !activeJobs.includes(j.state));
  const count = all.filter(j=>j.kind!=='video').length;
  $('jobSummary').hidden = !count;
  $('jobCount').textContent = plural(count,'download');
  $('clearJobs').disabled = !finished('audio');
  $('clearVideoJobs').hidden = !finished('video');
}
function jobList(all,kind,target) {
  const movie = kind==='video', message = movie ? 'videoMessage' : 'ytdlpMessage';
  const list = all.filter(j=>(j.kind || 'audio')===kind).reverse();
  let position = 0;
  const queuePositions = new Map(all.filter(j=>j.state==='queued' && !j.waits).map(j=>[j.id,++position]));
  target.replaceChildren(...list.map(j=>{
    const item = document.createElement('li');
    item.dataset.state = j.state;
    const info = document.createElement('div');
    info.className = 'info';
    const title = document.createElement('strong');
    title.dir = 'auto';
    title.textContent = j.title || j.url;
    const line = document.createElement('span');
    line.className = 'muted sub';
    let detail = (movie && videoJobLabels[j.state]) || jobLabels[j.state] || j.state;
    if (j.waits) detail = 'Waits for YouTube until '+pauseEnd();
    else if (j.state==='queued') detail += ' · '+queuePositions.get(j.id)+' in line';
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
    const active = activeJobs.includes(j.state);
    if (movie && j.state==='added' && videos.videos.some(v=>v.id===j.track))
      button('resume','Play on the fire',() => videoCommand({action:'play',id:j.track}));
    if (!movie && j.state==='added' && tracksById.has(j.track)) button('resume','Play',() => musicCommand('play',j.track));
    if (j.state!=='queued') button('output','Show output',() => showOutput(j.id,title.textContent));
    if (j.waits) button('retry','Try now',() => ytCommand({action:'resume'},{},message));
    if (active) button('cancel','Cancel',() => ytCommand({action:'cancel',id:j.id},{409:'This download already finished.'},message));
    else {
      button('retry','Try again',() => ytCommand({action:'retry',id:j.id},{412:'Install yt-dlp first.'},message));
      button('remove','Remove from list',() => ytCommand({action:'remove',id:j.id},{},message));
    }
    item.append(info,actions);
    return item;
  }));
}
// Returns the response, or undefined after showing the error.
async function ytCommand(data,errors={},target='ytdlpMessage') {
  ++pending;
  ++version;
  $(target).textContent = '';
  try { return await request('ytdlp',data,{404:'This download is no longer in the list.',
                                           409:'Another yt-dlp task is running. Try again when it finishes.',...errors}); }
  catch (e) { $(target).textContent = e.message; return undefined; }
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
  'Fireplace deletes the installed yt-dlp and forgets its GitHub address. Your music, videos and the download list stay.',
  'Remove',() => ytCommand({action:'uninstall'}));
$('clearJobs').onclick = () => ytCommand({action:'clear',kind:'audio'});
$('ytdlpTaskLog').onclick = () => showOutput(0,'Last install or update check');
const queueErrors = {400:'Enter a full http or https URL.',409:'This URL is already in the queue.',412:'Install yt-dlp first.',
  413:'This URL is too long.',429:'The queue is full. Wait for some downloads to finish.'};
async function queueUrl(kind,field,button,target) {
  button.disabled = true;
  const queued = await ytCommand({action:'queue',kind,url:field.value.trim()},queueErrors,target);
  button.disabled = false;
  if (queued!==undefined) field.value = '';
}
$('queueForm').onsubmit = event => {
  event.preventDefault();
  queueUrl('audio',$('videoUrl'),$('queueButton'),'ytdlpMessage');
};

// Videos: a searchable library, and controls for the one open on the fireplace.
$('videoForm').onsubmit = event => {
  event.preventDefault();
  queueUrl('video',$('videoSource'),$('videoQueue'),'videoMessage');
};
$('clearVideoJobs').onclick = () => ytCommand({action:'clear',kind:'video'},{},'videoMessage');
let videosLoading = false;
async function loadVideos() {
  if (videosLoading) return;
  videosLoading = true;
  const session = connection;
  try {
    const data = await request('videos');
    if (session!==connection || !data) return;
    videos = data;
    renderVideos();
    if (yt.jobs) renderJobs(yt.jobs);
  } catch (e) { if (session===connection) report(e); }
  finally { videosLoading = false; }
}
function renderVideos() {
  const words = lower($('videoSearch').value).split(/\s+/).filter(Boolean);
  const all = videos.videos;
  const shown = all.filter(v=>{
    const where = lower(v.title+' '+v.channel);
    return words.every(word=>where.includes(word));
  }).sort((a,b)=>b.added-a.added || b.id-a.id);
  $('videoSearch').hidden = !all.length;
  $('videoUsage').textContent = all.length ? all.length+(all.length===1 ? ' video · ' : ' videos · ')+size(videos.bytes)+(videos.free!=null ? ' · '+size(videos.free)+' free' : '') : '';
  $('noVideos').hidden = shown.length>0;
  $('noVideos').textContent = all.length ? 'No videos match your search.' : 'No videos yet. Download one to watch it on the fireplace.';
  $('videoList').replaceChildren(...shown.map(v=>{
    const item = document.createElement('li');
    item.dataset.id = v.id;
    item.classList.toggle('current',video?.current===v.id);
    const main = document.createElement('button');
    main.className = 'info';
    main.title = 'Play on the fire';
    main.append(labels(v.title,[v.channel,v.duration>=0 ? clock(v.duration) : '',size(v.size)].filter(Boolean).join(' · ')));
    main.onclick = async () => {
      if (await videoCommand({action:'play',id:v.id})) $('videoDialog').close();
    };
    const remove = iconButton(document.createElement('button'),'remove','Delete '+v.title,() =>
      confirmAction('Delete video?','“'+v.title+'” will be deleted from the fireplace.','Delete',
                    () => videoCommand({action:'delete',id:v.id})));
    remove.className = 'iconBtn';
    item.append(main,remove);
    return item;
  }));
}
$('videoSearch').oninput = renderVideos;
$('openVideos').onclick = () => {
  videoError('');
  renderVideos();
  $('videoDialog').showModal();
  loadVideos();
};
$('closeVideos').onclick = () => $('videoDialog').close();
// The open library covers the card, so errors appear in whichever is visible.
function videoError(text) {
  const inside = $('videoDialog').open;
  $('videoLibraryError').textContent = inside ? text : '';
  $('videoMessage').textContent = inside ? '' : text;
}
function updateVideo(v) {
  $('videos').hidden = !v;
  if (!v) return;
  video = v;
  videoAt = performance.now();
  $('videoNow').hidden = !v.active;
  $('videoTitle').textContent = v.title;
  $('videoStatus').textContent = v.loading ? 'Loading…' : v.paused ? 'Paused' : 'Playing on the fireplace';
  const action = v.paused ? 'resume' : 'pause';
  if ($('videoPlay').dataset.action!==action) {
    $('videoPlay').dataset.action = action;
    iconButton($('videoPlay'),action,v.paused ? 'Resume video' : 'Pause video');
  }
  // Playback errors arrive with the status, after the command has succeeded.
  if (v.error && v.error!==$('videos').dataset.error) videoError('Can’t play “'+v.title+'”. '+v.error);
  $('videos').dataset.error = v.error;
  for (const row of $('videoList').children) row.classList.toggle('current',Number(row.dataset.id)===v.current);
  updateVideoElapsed();
}
function updateVideoElapsed() {
  if (!video?.active || videoSeek.active) return;
  const total = video.duration>0 ? video.duration : 0, slider = $('videoPosition');
  let elapsed = video.elapsed;
  if (video.playing && !video.loading) elapsed += (performance.now()-videoAt)/1000;
  if (total) elapsed = Math.min(elapsed,total);
  slider.disabled = !total;
  slider.max = total || 1;
  slider.value = elapsed;
  paint(slider);
  const text = clock(elapsed);
  if ($('videoElapsed').textContent!==text) $('videoElapsed').textContent = text;
  $('videoTotal').textContent = total ? clock(total) : '';
  slider.setAttribute('aria-valuetext',text+(total ? ' of '+clock(total) : ''));
}
async function videoCommand(data) {
  ++pending;
  ++version;
  videoError('');
  try {
    await request('video',data,{404:'This video is no longer in the library.',409:'The video has already ended.',
      412:'Install ffmpeg on the fireplace computer to play videos.',500:'Fireplace can’t delete this file. Check the videos folder’s permissions.',
      423:'Somebody is playing in the casino. Only an admin can start a video now.',503:'Videos aren’t available on this fireplace.'});
    return true;
  } catch (e) { videoError(e.message); return false; }
  finally { --pending; refresh(); }
}
$('videoPlay').onclick = () => videoCommand({action:$('videoPlay').dataset.action});
$('videoStop').onclick = () => videoCommand({action:'stop'});
videoSeek = seekBar($('videoPosition'),$('videoElapsed'),async position => {
  if (await videoCommand({action:'seek',value:Math.round(position*1000)}) && video) {
    video.elapsed = position;
    videoAt = performance.now();
  }
},updateVideoElapsed);

// The casino: this page is the control panel. The games run on the fireplace.
const grouped = number => String(number).replace(/\B(?=(\d{3})+$)/g,'’');
// With the game master, 100 credits cost `price` hundredths of its own unit.
const priced = (amount,unit) => {
  const cents = Math.floor(amount*unit.price/100), rest = cents%100;
  return [Math.floor(cents/100),rest ? '.'+String(rest).padStart(2,'0') : ''];
};
function credits(amount,unit=slot?.unit) {
  if (!unit?.price) return grouped(amount)+' C';
  const [whole,rest] = priced(amount,unit), text = grouped(whole)+rest;
  return !unit.symbol ? text : unit.position==='before' ? unit.symbol+' '+text : text+' '+unit.symbol;
}
// What the big button does in each phase. It never moves, only its words change.
const slotActions = {
  fox:['shoo','SHOO!','Chase the fox away'], fry:['take','TAKE HIM OUT!','Before he burns'], push:['push','PUSH!','Everybody! Stay in the green'],
  overrun:['push','CLUCK!','Everybody! Clucking makes points'], aim:['throw','THROW!','Pull the sling back first'],
  road:['hop','HOP!','One hop, one lane'], tower:['hop','DROP!','When she is above the others'], slaughter:['hop','CHOP!','When one runs over the block'],
  winner:['push','CHEER!','Every tap is a rocket'], emperor:['push','HAIL!','Every tap is a rocket'], race:['push','CHEER!','She can hear you']
};
const slotPictures = {fry:'pan',throw:'slingshot',egg:'egg',overrun:'hen',basket:'basket'};
const quickPictures = {whack:'fox',race:'hen',buckets:'basket',road:'carmelo',tower:'hen',choir:'note',slaughter:'fox'};
// Four big numbers for everything that happens in four lanes
const laneTexts = {catch:['Run to the falling eggs!','Tap a number to run there'],whack:['Where is the fox?','Tap a number to hit'],
  race:['Which hen wins?','Tap a number to bet'],buckets:['Where is Carmelo?','Tap a number to look'],choir:['Sing it back!','Tap a number to sing']};
// With personal accounts, one browser plays the slot machine and the others watch. Everybody
// may cheer. The roulette table has room for all.
const seated = s => s.controller ? !!s.visit : !s.personal || s.machine==='roulette' || !!s.me?.seated;
const lastBets = s => s.closing ? Math.max(0,Math.ceil((s.closing-performance.now()+slotAt)/1000)) : 0;
const cheering = s => ['overrun','winner','emperor'].includes(s.phase) || (s.phase==='race' && !s.picking);
const seatFree = s => s.phase==='idle' && (!s.player || !s.seat);
const choosesLane = s => !!s && seated(s) && (s.phase==='catch' || !!s.picking);
// The last taps of one phase must not start something in the next one.
const slotGuard = {idle:1200,fry:700,aim:700};
const tooLow = () => slot.visit ? 'Your balance is too low' : trusted() ? 'Add credits to play' : 'Ask an admin for credits';
let slotPhase = 'idle', slotReady = 0, slotReadyTimer = 0, shownPoints = 0;
function drawMain() {
  const s = slot, main = $('slotMain');
  if (!s) return;
  const count = s.fruits.length, cost = s.game*s.stake*count, wait = slotReady-performance.now();
  let action = slotActions[s.phase], label = 'Watch the fireplace!', hint = '';
  if ((s.phase==='fox' && s.shooed) || s.picking || (s.phase==='road' && s.step>5) || (s.phase==='tower' && s.stacked>5)) action = null;
  if (s.controller && !s.visit && !cheering(s)) {
    action = null;
    label = s.player ? s.player+' is playing' : s.machine==='roulette' && s.guests.length ? 'Watch the fireplace!' : 'Waiting for a player';
  } else if (s.asking) { action = null; label = 'One moment…'; }
  else if (s.visit?.unsettled && s.phase==='idle') { action = null; label = 'Your last game is being booked…'; }
  else if (!seated(s) && !cheering(s)) {
    action = seatFree(s) ? ['sit'] : null;
    label = action ? 'PLAY' : s.player ? s.player+' is playing' : label;
    hint = action ? 'With your account' : s.phase==='idle' ? 'Your turn in '+s.seat+' s' : '';
  } else if (action) [,label,hint] = action;
  else if (s.phase==='idle' && s.machine==='roulette') {
    const others = s.guests.filter(g => !g.me && !g.ready).length;
    if (s.guests.some(g => g.me && g.ready)) label = others ? 'Waiting for the others' : 'Here we go!';
    else if (s.total) { label = others ? 'I’M READY' : 'SPIN'; action = ['roll']; hint = credits(s.total); }
    else if (s.lastTotal && s.lastTotal<=s.credit) { label = 'SAME BETS'; action = ['again']; hint = credits(s.lastTotal); }
    else label = s.credit>=s.game ? 'Place your bets' : tooLow();
    if (s.closing) hint = 'The ball rolls in '+lastBets(s)+' s';
  } else if (s.phase==='idle') label = !count ? 'Pick a fruit' : s.credit>=cost ? 'SPIN' : tooLow();
  else if (choosesLane(s)) label = laneTexts[s.phase][1];
  else if (s.choosing) label = 'Tap a wheel to keep it';
  if (label==='SPIN' && !action) { action = ['spin']; hint = credits(cost); }
  clearTimeout(slotReadyTimer);
  if (action && wait>0) slotReadyTimer = setTimeout(drawMain,wait+5);
  main.disabled = !action || wait>0;
  if (main.firstElementChild.textContent!==label) main.firstElementChild.textContent = label;
  if (main.lastElementChild.textContent!==hint) main.lastElementChild.textContent = hint;
}
function drawShow() {
  const s = slot, show = $('slotShow');
  if (!s) return;
  let big = '', small = '', quick = ['ready','whack','race','buckets','road','tower','choir','slaughter','treat'].includes(s.phase);
  let picture = s.phase==='wheel' ? 'hen' : s.phase==='fox' ? 'fox' : quick ? quickPictures[s.mini] : (s.party==='overrun' && ['winner','prize'].includes(s.phase)) || s.phase==='emperor' ? 'crown' : slotPictures[s.party] || 'carmelo';
  if (s.phase==='fry') {
    // The win climbs smoothly between two answers from the fireplace.
    const tenths = Math.floor(10*Math.min(20,Math.exp(.15*(s.at+performance.now()-slotAt)/1000)));
    big = credits(Math.floor(tenths*s.base/10));
    small = s.smoking ? 'HE’S SMOKING!' : 'and climbing';
  } else if (s.phase==='roll') {
    picture = 'egg';
    big = s.pocket ?? 'Rolling…';
    small = s.pocket===null ? 'It’s not an egg' : pocketColor(s.pocket);
  } else if (s.phase==='idle') {
    picture = 'carmelo';
    big = s.player || (s.controller && s.guests.length ? s.guests.length+(s.guests.length===1 ? ' player' : ' players') : 'Who plays?');
    small = s.player ? 'has the seat' : !s.controller ? 'Tap PLAY to take the seat' : s.guests.length ? 'at the table' : 'Players come from the game master';
  } else if (s.phase==='winner') {
    big = 'YOU';
    small = 'Chicken King Champion Queen';
  } else if (s.phase==='emperor') {
    big = 'YOU';
    small = 'Supreme Galactic Chicken Emperor';
  } else if (s.phase==='prize' && s.party==='overrun') big = credits(s.prize);
  else if (s.phase==='overrun') {
    shownPoints = shownPoints>s.points ? s.points : Math.ceil(shownPoints+(s.points-shownPoints)*.3);
    big = grouped(shownPoints);
    small = 'points';
  } else if (s.phase==='wheel') {
    big = s.spins ? String(s.spins) : '3 – 12';
    small = 'free spins';
  } else if (s.phase==='push') picture = '';
  else if (s.phase==='race') { big = 'Number '+(s.lane+1); small = 'That’s your hen'; }
  else if (s.phase==='road') { big = Math.max(0,s.step-1)+' / 5'; small = 'lanes'; }
  else if (s.phase==='tower') { big = s.stacked+' / 6'; small = 'hens'; }
  else if (s.phase==='slaughter') { big = s.hits+' / 7'; small = 'hens'; }
  else if (s.phase==='choir') { big = 'Listen!'; small = 'Then sing it back'; }
  else if (s.phase==='treat') big = '+ '+credits(s.treat);
  show.classList.toggle('danger',s.phase==='fry' && s.smoking);
  show.children[0].className = 'picture '+picture;
  show.children[0].hidden = !picture;
  if (show.children[1].textContent!==big) show.children[1].textContent = big;
  if (show.children[2].textContent!==small) show.children[2].textContent = small;
  $('slotGauge').hidden = s.phase!=='push';
  $('slotGauge').firstElementChild.style.width = Math.min(100,s.pressure/1.1)+'%';
}
let slotAt = 0, slotPolling = false, pushes = 0, pushing = false;
function updateSlot(s) {
  $('slot').hidden = !s;
  if (music?.playing && !!s?.solo!==!!slot?.solo) {
    // The song waits at its place while the chickens sing.
    if (s?.solo) music.elapsed = (music.elapsed || 0)+(performance.now()-musicAt)/1000;
    musicAt = performance.now();
  }
  slot = s;
  clearTimeout(slotTimer);
  if (!s) return;
  slotAt = performance.now();
  const count = s.fruits.length, busy = s.phase!=='idle', aiming = s.phase==='aim';
  if (s.phase!==slotPhase) {
    slotReady = performance.now()+(slotGuard[s.phase] || 0);
    if (s.phase==='overrun') shownPoints = 0;
    slotPhase = s.phase;
  }
  const mine = s.personal ? s.me?.credit ?? 0 : s.credit, idle = s.phase==='idle', roulette = s.machine==='roulette';
  drawUnit();
  // With the game master, the money is over there. Whoever is only paired can watch.
  const mode = !!s.controller, visit = s.visit, watching = mode && !visit;
  $('slotMoney').hidden = $('purse').hidden = watching;
  $('slotMachines').hidden = mode;
  $('slotMode').hidden = !watching;
  $('slotMode').textContent = 'The casino plays with the game master. Players start on their own page there. You can watch and cheer.';
  $('openMoney').hidden = mode || !trusted();
  $('openDebug').hidden = mode || !admin.active || !admin.me;
  $('slotCreditLabel').textContent = visit ? 'Your balance' : s.personal ? 'Your credits' : 'Credits';
  $('slotCredit').textContent = credits(mine);
  $('slotPot').textContent = 'Pot '+credits(s.pot);
  $('slotEggs').textContent = s.eggs+' / '+s.basket+' eggs';
  // Your own money: in your pocket without personal accounts, or all of it with them
  const purse = $('purseText'), pocket = s.me?.credit || 0;
  purse.textContent = !s.personal ? 'In your pocket: '+credits(pocket) : s.me?.name || '';
  if (visit) purse.textContent = visit.name;
  $('payIn').hidden = $('payOut').hidden = mode || !!s.personal;
  $('openAccount').hidden = mode;
  $('payIn').disabled = !pocket;
  $('payOut').disabled = !s.credit || !idle;
  $('cashOut').hidden = mode || (!cashier && !s.me?.waiting);
  $('cashOut').disabled = !s.me?.waiting && (!pocket || (!!s.me?.seated && !idle));
  drawCash();
  $('leaveSeat').hidden = !s.personal || !s.me?.seated;
  $('leaveSeat').disabled = visit ? !!visit.ending : !idle;
  $('leaveSeat').textContent = visit?.ending ? 'Leaving after this game' : 'I’m done';
  if (visit) follow(visit);
  drawView();
  const may = !!s.free;
  for (const b of $('slotMachines').children) {
    const on = !!s.open && b.dataset.machine===s.machine;
    b.setAttribute('aria-pressed',on);
    b.disabled = !!video?.active || (!!s.open && !on && (!idle || !may));
  }
  $('slotMachines').classList.toggle('open',!!s.open);
  $('slot').classList.toggle('roulette',!!s.open && roulette);
  $('slot').classList.toggle('shared',!!s.personal);
  $('slotClose').disabled = !!s.open && !may && !admin.me;
  $('slotClose').hidden = !!visit && !admin.me;
  $('slotPanel').hidden = !s.open;
  if ($('slotSay').textContent!==s.message) $('slotSay').textContent = s.message;
  $('slotSay').classList.toggle('won',['prize','treat','winner','emperor'].includes(s.phase) || !!s.result?.payout);
  const pane = ['spin','show'].includes(s.phase) ? 'slotReels' : !seated(s) ? 'slotShow' : idle ? roulette ? 'tableBet' : 'slotBet' :
    aiming ? 'slotAim' : choosesLane(s) ? 'slotLanes' : 'slotShow';
  for (const e of $('slotStage').children) e.classList.toggle('on',e.id===pane);
  for (const b of $('slotFruits').children) {
    const on = s.fruits.includes(b.dataset.fruit);
    b.setAttribute('aria-pressed',on);
    b.disabled = !on && count>1;
  }
  for (const b of $('slotStakes').children) b.setAttribute('aria-pressed',Number(b.dataset.stake)===s.stake);
  s.reels.forEach((r,i) => {
    const b = $('slotReels').children[i], locked = s.wild && i===1;
    b.className = r.symbol ? '' : 'turning';
    b.firstElementChild.className = 'picture '+(r.symbol || '');
    b.lastElementChild.textContent = locked ? 'Wild' : r.held ? 'Held' : 'Hold';
    b.setAttribute('aria-pressed',!!r.held);
    b.setAttribute('aria-label',(r.symbol || 'turning')+(r.held ? ', held' : ''));
    b.disabled = !s.choosing || locked || !seated(s);
  });
  if (choosesLane(s)) $('slotLanes').firstElementChild.textContent = laneTexts[s.phase][0];
  [...$('slotLanes').querySelectorAll('button')].forEach((b,i) => b.setAttribute('aria-pressed',i===s.lane && s.phase!=='whack'));
  if (roulette) drawBets();
  drawMain();
  drawShow();
  if (aiming) {
    // Another phone may be aiming. Follow it unless this one is pulling.
    if (!sling.pulling) Object.assign(sling,{power:s.power,angle:s.angle});
    $('slingWind').textContent = s.wind ? 'Wind '+(s.wind>0 ? '+' : '−')+Math.abs(s.wind)+' m '+(s.wind>0 ? '→' : '←') : 'No wind';
    drawSling();
  } else sling.pulling = false;
  // Every step has a fixed time. Ask again right after it, and often enough to see the others play.
  if (s.open) slotTimer = setTimeout(pollSlot,Math.min(s.asking ? 200 : busy ? 400 : 1000,(s.left || 1000)+40));
  drawMoney();
  drawAccount();
  $('moneyStats').textContent = s.games ? s.games+(s.games===1 ? ' game · ' : ' games · ')+credits(s.played)+' played · '+credits(s.won)+' won' : '';
}
async function pollSlot() {
  if (slotPolling || pending || document.hidden || !connection) {
    slotTimer = setTimeout(pollSlot,300);
    return;
  }
  slotPolling = true;
  const before = version;
  try {
    const state = await request('slot');
    if (before===version && connection && slot) updateSlot(state);
  } catch { slotTimer = setTimeout(pollSlot,1500); }
  finally {
    slotPolling = false;
    if (before!==version && slot?.open) { clearTimeout(slotTimer); slotTimer = setTimeout(pollSlot,100); }
  }
}
// A late tap is part of the game, not an error.
const late = {409:'Too late!'};
async function slotCommand(data,errors={},target='slotMessage') {
  ++pending;
  ++version;
  $(target).textContent = '';
  try {
    await request('slot',data,{402:trusted() ? 'Not enough credits. Add some to play.' : 'Not enough credits. Ask an admin for more.',403:'Only an admin can add credits.',423:'Somebody else is playing.',409:'The machine is busy or closed. Try again.',
      500:'Fireplace can’t save the credit. Check the disk and permissions.',503:'The casino isn’t available on this fireplace.',...errors,...(player ? visitErrors : {})});
    return true;
  } catch (e) { $(target).textContent = e.message; return false; }
  finally {
    --pending;
    if (slot?.open && !['open','close'].includes(data.action)) { clearTimeout(slotTimer); pollSlot(); }
    else refresh();
  }
}
const tableFull = 'All eight places at the table are taken.';
// Every paired device shows the same selection. Send only the newest one.
let choiceBusy = false, choiceChanged = false;
async function chooseSlot(fruits,stake) {
  updateSlot({...slot,fruits,stake});
  choiceChanged = true;
  if (choiceBusy) return;
  choiceBusy = true;
  while (choiceChanged && slot) {
    choiceChanged = false;
    await slotCommand({action:'select',fruits:slot.fruits.join(),stake:slot.stake});
  }
  choiceBusy = false;
}
for (const b of $('slotFruits').children) b.onclick = () => {
  const name = b.dataset.fruit;
  chooseSlot(slot.fruits.includes(name) ? slot.fruits.filter(f=>f!==name) : [...slot.fruits,name],slot.stake);
};
for (const b of $('slotStakes').children) b.onclick = () => chooseSlot(slot.fruits,Number(b.dataset.stake));
for (const b of $('slotMachines').children) b.onclick = () => {
  if (slot?.open && b.dataset.machine===slot.machine) return;
  slotCommand({action:'open',machine:b.dataset.machine},{422:tableFull,409:slot?.open ? 'Wait until the game is over.' : 'Close the video first.'});
};
$('payIn').onclick = () => slotCommand({action:'payin'},{402:'Your pocket is empty, or the machine is full.'});
$('payOut').onclick = () => slotCommand({action:'payout'},{402:'The machine is empty, or your pocket is full.',409:'Wait until the game is over.'});
$('leaveSeat').onclick = () => slotCommand({action:'leave'},{409:'Wait until the game is over.'});

// A player of the game master. A one-time code in the address opens the visit, and a cookie keeps it.
const nothingTaken = {connection:'No connection to the game master. Nothing was taken.',balance:'Your balance is too low for this bet. Nothing was taken.',
  closed:'The game master takes no bets at the moment. Nothing was taken.',unsettled:'Your last game is still being booked. Nothing was taken.',
  disk:'Fireplace can’t save the game. Nothing was taken.'};
const visitErrors = {402:'Your balance is too low.',425:nothingTaken.unsettled,500:nothingTaken.disk,504:nothingTaken.connection};
let notice = -1;
function follow(visit) {
  // The address comes from another program, so only a web page is a way back.
  back = /^https?:\/\//i.test(visit.back) ? visit.back : '';
  for (const id of ['backLink','overLink']) {
    $(id).hidden = !back;
    if (back) $(id).href = back; else $(id).removeAttribute('href');
  }
  if (notice>=0 && visit.notice.id!==notice) $('slotMessage').textContent = nothingTaken[visit.notice.why] || 'Nothing was taken.';
  notice = visit.notice.id;
}
const visitEnd = 'Your visit is over. Start again on your own page.';
// Switching only changes the page. The visit, the chips and a running game stay on the fireplace.
function drawView() {
  document.body.classList.toggle('onlyCasino',onlyCasino);
  document.title = onlyCasino ? 'Casino' : 'Fireplace · Remote';
  $('visitBar').hidden = !player || onlyCasino;
  $('showAll').hidden = !player || !onlyCasino;
  $('visitName').textContent = slot?.visit?.name || '';
  $('visitBalance').textContent = player ? $('slotCredit').textContent : '';
}
function showView(all) {
  if (!player) return;
  onlyCasino = !all;
  sessionStorage.setItem('player',all ? 'all' : 'casino');
  drawView();
  scrollTo(0,0);
  // The rest of the page wasn't kept up to date meanwhile.
  if (all) refresh();
}
$('showAll').onclick = () => showView(true);
$('showCasino').onclick = () => showView(false);
function openVisit(state,all) {
  player = true;
  onlyCasino = !all;
  over = '';
  notice = -1;
  connection = {renewAt:0};
  sessionStorage.setItem('player',all ? 'all' : 'casino');
  ++version;
  paired(true);
  // The next answer for the whole page says whether this browser is paired as well.
  $('logout').hidden = $('adminButton').hidden = true;
  updateSlot(state);
  if (all) refresh();
}
function leaveVisit(text) {
  if (text) over = text;
  player = onlyCasino = guest = false;
  notice = -1;
  sessionStorage.removeItem('player');
  drawView();
}
// The seat is gone. A pairing opens the normal page, and without one the fireplace answers 401.
function endVisit(text=visitEnd) {
  leaveVisit(text);
  $('controls').hidden = $('online').hidden = true;
  clearTimeout(slotTimer);
  connection = {renewAt:0};
  ++version;
  refresh();
}
$('overConnect').onclick = () => { over = ''; paired(false); };
// False if this browser has no visit.
async function startVisit(code='') {
  const all = !code && sessionStorage.getItem('player')==='all';
  if (code) try {
    await request('play',{action:'enter',code});
  } catch (e) {
    // The same link may have been opened twice.
    sessionStorage.removeItem('player');
    if (!await startVisit()) endVisit('This link has expired or was already used. Start again on your own page.');
    return true;
  }
  try {
    openVisit(await request('play'),all);
    return true;
  } catch (e) {
    if (e.message===visitEnd) leaveVisit(sessionStorage.getItem('player') && visitEnd);
    return false;
  }
}
const visitCode = () => {
  const code = location.hash.match(/^#play=([0-9a-f]{32})$/)?.[1];
  if (code) history.replaceState(null,'',location.pathname);
  return code;
};
// The roulette table. Every tap puts one chip on a field, and all phones see it.
const redNumbers = [1,3,5,7,9,12,14,16,18,19,21,23,25,27,30,32,34,36];
const pocketColor = n => n==='0' || n==='00' ? 'Green' : redNumbers.includes(Number(n)) ? 'Red' : 'Black';
const chipValues = [100,500,1000,5000,0];
const chipText = n => {
  const [whole,rest] = slot?.unit?.price ? priced(n,slot.unit) : [n,''];
  return whole<1000 ? whole+rest : Math.floor(whole/100)/10+'k';
};
let chip = 100;
const spots = new Map();
for (const value of chipValues) {
  const b = document.createElement('button');
  b.type = 'button';
  b.className = value ? 'chip c'+value : 'chip off';
  b.textContent = value ? chipText(value) : '−';
  b.setAttribute('role','radio');
  b.setAttribute('aria-label',value ? 'Bet '+credits(value) : 'Take chips off a field');
  b.title = b.getAttribute('aria-label');
  b.onclick = () => { chip = value; drawChips(); };
  $('tableChips').append(b);
}
let drawnUnit = '';
function drawUnit() {
  const unit = JSON.stringify(slot.unit || null);
  if (unit===drawnUnit) return;
  drawnUnit = unit;
  shownGuests = '';
  for (const b of $('slotStakes').children) b.textContent = credits(slot.game*b.dataset.stake);
  [...$('tableChips').querySelectorAll('.chip')].forEach((b,i) => {
    if (!chipValues[i]) return;
    b.textContent = chipText(chipValues[i]);
    b.classList.toggle('long',b.textContent.length>4);
    b.title = 'Bet '+credits(chipValues[i]);
    b.setAttribute('aria-label',b.title);
  });
}
function drawChips() { [...$('tableChips').querySelectorAll('.chip')].forEach((b,i) => b.setAttribute('aria-checked',chipValues[i]===chip)); }
drawChips();
const wipe = document.createElement('button');
wipe.type = 'button';
wipe.title = 'Take all chips off the table';
wipe.className = 'outline';
wipe.textContent = 'Clear';
wipe.onclick = () => { bets.length = 0; slotCommand({action:'wipe'},late); };
$('tableChips').append(wipe);
for (const [spot,text,wide,color] of [['0','0',3,'green'],['00','00',3,'green'],
  ...Array.from({length:36},(_,i) => [String(i+1),String(i+1),1,pocketColor(i+1).toLowerCase()]),
  ['column1','1 · 4 · 7 …',2],['column2','2 · 5 · 8 …',2],['column3','3 · 6 · 9 …',2],
  ['dozen1','1 – 12',2],['dozen2','13 – 24',2],['dozen3','25 – 36',2],
  ['red','Red',2,'red'],['black','Black',2,'black'],['odd','Odd',2],['low','1 – 18',2],['high','19 – 36',2],['even','Even',2]]) {
  const b = document.createElement('button');
  b.type = 'button';
  b.className = 'w'+wide+' '+(color || '');
  b.dataset.spot = spot;
  b.append(text,document.createElement('b'),document.createElement('em'));
  b.onclick = () => placeBet(spot);
  spots.set(spot,b);
  $('tableSpots').append(b);
}
let shownGuests = '';
function drawBets() {
  const mine = slot.guests.find(g => g.me), others = slot.guests.filter(g => !g.me), key = JSON.stringify(slot.guests);
  if (key!==shownGuests) {
    shownGuests = key;
    $('tableSpots').className = mine ? 'g'+mine.color : 'g0';
    $('tableGuests').replaceChildren(...(mine ? [mine,...others] : others).map(g => {
      const e = document.createElement('span'), dot = document.createElement('i');
      e.className = 'g'+g.color+(g.me ? ' me' : '');
      e.setAttribute('role','listitem');
      e.append(dot,(g.me ? 'You' : g.name)+(g.payout && slot.phase==='idle' && !g.total ? ' + '+credits(g.payout,g.unit) : g.total ? ' '+credits(g.total,g.unit) : '')+(g.ready ? ' ✓' : ''));
      return e;
    }));
    // The chips of the others are only dots.
    for (const [spot,b] of spots) b.lastElementChild.replaceChildren(...others.filter(g => g.spots.includes(spot)).slice(0,4).map(g => {
      const dot = document.createElement('u');
      dot.className = 'g'+g.color;
      return dot;
    }));
  }
  for (const [spot,b] of spots) {
    const amount = slot.bets[spot] || 0, mark = b.children[0];
    if (mark.textContent!==(amount ? chipText(amount) : '')) mark.textContent = amount ? chipText(amount) : '';
    b.setAttribute('aria-label',b.firstChild.data+(amount ? ', '+credits(amount) : ''));
  }
}
const bets = [];
const chipTooBig = () => slot?.visit ? 'Your balance is too low for this chip.' : 'Not enough credits for this chip.';
let betting = false;
async function placeBet(spot) {
  if (!slot || slot.phase!=='idle') return;
  const amount = chip, all = {...slot.bets};
  $('slotMessage').textContent = '';
  if (!amount && !all[spot]) return;
  if (amount && slot.total+amount>slot.credit) { $('slotMessage').textContent = chipTooBig(); return; }
  if (amount && slot.total+amount>slot.tableLimit) { $('slotMessage').textContent = 'The table takes at most '+credits(slot.tableLimit)+' a game.'; return; }
  const total = slot.total+(amount || -all[spot]);
  if (amount) all[spot] = (all[spot] || 0)+amount;
  else delete all[spot];
  navigator.vibrate?.(10);
  bets.push({action:'bet',spot,amount});
  ++version;
  updateSlot({...slot,bets:all,total,guests:slot.guests.map(g => g.me ? {...g,total,ready:0} : g)});
  if (betting) return;
  betting = true;
  ++pending;
  // One after the other, in the order of the taps
  while (bets.length) {
    try { await request('slot',bets.shift(),{...late,402:chipTooBig(),422:tableFull,423:'Somebody else is playing.'}); }
    catch (e) { $('slotMessage').textContent = e.message; bets.length = 0; }
  }
  betting = false;
  --pending;
  if (slot?.open) { clearTimeout(slotTimer); pollSlot(); }
}
$('slotClose').onclick = () => slotCommand({action:'close'});
[...$('slotReels').children].forEach((b,i) => b.onclick = () => {
  const on = !slot.reels[i].held;
  updateSlot({...slot,reels:slot.reels.map((r,k)=>k===i ? {...r,held:on} : r)});
  slotCommand({action:'hold',reel:i,on:Number(on)},late);
});
async function sendPushes() {
  // Collect fast taps, so that a whole room of phones stays light work for the fireplace.
  if (pushing) return;
  pushing = true;
  while (pushes && slotActions[slot?.phase]?.[0]==='push') {
    const taps = Math.min(20,pushes);
    pushes -= taps;
    try { await request('slot',{action:'push',taps},late); } catch { pushes = 0; }
    await new Promise(done=>setTimeout(done,60));
  }
  pushes = 0;
  pushing = false;
}
// Hits and hops count one by one, as fast as the fireplace answers.
const taps = [];
let tapping = false;
async function sendTap(data) {
  if (taps.length<3) taps.push([slot.phase,data]);
  navigator.vibrate?.(15);
  if (tapping) return;
  tapping = true;
  while (taps.length) {
    const [phase,next] = taps.shift();
    if (slot?.phase===phase) try { await request('slot',next,late); } catch {}
  }
  tapping = false;
  if (slot?.open) { clearTimeout(slotTimer); pollSlot(); }
}
// React when the finger touches the button, not when it leaves.
function slotTouch(button,act) {
  button.onpointerdown = event => { if (event.button===0 && !button.disabled) act(); };
  button.onclick = event => { if (!event.detail && !button.disabled) act(); }; // Keyboard
}
function slotAct() {
  const action = slotActions[slot?.phase]?.[0];
  if (action==='push') {
    ++pushes;
    navigator.vibrate?.(15);
    sendPushes();
  } else if (action==='throw') throwChicken();
  else if (action==='hop') sendTap({action});
  else if (action) {
    $('slotMain').disabled = true;
    slotCommand({action},late);
  }
}
slotTouch($('slotMain'),slotAct);
// Spinning costs money, so it takes a complete tap.
const touchMain = $('slotMain').onclick;
$('slotMain').onclick = event => {
  if (slot?.phase!=='idle') return touchMain(event);
  $('slotMain').disabled = true;
  if (!seated(slot)) slotCommand({action:'open',machine:slot.machine},{423:'Somebody else was faster.'});
  else if (slot.machine==='roulette') {
    // Two quick taps must not repeat the bets and spin at once.
    if (!slot.total) slotReady = performance.now()+700;
    slotCommand({action:slot.total ? 'roll' : 'again'},{422:tableFull});
  } else slotCommand({action:'spin',fruits:slot.fruits.join(),stake:slot.stake});
};
let runTo = -1, running = false;
async function runLane(lane) {
  updateSlot({...slot,lane});
  runTo = lane;
  if (running) return;
  running = true;
  while (runTo>=0 && (slot?.phase==='catch' || slot?.phase==='race')) {
    const next = runTo;
    runTo = -1;
    try { await request('slot',{action:'move',lane:next},late); } catch {}
  }
  running = false;
}
[...$('slotLanes').querySelectorAll('button')].forEach((b,i) => slotTouch(b,() => {
  if (!choosesLane(slot)) return;
  if (slot.phase==='catch' || slot.phase==='race') runLane(i);
  else sendTap({action:'move',lane:i});
}));

// The slingshot. Pull anywhere on the picture: the way back is the way he flies.
const sling = {power:60,angle:45,pulling:false,sent:0};
function drawSling() {
  const a = sling.angle*Math.PI/180, pull = 26+sling.power*1.05, x = 204-Math.cos(a)*pull, y = 108+Math.sin(a)*pull;
  $('slingBack').setAttribute('d','M218 106L'+x+' '+y);
  $('slingFront').setAttribute('d','M190 106L'+x+' '+y);
  $('slingHen').setAttribute('transform','translate('+x+' '+y+') rotate('+-sling.angle+')');
  const far = 1.1*sling.power;
  $('slingPath').setAttribute('d','M'+(204+Math.cos(a)*24)+' '+(108-Math.sin(a)*24)+'l'+Math.cos(a)*far+' '+-Math.sin(a)*far);
  $('slingForce').textContent = sling.power+'% · '+sling.angle+'°';
}
let aimBusy = false, aimChanged = false;
async function sendAim() {
  aimChanged = true;
  if (aimBusy) return;
  aimBusy = true;
  while (aimChanged && sling.pulling && slot?.phase==='aim') {
    aimChanged = false;
    try { await request('slot',{action:'aim',power:sling.power,angle:sling.angle},late); } catch {}
    await new Promise(done=>setTimeout(done,70));
  }
  aimBusy = false;
}
function throwChicken() {
  sling.pulling = false;
  if (slot?.phase==='aim') slotCommand({action:'throw',power:sling.power,angle:sling.angle},late);
}
function pullSling(event) {
  if (!sling.pulling) return;
  const dx = sling.x-event.clientX, dy = event.clientY-sling.y, reach = Math.min(150,$('slotSling').clientWidth*.42);
  sling.power = Math.round(Math.min(1,Math.hypot(dx,dy)/reach)*100);
  if (sling.power>3) sling.angle = Math.round(Math.min(80,Math.max(10,Math.atan2(dy,dx)*180/Math.PI)));
  drawSling();
  sendAim();
}
$('slotSling').onpointerdown = event => {
  if (event.button || slot?.phase!=='aim') return;
  $('slotSling').setPointerCapture(event.pointerId);
  Object.assign(sling,{pulling:true,x:event.clientX,y:event.clientY});
};
$('slotSling').onpointermove = pullSling;
$('slotSling').onpointerup = event => {
  if (!sling.pulling) return;
  pullSling(event);
  // A tap without pulling is not a throw.
  if (sling.power>8) throwChicken();
  else sling.pulling = false;
};
$('slotSling').onpointercancel = () => { sling.pulling = false; };
$('slotSling').onkeydown = event => {
  const change = {ArrowUp:['power',2],ArrowDown:['power',-2],ArrowLeft:['angle',1],ArrowRight:['angle',-1]}[event.key];
  if (event.key==='Enter' || event.key===' ') { event.preventDefault(); if (!event.repeat) throwChicken(); return; }
  if (!change) return;
  event.preventDefault();
  sling.pulling = true;
  sling[change[0]] = change[0]==='power' ? Math.min(100,Math.max(0,sling.power+change[1])) : Math.min(80,Math.max(10,sling.angle+change[1]));
  drawSling();
  sendAim();
};
setInterval(() => {
  if (!slot?.open) return;
  if (slot.phase==='fry' || slot.phase==='overrun') drawShow();
  if (slot.closing) drawMain();
},100);
// Accounts: an admin sees everybody's, and chooses who gets the credits.
let accounts = [];
const moneyTarget = () => slot?.personal && admin.me ? accounts.find(a => a.id===Number($('moneyAccount').value)) : null;
// At the table, credits without a name only have an owner when one player is there.
const payee = () => slot.machine!=='roulette' ? slot.player : slot.guests.length===1 ? slot.guests[0].name : '';
function drawMoney() {
  const target = moneyTarget();
  $('moneyFor').hidden = !slot?.personal || !admin.me;
  $('moneyCredit').textContent = target ? 'Credit: '+credits(target.credit) :
    slot?.personal ? (payee() ? 'For '+payee()+', who is playing' : 'Choose an account') : 'Credit: '+credits(slot.credit);
}
async function loadAccounts(target='accountsError') {
  if (!admin.me || slot?.controller) return;
  try {
    const state = await request('accounts',undefined,{403:'Log in as admin first.'});
    accounts = state.accounts;
    $('personal').setAttribute('aria-checked',!!state.personal);
    $('personalInfo').textContent = state.personal ?
      'Every browser has an account, and all admins share one. At the slot machine, one plays at a time. At the roulette table, everybody plays together.' :
      'Everybody plays with the credits in the machine, and can pay them out into their own pocket. When you turn this on, the credits in the machine move to your account.';
    const chosen = $('moneyAccount').value;
    $('moneyAccount').replaceChildren(...accounts.map(a => new Option(a.name+(a.me ? ' (this device)' : a.playing ? ' (playing)' : ''),a.id)));
    $('moneyAccount').value = accounts.some(a => String(a.id)===chosen) ? chosen : (accounts.find(a => a.playing) || accounts.find(a => a.me) || accounts[0])?.id ?? '';
    $('accountList').replaceChildren(...accounts.map(accountRow));
    if (slot) drawMoney();
  } catch (e) { $(target).textContent = e.message; }
}
function accountRow(a) {
  const li = document.createElement('li'), text = document.createElement('div'), name = document.createElement('strong'), info = document.createElement('div');
  const credit = document.createElement('span'), tools = document.createElement('div');
  name.textContent = a.name;
  name.dir = 'auto';
  info.className = 'muted';
  info.textContent = [a.playing && 'Playing now',a.admin && 'Admins',a.me && 'This device',a.devices>1 && a.devices+' devices',a.games ? a.games+(a.games===1 ? ' game' : ' games')+' · '+credits(a.won)+' won' : 'No games yet'].filter(Boolean).join(' · ');
  credit.className = 'credit';
  credit.textContent = credits(a.credit);
  text.append(name,info);
  tools.className = 'actions';
  const button = (label,path,act) => {
    const b = document.createElement('button');
    b.type = 'button';
    b.className = 'iconBtn';
    b.title = label;
    b.setAttribute('aria-label',label+', '+a.name);
    b.innerHTML = '<svg class="icon" viewBox="0 0 24 24" aria-hidden="true"><path d="'+path+'"/></svg>';
    b.onclick = act;
    tools.append(b);
    return b;
  };
  if (a.waiting) {
    info.textContent += ' · '+credits(a.waiting)+' on the way out';
    button('Give back '+credits(a.waiting),'M9 7 4 12l5 5M4 12h11a5 5 0 0 1 0 10h-2',() => confirmAction('Give back '+credits(a.waiting)+'?',
      'The other system has not said OK. Check there that it doesn’t know the code, or “'+a.name+'” gets the credits twice.','Give back',
      async () => { if (await slotCommand({action:'refund',account:a.id},{404:'The answer has arrived meanwhile.',409:'This account is full.',429:cashErrors[429]},'accountsError')) loadAccounts(); }));
  }
  if (slot?.personal) button('Add credits','M12 5v14M5 12h14',() => openMoney(a.id));
  button('Remove account','M5 7h14M10 7V4h4v3M7 7l1 13h8l1-13',() => confirmAction('Remove this account?',
    '“'+a.name+'” loses '+credits(a.credit)+'. A browser that is still connected gets a new, empty account.','Remove',
    async () => { if (await slotCommand({action:'remove',account:a.id},{409:'Wait until this player is done and has no code on the way out.',404:'This account is gone already.'},'accountsError')) loadAccounts(); })).disabled = !!a.playing;
  li.append(text,credit,tools);
  return li;
}
// The controller mode: another program sends the players and books their bets.
let controllerBusy = false;
const lostGames = games => !games.length ? '' : '\n\nThese games are not settled. The game master will never hear how they ended:\n'+
  games.map(g => '• '+g.name+', '+(g.game==='roulette' ? 'roulette' : 'chicken slots')+': bet '+g.bet+', '+(g.win===null ? g.state==='running' ? 'still running' : 'not started' : 'win '+g.win)).join('\n');
async function loadController() {
  const state = await request('controller',undefined,{403:'Log in as admin first.'});
  $('controllerSwitch').setAttribute('aria-checked',!!state.on);
  $('controllerInfo').textContent = state.on ? 'Only players of the game master can play, and it books every bet and every win. The credits, accounts, pot and eggs of this casino wait until you turn this off.' :
    'Another program sends the players and keeps their money. The credits, accounts, pot and eggs of this casino wait untouched until you turn this off again.';
  $('controllerAccess').hidden = !state.on;
  for (const [id,text] of [['controllerUrl',state.url],['controllerToken',state.token]]) if ($(id).value!==text) $(id).value = text;
  $('controllerState').textContent = (state.connected ? 'Connected' : 'The game master isn’t asking')+(state.playing ? ' · '+state.playing+' playing' : '')+
    (state.games.length ? ' · '+state.games.length+' not settled' : '');
  for (const id of ['personal','personalInfo','accountList','cashier']) $(id).hidden = !!state.on;
  return state;
}
async function controllerCommand(data,errors={}) {
  if (controllerBusy) return;
  controllerBusy = true;
  ++pending;
  ++version;
  $('controllerError').textContent = '';
  try {
    await request('controller',data,{403:'Log in as admin first.',500:'Fireplace can’t save this. Check the disk and permissions.',503:'The casino isn’t available on this fireplace.',...errors});
  } catch (e) { $('controllerError').textContent = e.message; }
  finally { --pending; controllerBusy = false; }
  await showController();
  await refresh();
  loadAccounts();
  loadCashier();
}
async function showController() {
  try { return await loadController(); }
  catch (e) { $('controllerError').textContent = e.message; }
}
$('controllerSwitch').onclick = async () => {
  $('controllerError').textContent = '';
  const state = await showController();
  if (!state) return;
  if (!state.on) return controllerCommand({action:'on'},{409:'Somebody is playing. Wait until everybody is done.'});
  confirmAction('Stop playing with the game master?','Everybody who plays now has to stop. The credits and accounts of this casino come back.'+lostGames(state.games),'Turn off',
    () => controllerCommand({action:'off',lose:state.games.map(g => g.id).join()},{409:'Another game is not settled yet. Try again.'}));
};
$('controllerNew').onclick = () => confirmAction('Make a new token?','The game master can’t reach this casino until you enter the new token there. Running games end normally.','New token',
  () => controllerCommand({action:'token'}));
for (const b of $('controllerAccess').querySelectorAll('[data-copy]')) b.onclick = async () => {
  const field = $(b.dataset.copy);
  let copied = false;
  field.select();
  try { await navigator.clipboard.writeText(field.value); copied = true; }
  catch { try { copied = document.execCommand('copy'); } catch {} }
  b.textContent = copied ? 'Copied' : 'Selected';
  setTimeout(() => { b.textContent = 'Copy'; },2000);
};
setInterval(() => { if ($('accountsDialog').open && slot?.controller && !controllerBusy) loadController().catch(() => {}); },3000);
$('openAccounts').onclick = () => {
  $('accountsError').textContent = $('controllerError').textContent = '';
  showController();
  $('accountList').replaceChildren();
  setupCashier(false);
  $('accountsDialog').showModal();
  loadAccounts();
  loadCashier();
};

// Your account: its name, and the devices that share it
let linkStage = 'choose', linkCode = '', linkEnds = 0, linkDevices = 0, linkBusy = false;
const linkErrors = {404:'This code is wrong or too old. Show a new one on the other device.',409:'Both accounts together are more than 1’000’000 credits.',
  429:'Too many wrong codes. Wait 30 seconds.',503:'The casino isn’t available on this fireplace.'};
function showStage(stage) {
  linkStage = stage;
  // One thing at a time
  $('nameForm').hidden = stage!=='choose' || !slot?.me?.name;
  $('linkPanel').classList.toggle('alone',$('nameForm').hidden);
  for (const e of $('linkPanel').children) e.classList.toggle('on',e.dataset.stage===stage);
  drawAccount();
}
function drawAccount() {
  if (!$('accountDialog').open || !slot) return;
  const me = slot.me, devices = me?.devices || 1, share = slot.admins;
  $('linkInfo').textContent = devices>1 ? devices+' devices play as “'+me.name+'”. You can add more.' :
    (share?.shared ? 'All devices that are logged in as admin already share this account. ' : '')+'Link a phone and a tablet, or two friends. The credits of both are added together.';
  $('unlink').hidden = devices<2;
  if (linkStage==='show') {
    const left = Math.ceil((linkEnds-performance.now())/1000);
    if (devices>linkDevices) { $('linkDone').textContent = 'Linked! Both devices now play as “'+me.name+'”.'; showStage('done'); return; }
    if (left<=0) makeCode();
    else $('qrTime').textContent = 'Good for '+Math.floor(left/60)+':'+String(left%60).padStart(2,'0');
  }
  $('adminShare').hidden = !share || linkStage!=='choose';
  if (!share) return;
  $('shareAdmin').setAttribute('aria-checked',!!share.shared);
  $('shareInfo').textContent = !share.shared ? 'This device has an account of its own.' :
    share.own ? 'This device also has “'+share.own.name+'” with '+credits(share.own.credit)+'. It comes back when you log out as admin.' : 'All devices of the admins have the same credits.';
  $('absorb').hidden = !share.shared || !share.own;
  if (share.own) $('absorb').textContent = 'Move '+credits(share.own.credit)+' into the admin account';
}
function openAccount(stage='choose') {
  $('accountError').textContent = $('codeValue').value = '';
  $('nameValue').value = slot?.me?.name || '';
  if (!$('accountDialog').open) $('accountDialog').showModal();
  showStage(stage);
}
async function redrawAccount() {
  await refresh();
  if ($('accountDialog').open) openAccount();
}
$('openAccount').onclick = () => openAccount();
$('closeAccount').onclick = () => $('accountDialog').close();
$('accountDialog').onclose = () => { linkStage = 'choose'; };
for (const b of $('linkPanel').querySelectorAll('[data-back]')) b.onclick = () => { $('accountError').textContent = ''; showStage('choose'); };
$('nameForm').onsubmit = async event => {
  event.preventDefault();
  await slotCommand({action:'name',name:$('nameValue').value.trim()},{400:'Enter up to 20 characters.',409:'Somebody else has this name.'},'accountError');
};
async function makeCode() {
  if (linkBusy) return;
  linkBusy = true;
  try {
    const offer = await request('slot',{action:'offer'},linkErrors);
    linkDevices = slot?.me?.devices || 1;
    linkEnds = performance.now()+offer.seconds*1000;
    drawQr($('qr'),offer.url);
    $('qrDigits').textContent = offer.code.slice(0,4)+' '+offer.code.slice(4);
    if (linkStage==='choose' && $('accountDialog').open) showStage('show');
  } catch (e) { linkEnds = performance.now()+5000; $('accountError').textContent = e.message; }
  finally { linkBusy = false; }
}
$('showCode').onclick = () => { $('accountError').textContent = ''; makeCode(); };
$('scanCode').onclick = () => { $('accountError').textContent = ''; showStage('scan'); };
// Asks before two accounts become one.
async function askLink(code) {
  $('accountError').textContent = '';
  try {
    const {name} = await request('slot',{action:'inspect',code},{...linkErrors,409:'This device already uses that account.'});
    linkCode = code;
    const own = slot?.me?.credit || 0;
    $('linkTitle').textContent = 'Play as “'+name+'”?';
    $('linkText').textContent = (own ? 'Your '+credits(own)+' move into that account. ' : '')+'Both devices then have the same credits and the same seat. You can separate them later, but the credits stay with “'+name+'”.';
    showStage('ask');
  } catch (e) { $('accountError').textContent = e.message; }
}
$('codeForm').onsubmit = event => {
  event.preventDefault();
  askLink($('codeValue').value.replace(/\D/g,''));
};
$('linkGo').onclick = async () => {
  $('linkGo').disabled = true;
  if (await slotCommand({action:'link',code:linkCode},linkErrors,'accountError')) {
    await refresh();
    $('linkDone').textContent = 'Linked! Both devices now play as “'+(slot?.me?.name || '')+'”.';
    $('nameValue').value = slot?.me?.name || '';
    showStage('done');
  }
  $('linkGo').disabled = false;
};
$('unlink').onclick = () => confirmAction('Separate this device?','This device starts over with a new, empty account. '+credits(slot?.me?.credit || 0)+' stay with the other device.','Separate',
  async () => { if (await slotCommand({action:'unlink'},{409:'This account is only on this device.'},'accountError')) await redrawAccount(); });
$('shareAdmin').onclick = async () => {
  if (await slotCommand({action:'separate',on:Number($('shareAdmin').getAttribute('aria-checked')==='true')},{403:'Log in as admin first.'},'accountError')) await redrawAccount();
};
$('absorb').onclick = async () => {
  if (await slotCommand({action:'absorb'},{...linkErrors,404:'This account is gone already.'},'accountError')) await redrawAccount();
};
// Browsers only allow live camera pictures with HTTPS, but they can always take a photo.
let decoder = null;
function loadDecoder() {
  decoder ??= new Promise((done,fail) => {
    const script = document.createElement('script');
    script.src = '/jsqr.js';
    script.onload = () => done(window.jsQR);
    script.onerror = () => { decoder = null; fail(Error('Can’t reach the fire. Check your connection and try again.')); };
    document.head.append(script);
  });
  return decoder;
}
async function readPhoto(file) {
  const read = await loadDecoder(), photo = await createImageBitmap(file).catch(() => { throw Error('Can’t open this picture.'); });
  const canvas = document.createElement('canvas'), context = canvas.getContext('2d',{willReadFrequently:true}), longest = Math.max(photo.width,photo.height);
  for (const size of [900,500,1500,2200]) {
    const scale = Math.min(1,size/longest);
    canvas.width = Math.max(1,Math.round(photo.width*scale));
    canvas.height = Math.max(1,Math.round(photo.height*scale));
    context.drawImage(photo,0,0,canvas.width,canvas.height);
    const found = read(context.getImageData(0,0,canvas.width,canvas.height).data,canvas.width,canvas.height);
    if (found?.data) return found.data;
    if (scale===1) break;
  }
  throw Error('No QR code found. Get closer, hold still, or type the eight digits.');
}
$('scanFile').onchange = async () => {
  const file = $('scanFile').files[0], label = $('scanPhoto').firstElementChild;
  if (!file) return;
  $('accountError').textContent = '';
  label.textContent = 'Reading…';
  try {
    const code = (await readPhoto(file)).match(/#(\d{8})$/)?.[1];
    if (!code) throw Error('This QR code is for something else.');
    await askLink(code);
  } catch (e) { $('accountError').textContent = e.message; }
  label.textContent = 'Take a photo';
  $('scanFile').value = '';
};
// The camera app has opened the address in the code. This browser may still have to pair first.
let arrived = '';
function takeArrival() {
  const code = location.hash.match(/^#(\d{8})$/)?.[1];
  if (!code) return;
  arrived = code;
  history.replaceState(null,'',location.pathname);
}
function useArrival() {
  if (!arrived || !connection || !slot?.me) return;
  const code = arrived;
  arrived = '';
  openAccount('scan');
  askLink(code);
}
takeArrival();
addEventListener('hashchange',() => {
  const code = visitCode();
  if (code) { startVisit(code); return; }
  takeArrival(); useArrival();
});
setInterval(() => { useArrival(); if (linkStage==='show') drawAccount(); },500);

// A QR code of version 3 with error correction M. It holds 42 bytes, enough for every address here.
function qrModules(text) {
  const size = 29, room = 44, checks = 26, bytes = [...new TextEncoder().encode(text)];
  if (bytes.length>42) throw Error('This address is too long for a QR code.');
  // The mode, the length and the text are four bits off the bytes. Then padding
  const nibbles = [4,bytes.length>>4,bytes.length&15,...bytes.flatMap(b => [b>>4,b&15]),0], data = [];
  for (let i=0; i<nibbles.length; i+=2) data.push(nibbles[i]<<4|nibbles[i+1]);
  for (let i=0; data.length<room; ++i) data.push(i%2 ? 0x11 : 0xec);
  // Reed-Solomon
  const times = (a,b) => { let z = 0; for (let i=7; i>=0; --i) z = z<<1^(z>>7)*0x11d^(b>>i&1)*a; return z; };
  const divisor = Array(checks).fill(0);
  divisor[checks-1] = 1;
  for (let i=0, root=1; i<checks; ++i, root=times(root,2))
    for (let j=0; j<checks; ++j) divisor[j] = times(divisor[j],root)^(divisor[j+1] || 0);
  const rest = Array(checks).fill(0);
  for (const b of data) {
    const factor = b^rest.shift();
    rest.push(0);
    divisor.forEach((d,i) => { rest[i] ^= times(d,factor); });
  }
  const all = [...data,...rest], grid = Array.from({length:size},() => Array(size).fill(false)), fixed = grid.map(row => row.map(() => false));
  const set = (x,y,dark) => { if (x>=0 && y>=0 && x<size && y<size) { grid[y][x] = !!dark; fixed[y][x] = true; } };
  for (let i=0; i<size; ++i) { set(6,i,i%2===0); set(i,6,i%2===0); }
  const square = (cx,cy,reach,light) => {
    for (let dy=-reach; dy<=reach; ++dy) for (let dx=-reach; dx<=reach; ++dx) set(cx+dx,cy+dy,!light.includes(Math.max(Math.abs(dx),Math.abs(dy))));
  };
  square(3,3,4,[2,4]); square(size-4,3,4,[2,4]); square(3,size-4,4,[2,4]);
  square(22,22,2,[1]);
  const format = mask => {
    let left = mask;
    for (let i=0; i<10; ++i) left = left<<1^(left>>9)*0x537;
    const bits = (mask<<10|left)^0x5412, bit = i => bits>>i&1;
    for (let i=0; i<6; ++i) set(8,i,bit(i));
    set(8,7,bit(6)); set(8,8,bit(7)); set(7,8,bit(8));
    for (let i=9; i<15; ++i) set(14-i,8,bit(i));
    for (let i=0; i<8; ++i) set(size-1-i,8,bit(i));
    for (let i=8; i<15; ++i) set(8,size-15+i,bit(i));
    set(8,size-8,true);
  };
  format(0);
  let i = 0;
  for (let right=size-1; right>0; right-=2) {
    if (right===6) right = 5;
    for (let step=0; step<size; ++step) for (const x of [right,right-1]) {
      const y = (right+1)&2 ? step : size-1-step;
      if (!fixed[y][x] && i<all.length*8) { grid[y][x] = !!(all[i>>3]>>(7-(i&7))&1); ++i; }
    }
  }
  // The mask that leaves the fewest long lines and blocks
  const masks = [(x,y) => (x+y)%2,(x,y) => y%2,x => x%3,(x,y) => (x+y)%3,(x,y) => (Math.floor(x/3)+Math.floor(y/2))%2,(x,y) => x*y%2+x*y%3,(x,y) => (x*y%2+x*y%3)%2,(x,y) => ((x+y)%2+x*y%3)%2];
  const flip = mask => { for (let y=0; y<size; ++y) for (let x=0; x<size; ++x) if (!fixed[y][x] && !masks[mask](x,y)) grid[y][x] = !grid[y][x]; };
  const ugly = () => {
    let sum = 0;
    for (const at of [(a,b) => grid[a][b],(a,b) => grid[b][a]]) for (let a=0; a<size; ++a) for (let b=1, run=1; b<size; ++b) {
      run = at(a,b)===at(a,b-1) ? run+1 : 1;
      if (run>=5) sum += run===5 ? 3 : 1;
    }
    for (let y=1; y<size; ++y) for (let x=1; x<size; ++x) if (grid[y][x]===grid[y-1][x] && grid[y][x]===grid[y][x-1] && grid[y][x]===grid[y-1][x-1]) sum += 3;
    return sum;
  };
  let best = 0, least = Infinity;
  for (let mask=0; mask<8; ++mask) {
    format(mask);
    flip(mask);
    const now = ugly();
    if (now<least) { least = now; best = mask; }
    flip(mask);
  }
  format(best);
  flip(best);
  return grid;
}
function drawQr(target,text) {
  const grid = qrModules(text), svg = document.createElementNS('http://www.w3.org/2000/svg','svg'), path = document.createElementNS('http://www.w3.org/2000/svg','path');
  svg.setAttribute('viewBox','-4 -4 '+(grid.length+8)+' '+(grid.length+8));
  svg.setAttribute('shape-rendering','crispEdges');
  path.setAttribute('d',grid.flatMap((row,y) => row.map((dark,x) => dark ? 'M'+x+' '+y+'h1v1h-1z' : '')).join(''));
  svg.append(path);
  target.replaceChildren(svg);
}

// Cashing out: the credits become a code for another system.
const cashErrors = {402:'You have no credits to cash out.',409:'Wait until the game is over.',412:'Cashing out is turned off.',
  422:'The other system said no. Your credits are back.',429:'Somebody else is cashing out. Try again in a moment.',
  500:'Fireplace can’t save this. Check the disk and permissions.',502:'The other system can’t be reached. Your credits are back.',
  504:'The other system hasn’t said OK yet. Try again, or ask an admin. Your credits aren’t lost.'};
let cashing = false, cashed = false;
function drawCash() {
  if (!$('cashDialog').open || !slot) return;
  const waiting = slot.me?.waiting || 0, amount = waiting || slot.me?.credit || 0;
  $('cashText').textContent = waiting ? credits(waiting)+' are on the way out. The other system hasn’t said OK yet.' :
    cashed && !amount ? 'Done! This is your code:' : amount ? 'All your credits become one code. You can’t take it back.' : slot.personal || !slot.credit ? 'You have no credits to cash out.' :
    'Your pocket is empty. Pay out first, then cash out.';
  $('cashGo').hidden = !amount;
  $('cashGo').disabled = cashing || (!waiting && (!cashier || (!!slot.me?.seated && slot.phase!=='idle')));
  $('cashGo').textContent = cashing ? 'Sending…' : waiting ? 'Try again' : 'Cash out '+credits(amount);
}
async function loadVouchers() {
  try {
    const {vouchers} = await request('vouchers');
    $('cashList').replaceChildren(...vouchers.filter(v => v.code).map(v => {
      const li = document.createElement('li'), code = document.createElement('strong'), info = document.createElement('div'), copy = document.createElement('button');
      code.textContent = v.code;
      info.className = 'muted';
      info.textContent = credits(v.amount)+' · '+new Date(v.date).toLocaleString([],{dateStyle:'medium',timeStyle:'short'});
      copy.type = 'button';
      copy.className = 'outline';
      copy.textContent = 'Copy';
      copy.setAttribute('aria-label','Copy the code '+v.code);
      copy.onclick = async () => {
        // Without HTTPS, browsers only copy what is selected, if at all.
        getSelection().selectAllChildren(code);
        let copied = false;
        try { await navigator.clipboard.writeText(v.code); copied = true; }
        catch { try { copied = document.execCommand('copy'); } catch {} }
        copy.textContent = copied ? 'Copied' : 'Selected';
      };
      li.append(code,info,copy);
      return li;
    }));
  } catch (e) { $('cashError').textContent = e.message; }
}
$('cashOut').onclick = () => {
  cashed = false;
  $('cashError').textContent = '';
  $('cashList').replaceChildren();
  $('cashDialog').showModal();
  drawCash();
  loadVouchers();
};
$('closeCash').onclick = () => $('cashDialog').close();
$('cashGo').onclick = async () => {
  cashing = true;
  cashed = false;
  drawCash();
  const done = await slotCommand({action:'cash'},cashErrors,'cashError');
  cashing = false;
  cashed = done;
  if (done) loadVouchers();
  drawCash();
};
// Where the codes go. The key can be replaced, but not read.
let cashierKnown = false;
function setupCashier(open) {
  $('cashierForm').hidden = !open;
  $('cashierSetup').setAttribute('aria-expanded',open);
  $('cashierKey').value = $('cashierError').textContent = '';
}
async function loadCashier() {
  if (slot?.controller) return;
  try {
    const state = await request('cashier',undefined,{403:'Log in as admin first.'});
    cashierKnown = !!state.key;
    $('cashierState').textContent = state.url ? 'Codes go to '+new URL(state.url).host : 'Turned off';
    $('cashierSetup').textContent = state.url ? 'Change' : 'Set up';
    $('cashierUrl').value = state.url;
    $('cashierMethod').value = state.method;
    $('cashierKey').required = !cashierKnown;
    $('cashierHint').textContent = cashierKnown ? 'Leave the key empty to keep the current one.' : 'At least 16 characters. Copy the key to the other system now. It can’t be shown again.';
    $('cashierOff').hidden = !state.url;
  } catch (e) { $('cashierError').textContent = e.message; }
}
$('cashierSetup').onclick = () => setupCashier($('cashierForm').hidden);
$('cashierNew').onclick = () => {
  $('cashierKey').value = [...crypto.getRandomValues(new Uint8Array(24))].map(b => b.toString(16).padStart(2,'0')).join('');
  $('cashierKey').select();
  $('cashierHint').textContent = 'Copy the key to the other system now. It can’t be shown again.';
};
async function cashierCommand(data) {
  $('cashierError').textContent = '';
  try {
    await request('cashier',data,{400:'Enter a complete URL with http:// or https://, without spaces or #.',403:'Log in as admin first.',
      422:'The key needs 16 to 128 letters, digits or signs, without spaces.',500:'Fireplace can’t save this. Check the disk and permissions.'});
    setupCashier(false);
    await refresh();
    loadCashier();
  } catch (e) { $('cashierError').textContent = e.message; }
}
$('cashierForm').onsubmit = event => {
  event.preventDefault();
  cashierCommand({action:'save',url:$('cashierUrl').value.trim(),method:$('cashierMethod').value,key:$('cashierKey').value.trim()});
};
$('cashierOff').onclick = () => confirmAction('Turn off cashing out?','The URL and the key are deleted. Codes that players already have stay valid in the other system.','Turn off',
  () => cashierCommand({action:'off'}));
$('closeAccounts').onclick = () => $('accountsDialog').close();
$('personal').onclick = async () => {
  const on = $('personal').getAttribute('aria-checked')!=='true';
  if (await slotCommand({action:'personal',on:Number(on)},{403:'Log in as admin first.',409:'Wait until the game is over.'},'accountsError')) {
    await refresh();
    loadAccounts();
  }
};
$('moneyAccount').onchange = drawMoney;
async function openMoney(id) {
  $('moneyError').textContent = $('moneyValue').value = '';
  if (slot?.personal) await loadAccounts('moneyError');
  if (id) $('moneyAccount').value = id;
  drawMoney();
  $('moneyDialog').showModal();
}
$('openMoney').onclick = () => openMoney();
setInterval(() => { if (!document.hidden && $('accountsDialog').open && !pending) loadAccounts(); },3000);
$('closeMoney').onclick = () => $('moneyDialog').close();
const forAccount = data => { const target = moneyTarget(); return target ? {...data,account:target.id} : data; };
async function addMoney(amount) {
  const done = await slotCommand(forAccount({action:'credit',amount}),{400:'Enter 100 to 100’000 credits, in steps of 100.',404:'This account is gone.',
    409:slot?.personal && !moneyTarget() ? 'Exactly one player has to be there.' : 'More than 1’000’000 credits don’t fit.'},'moneyError');
  if (slot?.personal) await loadAccounts('moneyError');
  return done;
}
for (const b of $('moneyAmounts').children) b.onclick = () => addMoney(Number(b.dataset.money));
$('moneyForm').onsubmit = async event => {
  event.preventDefault();
  if (await addMoney($('moneyValue').valueAsNumber)) $('moneyValue').value = '';
};
$('moneyReset').onclick = () => confirmAction('Set the credit to zero?',
  moneyTarget() ? '“'+moneyTarget().name+'” loses all credits. The pot stays.' : 'The credit is removed from the machine. The pot stays.','Set to zero',
  async () => {
    await slotCommand(forAccount({action:'reset'}),{409:'Wait until the game is over.'},'moneyError');
    if (slot?.personal) loadAccounts('moneyError');
  });

// Debug mode: an admin starts whatever should be looked at.
const debugEvents = [
  ['Quick games',{whack:'Whack the fox',race:'Chicken race',buckets:'Where is Carmelo?',road:'Cross the road',tower:'Chicken tower',choir:'Chicken choir',slaughter:'Slaughterhouse'}],
  ['Party games',{fry:'Fry the chicken',throw:'Throw the chicken',egg:'Lay the golden egg',overrun:'Chicken overrun',basket:'Egg panic'}],
  ['Big moments',{winner:'Biggest winner ever',golden:'The golden egg'}],
  ['Spin, and the light stops on',{fruit:'A picked fruit',cherry:'Cherry',fox:'Fox',rotten:'Rotten egg',joker:'Carmelo'}],
  ['Spin, and the reels show',{corn:'Three corn',feathers:'Three feathers'}],
  ['Spin with a surprise',{blackout:'Blackout',ufo:'UFO',giant:'Giant chicken',parade:'Parade',parachute:'Parachute',disco:'Disco',splats:'Eggs on the screen',quake:'Earthquake'}]
];
async function debugEvent(event) {
  $('debugDialog').classList.add('busy');
  if (await slotCommand({action:'trigger',event},{403:'Log in as admin first.',409:event==='stop' ? 'The machine is closed.' : 'Close the video first.'},'debugError'))
    $('debugDialog').close();
  $('debugDialog').classList.remove('busy');
}
for (const [title,events] of debugEvents) {
  const group = document.createElement('fieldset'), legend = document.createElement('legend');
  legend.textContent = title;
  group.append(legend);
  for (const [event,label] of Object.entries(events)) {
    const b = document.createElement('button');
    b.type = 'button';
    b.className = 'outline';
    b.dataset.event = event;
    b.textContent = label;
    b.onclick = () => debugEvent(event);
    group.append(b);
  }
  $('debugEvents').append(group);
}
$('openDebug').onclick = () => {
  $('debugError').textContent = '';
  $('debugDialog').showModal();
};
$('closeDebug').onclick = () => $('debugDialog').close();
$('debugStop').onclick = () => debugEvent('stop');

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
  if (document.hidden || onlyCasino || over) return;
  // Another tab may have paired since the login page opened.
  if (!connection && !pinDeadline) connection = {renewAt:0};
  refresh();
});
(async () => {
  const code = visitCode();
  if ((code || sessionStorage.getItem('player')) && await startVisit(code)) return;
  await refresh();
})();
