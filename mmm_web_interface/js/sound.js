// Sound row (keyboard build only, see FoxWizard_Reface/SOUND_PROTOCOL.md). The row shows only after the unit answers
// SOUND_GET with SOUND_DATA. Other units ignore SOUND_GET, so for them and with no unit the row stays hidden.
import { SOUND_PATCHES } from './soundPatches.js';

const CHANNELS = 4;
const SAMPLE_SLOTS = 16;
const SAMPLE_RATE = 22050;
const MAX_FRAMES = 131072;
const SOURCE = { PATCH: 0, SAMPLES: 1 };
const MAX_VOICES = { [SOURCE.PATCH]: 8, [SOURCE.SAMPLES]: 6 };
const EFFECTS = [['Chorus', 1], ['Reverb', 2], ['Echo', 4]];
const NOTE_NAMES = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'];
const AUDIO_EXT = /\.(wav|wave|aif|aiff|aifc|mp3|ogg|oga|flac|m4a|aac|opus|webm|caf)$/i;
const ERR = { BAD_INDEX: 1, BAD_DATA: 2, FULL: 3 };

function noteName(n) { return `${NOTE_NAMES[n % 12]}${Math.floor(n / 12) - 1}`; }

function escapeHtml(text) {
  return String(text).replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
}

/** Mono 16-bit little-endian PCM at 22,050 Hz, at most MAX_FRAMES frames, from any audio file the browser can read. */
async function fileToPcm(file) {
  const decoder = new OfflineAudioContext(1, 1, SAMPLE_RATE);
  const decoded = await decoder.decodeAudioData(await file.arrayBuffer());
  const frames = Math.max(1, Math.min(MAX_FRAMES, Math.ceil(decoded.duration * SAMPLE_RATE)));
  // A one channel destination mixes every input channel down to mono, and the context's rate does the resampling.
  const ctx = new OfflineAudioContext(1, frames, SAMPLE_RATE);
  const src = ctx.createBufferSource();
  src.buffer = decoded;
  src.connect(ctx.destination);
  src.start();
  const mono = (await ctx.startRendering()).getChannelData(0);
  const pcm = new Uint8Array(frames * 2);
  const view = new DataView(pcm.buffer);
  for (let i = 0; i < frames; i++) {
    const v = Math.max(-1, Math.min(1, mono[i]));
    view.setInt16(i * 2, Math.round(v * 32767), true);
  }
  return pcm;
}

/** The sample name from a file name: no extension, no leading note number, printable ASCII, up to 16 characters. */
function sampleName(fileName) {
  const base = fileName.replace(/^.*[\\/]/, '').replace(/\.[^.]+$/, '');
  const rest = base.replace(/^\d+[\s._-]*/, '');
  return (rest || base).replace(/[^\x20-\x7E]/g, '?').trim().slice(0, 16);
}

function leadingNote(fileName) {
  const m = fileName.replace(/^.*[\\/]/, '').match(/^(\d+)/);
  if (!m) return null;
  const n = parseInt(m[1], 10);
  return n <= 127 ? n : null;
}

export function setupSound(device, { toast }) {
  const row = document.getElementById('soundRow');
  let present = false;
  let loadId = 0;           // a newer connect or disconnect makes older loads stop
  let channels = [];        // { source, patch, voices, level, effects, sampleCount, usedKb, freeKb, samples: [], busy, progress }
  let pickChannel = 0;

  const filesInput = Object.assign(document.createElement('input'), { type: 'file', accept: 'audio/*', multiple: true, hidden: true });
  const folderInput = Object.assign(document.createElement('input'), { type: 'file', multiple: true, hidden: true });
  folderInput.webkitdirectory = true;
  document.body.append(filesInput, folderInput);

  function hide() {
    loadId++;
    present = false;
    channels = [];
    row.hidden = true;
    row.innerHTML = '';
  }

  async function loadSamples(ch, id) {
    const c = channels[ch];
    const samples = [];
    if (c.sampleCount > 0) {
      for (let i = 0; i < SAMPLE_SLOTS; i++) {
        const info = await device.getSampleInfo(ch, i);
        if (id !== loadId) return false;
        if (info.present) samples.push({ index: i, ...info });
      }
    }
    c.samples = samples.sort((a, b) => a.note - b.note);
    return true;
  }

  /** Reads all four channels. Called once the unit's settings have loaded after a connect. */
  async function onConnect() {
    const id = ++loadId;
    const first = await device.getSound(0);
    if (id !== loadId || !first) return;
    const found = [first];
    for (let ch = 1; ch < CHANNELS; ch++) {
      const s = await device.getSound(ch);
      if (id !== loadId) return;
      if (!s) { toast(`Sound ${ch + 1} did not answer`, 'error'); return; }
      found.push(s);
    }
    channels = found.map((s) => ({ ...s, samples: [], busy: false, progress: '' }));
    try {
      for (let ch = 0; ch < CHANNELS; ch++) if (!(await loadSamples(ch, id))) return;
    } catch {
      if (id === loadId) toast('The sample list did not load', 'error');
    }
    if (id !== loadId) return;
    present = true;
    render();
  }

  async function refreshChannel(ch) {
    const id = loadId;
    const s = await device.getSound(ch);
    if (id !== loadId || !s) return;
    Object.assign(channels[ch], s);
    for (const other of channels) { other.usedKb = s.usedKb; other.freeKb = s.freeKb; } // sample memory is shared by all four
    try { await loadSamples(ch, id); } catch { toast('The sample list did not load', 'error'); }
  }

  function cardHtml(c, ch) {
    const opt = (v, cur, label) => `<option value="${v}" ${cur === v ? 'selected' : ''}>${escapeHtml(label)}</option>`;
    const samples = c.source === SOURCE.SAMPLES;
    const dis = c.busy ? 'disabled' : '';
    const patches = SOUND_PATCHES.map((name, i) => (name || i === c.patch ? opt(i, c.patch, name ? `${i} ${name}` : `${i}`) : '')).join('');
    const maxVoices = MAX_VOICES[c.source] || 8;
    const cell = (title, control) => `<div class="sound-field"><p class="sound-field-title">${title}</p>${control}</div>`;
    return `<div class="sound-card" data-sound-ch="${ch}">
      <h3 class="sound-card-title">Sound ${ch + 1}</h3>
      ${cell('Source', `<select data-sound-field="source" ${dis}>${opt(SOURCE.PATCH, c.source, 'Synth Patch')}${opt(SOURCE.SAMPLES, c.source, 'Samples')}</select>`)}
      ${samples ? '' : cell('Patch', `<select data-sound-field="patch" ${dis}>${patches}</select>`)}
      ${cell('Voices', `<select data-sound-field="voices" ${dis}>${Array.from({ length: maxVoices }, (_, k) => opt(k + 1, c.voices, String(k + 1))).join('')}</select>`)}
      ${cell('Level', `<div class="sound-level"><input type="range" min="0" max="127" value="${c.level}" data-sound-field="level" ${dis}><span class="sound-level-value">${c.level}</span></div>`)}
      <div class="sound-effects">${EFFECTS.map(([label, bit]) => `<label class="sound-effect"><span class="sound-field-title">${label}</span>
        <span class="switch switch-green"><input type="checkbox" data-sound-effect="${bit}" ${c.effects & bit ? 'checked' : ''} ${dis}><span class="switch-track"><span class="switch-thumb"></span></span></span></label>`).join('')}</div>
      ${samples ? `<div class="sound-samples">
        ${c.samples.length ? `<ul class="sound-sample-list">${c.samples.map((s) => `<li><span class="sound-sample-note">${noteName(s.note)}</span> ${escapeHtml(s.name || 'Sample')}</li>`).join('')}</ul>` : '<p class="sound-note">No samples yet.</p>'}
        <div class="sound-sample-actions">
          <button type="button" class="btn btn-ghost btn-tiny" data-sound-action="files" ${dis}>Add Samples</button>
          <button type="button" class="btn btn-ghost btn-tiny" data-sound-action="folder" ${dis}>Add Folder</button>
          <button type="button" class="btn btn-ghost btn-tiny" data-sound-action="clear" ${dis || (c.samples.length ? '' : 'disabled')}>Clear Samples</button>
        </div>
        <p class="sound-note" data-sound-progress>${escapeHtml(c.progress)}</p>
      </div>` : ''}
    </div>`;
  }

  function render() {
    row.hidden = !present;
    if (!present) { row.innerHTML = ''; return; }
    row.innerHTML = `
      <div class="sound-row-header"><h2 class="sound-row-heading">Sound</h2></div>
      <div class="sound-cards">${channels.map((c, ch) => `<div class="sound-card-wrap">${cardHtml(c, ch)}${c.source === SOURCE.SAMPLES ? `<p class="sound-kb">${c.usedKb.toLocaleString()} KB used, ${c.freeKb.toLocaleString()} KB free.</p>` : ''}</div>`).join('')}</div>`;
  }

  function setProgress(ch, text) {
    channels[ch].progress = text;
    const el = row.querySelector(`[data-sound-ch="${ch}"] [data-sound-progress]`);
    if (el) el.textContent = text;
  }

  async function sendCard(ch) {
    const c = channels[ch];
    try {
      await device.setSound(ch, c);
    } catch {
      toast(`Sound ${ch + 1} did not take the change`, 'error');
      await refreshChannel(ch);
    }
    render();
  }

  row.addEventListener('input', (e) => {
    if (e.target.dataset.soundField !== 'level') return;
    const value = e.target.closest('.sound-level')?.querySelector('.sound-level-value');
    if (value) value.textContent = e.target.value;
  });

  row.addEventListener('change', (e) => {
    const card = e.target.closest('[data-sound-ch]');
    if (!card || !device.connected) return;
    const ch = parseInt(card.dataset.soundCh, 10);
    const c = channels[ch];
    if (!c || c.busy) return;
    const field = e.target.dataset.soundField;
    const bit = parseInt(e.target.dataset.soundEffect, 10);
    if (field) {
      c[field] = parseInt(e.target.value, 10);
      if (field === 'source') c.voices = Math.min(c.voices, MAX_VOICES[c.source]);
    } else if (bit) {
      c.effects = e.target.checked ? c.effects | bit : c.effects & ~bit;
    } else return;
    sendCard(ch);
  });

  row.addEventListener('click', async (e) => {
    const btn = e.target.closest('[data-sound-action]');
    const card = e.target.closest('[data-sound-ch]');
    if (!btn || !card || !device.connected) return;
    pickChannel = parseInt(card.dataset.soundCh, 10);
    const action = btn.dataset.soundAction;
    if (action === 'files') { filesInput.value = ''; filesInput.click(); }
    else if (action === 'folder') { folderInput.value = ''; folderInput.click(); }
    else if (action === 'clear') clearSamples(pickChannel);
  });

  async function clearSamples(ch) {
    const c = channels[ch];
    c.busy = true;
    render();
    try {
      await device.clearSamples(ch);
      setProgress(ch, '');
    } catch {
      toast(`Sound ${ch + 1} did not clear its samples`, 'error');
    }
    await refreshChannel(ch);
    c.busy = false;
    render();
  }

  const onPicked = (input) => () => {
    const files = Array.from(input.files || []).filter((f) => (f.type || '').startsWith('audio/') || AUDIO_EXT.test(f.name));
    if (!files.length) { if (input.files?.length) toast('No audio files were found', 'error'); return; }
    addSamples(pickChannel, files);
  };
  filesInput.addEventListener('change', onPicked(filesInput));
  folderInput.addEventListener('change', onPicked(folderInput));

  /** Notes from the file names: a leading number, else C4 for a lone sample, else 36 upward in name order. */
  function planNotes(c, files) {
    const used = new Set(c.samples.map((s) => s.note));
    const plan = files.map((f) => ({ file: f, note: leadingNote(f.name) }));
    plan.forEach((p) => { if (p.note !== null) used.add(p.note); });
    const unnumbered = plan.filter((p) => p.note === null);
    if (unnumbered.length === 1 && files.length === 1 && !c.samples.length) unnumbered[0].note = 60;
    else {
      let next = 36;
      for (const p of unnumbered) {
        while (used.has(next) && next < 127) next++;
        p.note = next;
        used.add(next);
      }
    }
    return plan;
  }

  async function addSamples(ch, picked) {
    const c = channels[ch];
    if (!c || c.busy) return;
    const files = picked.slice().sort((a, b) => (a.webkitRelativePath || a.name).localeCompare(b.webkitRelativePath || b.name, undefined, { numeric: true }));
    const taken = new Set(c.samples.map((s) => s.index));
    const free = Array.from({ length: SAMPLE_SLOTS }, (_, i) => i).filter((i) => !taken.has(i));
    if (!free.length) { toast(`Sound ${ch + 1} already holds ${SAMPLE_SLOTS} samples. Clear Samples first.`, 'error'); return; }
    if (files.length > free.length) toast(`Sound ${ch + 1} has room for ${free.length} more sample${free.length === 1 ? '' : 's'}. Only the first ${free.length} are added.`, 'warn');
    const plan = planNotes(c, files.slice(0, free.length));
    c.busy = true;
    render();
    let sent = 0;
    try {
      for (let k = 0; k < plan.length; k++) {
        const { file, note } = plan[k];
        const name = sampleName(file.name);
        const label = `${name || 'Sample'} (${k + 1} of ${plan.length})`;
        setProgress(ch, `Reading ${label}.`);
        let pcm;
        try { pcm = await fileToPcm(file); } catch {
          toast(`${file.name} could not be read as audio`, 'error');
          continue;
        }
        let shown = -1;
        await device.uploadSample(ch, free[k], note, pcm, name, (done, total) => {
          const pct = Math.floor((done * 100) / total);
          if (pct !== shown) { shown = pct; setProgress(ch, `Sending ${label}, ${pct}%.`); }
        });
        sent++;
      }
      setProgress(ch, sent ? `${sent} sample${sent === 1 ? '' : 's'} added.` : '');
    } catch (err) {
      if (err.status === ERR.FULL) {
        const msg = `The samples do not fit. The FoxWizard has ${c.freeKb.toLocaleString()} KB free for samples.`;
        setProgress(ch, msg);
        toast(msg, 'error');
      } else if (err.status === ERR.BAD_DATA) {
        setProgress(ch, 'The FoxWizard refused the sample.');
        toast('The FoxWizard refused the sample', 'error');
      } else {
        setProgress(ch, 'Sending stopped. The FoxWizard did not answer.');
        toast('Sending samples stopped', 'error');
      }
    }
    if (device.connected) await refreshChannel(ch);
    if (channels[ch] !== c) return; // disconnected while sending
    c.busy = false;
    render();
  }

  device.addEventListener('status', (e) => { if (e.detail.state !== 'connected') hide(); });

  return { onConnect };
}
