// The sound engine and the USB Host side it stands in for.
//
// The main brain talks to a USB Host side over a link. Here that link ends in this file, which tells the main brain that four USB
// devices named Sound 1 to Sound 4 are on USB Host 1 to 4. A route to USB Host n plays Sound n, on any MIDI channel. Each Sound is an
// AMY synth (a patch) or up to 16 samples, on its own effects bus with Chorus, Reverb and Echo. Settings and samples are kept in
// flash and changed from Patchling, see ../SOUND_PROTOCOL.md.
//
// Threads: the sound task on core 0 owns AMY, the link's far end and every sample in PSRAM. The main brain's loop (core 1) answers
// the SysEx, writes the files and the settings, and asks the sound task to apply them.

#include "esp32-hal-tinyusb.h"
#include "soc/rtc_cntl_reg.h"
#include <Arduino.h>
#include <AMY-Arduino.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <atomic>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "noface.h"
#include "noface_config.h"
#include "noface_pipe.h"
#include "../../foxwizard_link.h"

extern "C" {
void convert_midi_bytes_to_messages(uint8_t *data, size_t len, uint8_t usb);
amy_err_t esp32_setup_i2s();
size_t amy_i2s_write(const uint8_t *buffer, size_t nbytes);
int16_t *pcm_load(uint16_t preset_number, uint32_t length, uint32_t samplerate, uint8_t channels, float midinote, uint32_t loopstart, uint32_t loopend);
}

// The main brain's reply functions, FoxWizard_Main.ino.
void beginReply(uint8_t cmd);
void appendReply(uint8_t b);
void sendReply(uint8_t sourcePort);
void sendAck(uint8_t sourcePort, uint8_t originalCmd, uint8_t status, uint8_t checksum, uint16_t extra);
uint8_t unpack7(const uint8_t *packed, uint8_t packedLen, uint8_t *out);

namespace {

// ---- Settings ---------------------------------------------------------------------------------------------------------------
constexpr uint8_t SRC_PATCH = 0, SRC_SAMPLES = 1;
constexpr uint8_t FX_CHORUS = 1, FX_REVERB = 2, FX_ECHO = 4;

struct SoundCfg {
  uint8_t source;
  uint8_t voices;
  uint8_t level;
  uint8_t fx;
  uint16_t patch;
};

const SoundCfg FACTORY[NOFACE_SOUND_CHANNELS] = {
    {SRC_PATCH, 4, 100, FX_CHORUS | FX_REVERB | FX_ECHO, 14},
    {SRC_PATCH, 1, 100, FX_CHORUS | FX_REVERB | FX_ECHO, 36},
    {SRC_PATCH, 2, 100, FX_CHORUS | FX_REVERB | FX_ECHO, 128},
    {SRC_PATCH, 1, 100, FX_CHORUS | FX_REVERB | FX_ECHO, 258},
};

SoundCfg cfg[NOFACE_SOUND_CHANNELS];
portMUX_TYPE cfgMux = portMUX_INITIALIZER_UNLOCKED;
std::atomic<uint32_t> pendingApply{0};  // bit n: apply channel n's settings
std::atomic<uint32_t> pendingReload{0}; // bit n: load channel n's samples again

void loadCfg() {
  memcpy(cfg, FACTORY, sizeof(cfg));
  Preferences p;
  p.begin("rfsnd", true);
  if (p.getBytesLength("cfg") == sizeof(cfg)) p.getBytes("cfg", cfg, sizeof(cfg));
  p.end();
}

void saveCfg() {
  SoundCfg copy[NOFACE_SOUND_CHANNELS];
  portENTER_CRITICAL(&cfgMux);
  memcpy(copy, cfg, sizeof(copy));
  portEXIT_CRITICAL(&cfgMux);
  Preferences p;
  p.begin("rfsnd", false);
  p.putBytes("cfg", copy, sizeof(copy));
  p.end();
}

SoundCfg cfgOf(uint8_t ch) {
  portENTER_CRITICAL(&cfgMux);
  const SoundCfg c = cfg[ch];
  portEXIT_CRITICAL(&cfgMux);
  return c;
}

// ---- Sample files -----------------------------------------------------------------------------------------------------------
// /snd/cC_II.pcm: a 32 byte header, then the 16-bit mono PCM at NOFACE_SAMPLE_RATE.
struct SampleHeader {
  char magic[4];   // "RFS1"
  uint8_t note;
  uint8_t reserved[3];
  uint32_t frames;
  uint32_t rate;
  char name[16];
};
static_assert(sizeof(SampleHeader) == 32, "the header is 32 bytes");

const char *const UPLOAD_TMP = "/snd/up.tmp";

void samplePath(uint8_t ch, uint8_t idx, char *out) { snprintf(out, 24, "/snd/c%u_%02u.pcm", ch, idx); }

bool readHeader(uint8_t ch, uint8_t idx, SampleHeader &h) {
  char path[24];
  samplePath(ch, idx, path);
  if (!LittleFS.exists(path)) return false;
  File f = LittleFS.open(path, "r");
  if (!f) return false;
  const bool ok = f.read((uint8_t *)&h, sizeof(h)) == sizeof(h) && memcmp(h.magic, "RFS1", 4) == 0;
  f.close();
  return ok;
}

uint32_t samplesBytes(int skipCh = -1, int skipIdx = -1, uint8_t *countOut = nullptr, uint8_t countCh = 0) {
  uint32_t total = 0;
  uint8_t count = 0;
  for (uint8_t ch = 0; ch < NOFACE_SOUND_CHANNELS; ++ch) {
    for (uint8_t i = 0; i < NOFACE_SAMPLES_PER_CHANNEL; ++i) {
      SampleHeader h;
      if (!readHeader(ch, i, h)) continue;
      if (ch == countCh) ++count;
      if (ch == skipCh && i == skipIdx) continue;
      total += h.frames * 2;
    }
  }
  if (countOut) *countOut = count;
  return total;
}

// ---- The sound task's side ---------------------------------------------------------------------------------------------------
struct Loaded {
  bool present;
  uint8_t note;
};
Loaded loaded[NOFACE_SOUND_CHANNELS][NOFACE_SAMPLES_PER_CHANNEL];
uint8_t loadedCount[NOFACE_SOUND_CHANNELS];
int8_t firstLoaded[NOFACE_SOUND_CHANNELS];
SoundCfg live[NOFACE_SOUND_CHANNELS];     // what AMY has now
int8_t voiceNote[NOFACE_SOUND_CHANNELS][NOFACE_SAMPLE_VOICES_MAX];
uint8_t nextVoice[NOFACE_SOUND_CHANNELS];

uint16_t presetOf(uint8_t ch, uint8_t idx) { return (uint16_t)(NOFACE_SAMPLE_PRESET_BASE + ch * NOFACE_SAMPLES_PER_CHANNEL + idx); }
uint16_t oscOf(uint8_t ch, uint8_t v) { return (uint16_t)(NOFACE_SAMPLE_OSC_BASE + ch * NOFACE_SAMPLE_VOICES_MAX + v); }

void stopSampleVoices(uint8_t ch) {
  for (uint8_t v = 0; v < NOFACE_SAMPLE_VOICES_MAX; ++v) {
    amy_event e = amy_default_event();
    e.osc = oscOf(ch, v);
    e.velocity = 0;
    amy_add_event(&e);
    voiceNote[ch][v] = -1;
  }
}

void applyFx(uint8_t ch, uint8_t fx) {
  amy_event e = amy_default_event();
  e.bus = ch;
  e.chorus_level = (fx & FX_CHORUS) ? 0.6f : 0.0f;
  amy_add_event(&e);
  e = amy_default_event();
  e.bus = ch;
  e.reverb_level = (fx & FX_REVERB) ? 0.25f : 0.0f;
  e.reverb_liveness = 0.85f;
  e.reverb_damping = 0.5f;
  amy_add_event(&e);
  e = amy_default_event();
  e.bus = ch;
  e.echo_level = (fx & FX_ECHO) ? 0.2f : 0.0f;
  e.echo_delay_ms = 375.0f;
  e.echo_feedback = 0.3f;
  e.echo_filter_coef = 0.4f; // a little darker each repeat
  amy_add_event(&e);
}

void applyChannel(uint8_t ch) {
  const SoundCfg c = cfgOf(ch);
  const uint8_t synth = (uint8_t)(ch + 1);
  stopSampleVoices(ch);
  amy_event e = amy_default_event();
  e.synth = synth;
  if (c.source == SRC_PATCH) {
    e.patch_number = c.patch;
    e.num_voices = c.voices < 1 ? 1 : (c.voices > NOFACE_SYNTH_VOICES_MAX ? NOFACE_SYNTH_VOICES_MAX : c.voices);
    amy_add_event(&e);
    e = amy_default_event();
    e.synth = synth;
    e.bus = ch;
    amy_add_event(&e);
    e = amy_default_event();
    e.synth = synth;
    e.synth_level = c.level / 127.0f;
    amy_add_event(&e);
  } else if (live[ch].source == SRC_PATCH || live[ch].voices) {
    e.num_voices = 0; // the synth is let go, its oscillators go back to the pool
    amy_add_event(&e);
  }
  applyFx(ch, c.fx);
  live[ch] = c;
  if (c.source != SRC_PATCH) live[ch].voices = 0;
}

void unloadChannel(uint8_t ch) {
  for (uint8_t i = 0; i < NOFACE_SAMPLES_PER_CHANNEL; ++i) {
    if (loaded[ch][i].present) pcm_unload_preset(presetOf(ch, i));
    loaded[ch][i].present = false;
  }
  loadedCount[ch] = 0;
  firstLoaded[ch] = -1;
}

// Straight from the file into the PSRAM AMY hands back. Done only after a block has rendered since the voices were stopped.
void loadChannel(uint8_t ch) {
  unloadChannel(ch);
  for (uint8_t i = 0; i < NOFACE_SAMPLES_PER_CHANNEL; ++i) {
    SampleHeader h;
    if (!readHeader(ch, i, h) || h.frames == 0 || h.frames > NOFACE_SAMPLE_MAX_FRAMES) continue;
    char path[24];
    samplePath(ch, i, path);
    File f = LittleFS.open(path, "r");
    if (!f) continue;
    f.seek(sizeof(SampleHeader));
    int16_t *ram = pcm_load(presetOf(ch, i), h.frames, h.rate ? h.rate : NOFACE_SAMPLE_RATE, 1, (float)h.note, 0, 0);
    if (ram) {
      const size_t want = h.frames * 2;
      const size_t got = f.read((uint8_t *)ram, want);
      if (got < want) memset((uint8_t *)ram + got, 0, want - got);
      loaded[ch][i].present = true;
      loaded[ch][i].note = h.note;
      if (firstLoaded[ch] < 0) firstLoaded[ch] = (int8_t)i;
      ++loadedCount[ch];
    }
    f.close();
  }
}

// One sample: pitched across the keys. Two or more: a kit, each sample on its own note, played to its end.
void sampleNote(uint8_t ch, uint8_t note, uint8_t vel) {
  if (!loadedCount[ch]) return;
  const SoundCfg &c = live[ch];
  const uint8_t voices = c.voices ? c.voices : cfgOf(ch).voices;
  const uint8_t pool = voices < 1 ? 1 : (voices > NOFACE_SAMPLE_VOICES_MAX ? NOFACE_SAMPLE_VOICES_MAX : voices);
  const bool kit = loadedCount[ch] > 1;
  if (vel == 0) {
    if (kit) return;
    for (uint8_t v = 0; v < pool; ++v) {
      if (voiceNote[ch][v] != (int8_t)note) continue;
      amy_event e = amy_default_event();
      e.osc = oscOf(ch, v);
      e.velocity = 0;
      amy_add_event(&e);
      voiceNote[ch][v] = -1;
    }
    return;
  }
  int idx = firstLoaded[ch];
  if (kit) {
    idx = -1;
    for (uint8_t i = 0; i < NOFACE_SAMPLES_PER_CHANNEL; ++i) if (loaded[ch][i].present && loaded[ch][i].note == note) { idx = i; break; }
    if (idx < 0) return;
  }
  const uint8_t v = (uint8_t)(nextVoice[ch] % pool);
  nextVoice[ch] = (uint8_t)((v + 1) % pool);
  amy_event e = amy_default_event();
  e.osc = oscOf(ch, v);
  e.wave = PCM;
  e.preset = (int16_t)presetOf(ch, (uint8_t)idx);
  e.bus = ch;
  e.midi_note = (float)note;
  e.velocity = (vel / 127.0f) * (cfgOf(ch).level / 127.0f);
  amy_add_event(&e);
  voiceNote[ch][v] = (int8_t)note;
}

// A MIDI 1.0 message for Sound ch, on whatever channel it came.
void soundMessage(uint8_t ch, const uint8_t *m, uint8_t len) {
  const uint8_t type = m[0] & 0xF0;
  if (type < 0x80 || type > 0xE0) return;
  if (live[ch].source == SRC_SAMPLES || (cfgOf(ch).source == SRC_SAMPLES)) {
    if (type == 0x90) sampleNote(ch, m[1], m[2]);
    else if (type == 0x80) sampleNote(ch, m[1], 0);
    else if (type == 0xB0 && (m[1] == 120 || m[1] == 123)) stopSampleVoices(ch);
    return;
  }
  uint8_t b[3] = {(uint8_t)(type | ch), len > 1 ? m[1] : (uint8_t)0, len > 2 ? m[2] : (uint8_t)0};
  convert_midi_bytes_to_messages(b, len, 1);
}

// ---- The USB Host side, as far as the main brain can tell -------------------------------------------------------------------
LinkFrameReader linkReader;
LinkMessageReader linkMessage;
fw::ump::UmpToUsbMidi linkDown[LINK_PORT_COUNT];
uint8_t reservedSlots = 0;
uint32_t lastMapMs = 0, lastFlowMs = 0, lastNameMs = 0;
uint8_t nextName = 0;
// With no DAC fitted the sound engine sleeps: AMY never starts, nothing renders, and USB Host 1-4 show nothing plugged in.
// The link to the main brain still runs, so Patchling keeps seeing the USB Host side.
constexpr bool SOUND_ON = NOFACE_DAC;
constexpr uint8_t SOUND_SLOTS_MASK = SOUND_ON ? 0x0F : 0; // USB Host 1-4, bits 0-3 in the slot masks
constexpr uint32_t NAME_EVERY_MS = 1250; // one Sound name at a time, so all four take 5 s and never arrive as one burst

bool sendControl(uint8_t type, uint8_t d1, uint8_t d2, uint8_t d3) {
  NofacePipe &p = noface_host_pipe_far();
  if (p.availableForWrite() < LINK_FRAME_BYTES) return false;
  const uint8_t pkt[4] = {type, d1, d2, d3};
  LinkFrame f;
  encodeLinkFrame(LINK_PORT_CONTROL, pkt, f);
  p.write(f.b, LINK_FRAME_BYTES);
  return true;
}

void serviceHostOut() {
  const uint32_t now = millis();
  if (now - lastFlowMs >= FLOW_REPEAT_MS) { // never paused: the sound task keeps up
    lastFlowMs = now;
    sendControl(CONTROL_FLOW, 0, 0, 0);
  }
  if (now - lastMapMs >= 250) {
    lastMapMs = now;
    sendControl(CONTROL_PORT_MAP, SOUND_SLOTS_MASK, NOFACE_HOST_FW_VERSION, 0);
    sendControl(CONTROL_HOST_RESTART, RESTART_NONE, 0, 0);
    sendControl(CONTROL_HOST_HUB, 4, 1, 0); // one 4-jack hub, so Patchling shows USB Host 1-4
    sendControl(CONTROL_SLOT_RESERVE, (uint8_t)(reservedSlots & ~SOUND_SLOTS_MASK & 0x7F), 0, 0);
  }
  // The names never change, so they go last: only when nothing else waits in the link, never ahead of anything.
  const bool linkEmpty = noface_host_pipe_far().availableForWrite() >= (int)NOFACE_PIPE_BYTES - 1;
  if (SOUND_ON && linkEmpty && (lastNameMs == 0 || now - lastNameMs >= NAME_EVERY_MS)) {
    lastNameMs = now ? now : 1;
    const uint8_t s = nextName;
    nextName = (uint8_t)((nextName + 1) % NOFACE_SOUND_CHANNELS);
    char name[NAME_CHARS + 1] = {0};
    snprintf(name, sizeof(name), "Sound %u", s + 1);
    for (uint8_t chunk = 0; chunk < NAME_CHUNKS; ++chunk) {
      uint8_t chars[2];
      nameChunk(name, chunk, chars);
      sendControl(CONTROL_DEVICE_NAME, (uint8_t)((chunk << 4) | (s + 1)), chars[0], chars[1]);
    }
  }
}

void portMessage(uint8_t port, const uint32_t *words, uint8_t n) {
  uint8_t pkts[8][4];
  const uint8_t count = linkDown[port].push(words, n, pkts);
  for (uint8_t i = 0; i < count; ++i) {
    const uint8_t cin = pkts[i][0] & 0x0F;
    if (cin < 0x08 || cin > 0x0E) continue; // channel voice messages only
    const uint8_t len = (cin == 0x0C || cin == 0x0D) ? 2 : 3;
    if (port == LINK_PORT_ALL) {
      for (uint8_t ch = 0; ch < NOFACE_SOUND_CHANNELS; ++ch) soundMessage(ch, &pkts[i][1], len);
    } else {
      const uint8_t slot = hostSlotFromLink(port);
      if (slot >= 1 && slot <= NOFACE_SOUND_CHANNELS) soundMessage((uint8_t)(slot - 1), &pkts[i][1], len);
    }
  }
}

void serviceHostIn() {
  NofacePipe &p = noface_host_pipe_far();
  uint16_t budget = 2048;
  while (budget-- && p.available() > 0) {
    if (!linkReader.feed((uint8_t)p.read())) continue;
    uint32_t word;
    bool first;
    const uint8_t port = decodeLinkWord(linkReader.frame, word, first);
    if (port == LINK_PORT_CONTROL) {
      const uint8_t type = (uint8_t)(word >> 24) & 0x0F;
      if (type == CONTROL_SLOT_RESERVE) reservedSlots = (uint8_t)(word >> 16) & 0x7F;
      continue; // flow, brightness, USB activity and updates mean nothing here
    }
    uint32_t words[4];
    const uint8_t n = linkMessage.feed(word, first, words);
    if (n && SOUND_ON) portMessage(port, words, n); // asleep: read and let go, so the main brain's queue never fills
  }
}

// ---- The task ---------------------------------------------------------------------------------------------------------------
void soundTask(void *) {
  if (!SOUND_ON) {
    for (;;) {
      serviceHostIn();
      serviceHostOut();
      pendingApply.exchange(0);
      pendingReload.exchange(0);
      vTaskDelay(pdMS_TO_TICKS(5));
    }
  }
  amy_config_t c = amy_default_config();
  c.features.default_synths = 0;
  c.features.startup_bleep = 0;
  c.features.audio_in = 0;
  c.platform.multithread = 0; // AMY's own render thread would sit on core 1 above the main brain's loop
  c.platform.multicore = 0;
  c.audio = AMY_AUDIO_IS_NONE; // this task writes the DAC, after undoing AMY's -6 dB on ESP32 (Loopanini's fix)
  c.midi = AMY_MIDI_IS_NONE;
  c.overload_threshold = 0; // AMY's failsafe would wipe every synth and sample, Loopanini found
  // AMYboard's caps (AMY's own ESP32-S3 board, api.c): the big tables in PSRAM, the render blocks in internal RAM. Internal RAM
  // is shared with the main brain and NimBLE here, and 4 echo lines alone are about 0.5 MB.
  c.ram_caps_events = MALLOC_CAP_SPIRAM;
  c.ram_caps_oscs = MALLOC_CAP_SPIRAM;
  c.ram_caps_synth = MALLOC_CAP_SPIRAM;
  c.ram_caps_delay = MALLOC_CAP_SPIRAM;
  c.ram_caps_sample = MALLOC_CAP_SPIRAM;
  c.ram_caps_sysex = MALLOC_CAP_SPIRAM;
  c.i2s_bclk = NOFACE_I2S_BCK_PIN;
  c.i2s_lrc = NOFACE_I2S_LRCK_PIN;
  c.i2s_dout = NOFACE_I2S_DIN_PIN;
  c.i2s_din = -1;
  c.i2s_mclk = -1;
  amy_start(c);
#if NOFACE_DAC
  esp32_setup_i2s();
#endif

  for (uint8_t ch = 0; ch < NOFACE_SOUND_CHANNELS; ++ch) {
    for (uint8_t v = 0; v < NOFACE_SAMPLE_VOICES_MAX; ++v) voiceNote[ch][v] = -1;
    firstLoaded[ch] = -1;
    loadChannel(ch);
    applyChannel(ch);
  }

  uint32_t reloadAfterBlock = 0;
  for (;;) {
    serviceHostIn();
    serviceHostOut();
    const uint32_t apply = pendingApply.exchange(0);
    for (uint8_t ch = 0; ch < NOFACE_SOUND_CHANNELS; ++ch) if (apply & (1u << ch)) applyChannel(ch);
    if (reloadAfterBlock) { // the voices were stopped a block ago, nothing plays these samples now
      for (uint8_t ch = 0; ch < NOFACE_SOUND_CHANNELS; ++ch) if (reloadAfterBlock & (1u << ch)) loadChannel(ch);
      reloadAfterBlock = 0;
    }
    const uint32_t reload = pendingReload.exchange(0);
    for (uint8_t ch = 0; ch < NOFACE_SOUND_CHANNELS; ++ch) if (reload & (1u << ch)) stopSampleVoices(ch);
    reloadAfterBlock = reload;

    int16_t *block = amy_update();
    for (int i = 0; i < AMY_BLOCK_SIZE * AMY_NCHANS; i++) {
      int32_t v = (int32_t)block[i] * 2;
      block[i] = (int16_t)(v > 32767 ? 32767 : (v < -32768 ? -32768 : v));
    }
#if NOFACE_DAC
    amy_i2s_write((const uint8_t *)block, AMY_BLOCK_SIZE * AMY_NCHANS * sizeof(int16_t)); // waits for room, paces the task
#else
    vTaskDelay(pdMS_TO_TICKS(AMY_BLOCK_SIZE * 1000 / AMY_SAMPLE_RATE)); // no DAC: a block's worth of time instead
#endif
  }
}

// ---- SysEx, in the main brain's loop ----------------------------------------------------------------------------------------
constexpr uint8_t CMD_SOUND_GET = 0x50, CMD_SOUND_DATA = 0x51, CMD_SOUND_SET = 0x52, CMD_SAMPLE_BEGIN = 0x53, CMD_SAMPLE_DATA = 0x54,
                  CMD_SAMPLE_END = 0x55, CMD_SAMPLE_CLEAR = 0x56, CMD_SAMPLE_INFO = 0x57, CMD_SAMPLE_INFO_DATA = 0x58,
                  CMD_PANEL_GET = 0x59, CMD_PANEL_DATA = 0x5A, CMD_DOWNLOAD = 0x5B;
constexpr uint8_t ACK_OK = 0, ACK_BAD_INDEX = 1, ACK_BAD_DATA = 2, ACK_FULL = 3;

struct Upload {
  bool open = false;
  uint8_t ch = 0, idx = 0;
  uint32_t frames = 0, written = 0;
  uint16_t nextChunk = 0;
  File file;
} up;

void uploadDrop() {
  if (up.file) up.file.close();
  if (up.open) LittleFS.remove(UPLOAD_TMP);
  up.open = false;
}

void replySoundData(uint8_t port, uint8_t ch) {
  const SoundCfg c = cfgOf(ch);
  uint8_t count = 0;
  const uint32_t used = samplesBytes(-1, -1, &count, ch);
  const uint32_t usedKb = (used + 1023) / 1024;
  const uint32_t freeKb = usedKb >= NOFACE_SAMPLES_TOTAL_KB ? 0 : NOFACE_SAMPLES_TOTAL_KB - usedKb;
  beginReply(CMD_SOUND_DATA);
  appendReply(ch);
  appendReply(c.source);
  appendReply(c.patch & 0x7F);
  appendReply((c.patch >> 7) & 0x7F);
  appendReply(c.voices);
  appendReply(c.level & 0x7F);
  appendReply(c.fx & 0x07);
  appendReply(count);
  appendReply(usedKb & 0x7F);
  appendReply((usedKb >> 7) & 0x7F);
  appendReply(freeKb & 0x7F);
  appendReply((freeKb >> 7) & 0x7F);
  sendReply(port);
}

}  // namespace

void nofaceSysex(uint8_t port, uint8_t cmd, const uint8_t *p, uint8_t len) {
  // Asleep: the Sound commands go unanswered, so Patchling shows no Sound row. The panel readout and the restart into download mode
  // still answer, flash_noface.sh needs the restart.
  if (!SOUND_ON && cmd != CMD_PANEL_GET && cmd != CMD_DOWNLOAD) return;
  switch (cmd) {
    case CMD_SOUND_GET:
      if (len < 1 || p[0] >= NOFACE_SOUND_CHANNELS) return;
      replySoundData(port, p[0]);
      return;

    case CMD_SOUND_SET: {
      if (len < 7 || p[0] >= NOFACE_SOUND_CHANNELS || p[1] > SRC_SAMPLES) { sendAck(port, cmd, ACK_BAD_DATA, 0, 0); return; }
      const uint8_t ch = p[0];
      SoundCfg c;
      c.source = p[1];
      c.patch = (uint16_t)(p[2] | (p[3] << 7));
      const uint8_t maxVoices = c.source == SRC_PATCH ? NOFACE_SYNTH_VOICES_MAX : NOFACE_SAMPLE_VOICES_MAX;
      c.voices = p[4] < 1 ? 1 : (p[4] > maxVoices ? maxVoices : p[4]);
      c.level = p[5] & 0x7F;
      c.fx = p[6] & 0x07;
      if (c.patch > 1055) { sendAck(port, cmd, ACK_BAD_DATA, 0, ch); return; }
      portENTER_CRITICAL(&cfgMux);
      cfg[ch] = c;
      portEXIT_CRITICAL(&cfgMux);
      saveCfg();
      pendingApply.fetch_or(1u << ch);
      sendAck(port, cmd, ACK_OK, 0, ch);
      return;
    }

    case CMD_SAMPLE_BEGIN: {
      uploadDrop();
      if (len < 6 || p[0] >= NOFACE_SOUND_CHANNELS || p[1] >= NOFACE_SAMPLES_PER_CHANNEL) { sendAck(port, cmd, ACK_BAD_DATA, 0, 0); return; }
      const uint32_t frames = (uint32_t)p[3] | ((uint32_t)p[4] << 7) | ((uint32_t)p[5] << 14);
      if (frames == 0 || frames > NOFACE_SAMPLE_MAX_FRAMES) { sendAck(port, cmd, ACK_BAD_DATA, 0, 0); return; }
      if (samplesBytes(p[0], p[1]) + frames * 2 > NOFACE_SAMPLES_TOTAL_KB * 1024) { sendAck(port, cmd, ACK_FULL, 0, 0); return; }
      SampleHeader h = {};
      memcpy(h.magic, "RFS1", 4);
      h.note = p[2] & 0x7F;
      h.frames = frames;
      h.rate = NOFACE_SAMPLE_RATE;
      for (uint8_t i = 0; i < 16 && 6 + i < len; ++i) h.name[i] = (char)((p[6 + i] >= 0x20 && p[6 + i] <= 0x7E) ? p[6 + i] : '?');
      LittleFS.mkdir("/snd");
      up.file = LittleFS.open(UPLOAD_TMP, "w");
      if (!up.file || up.file.write((const uint8_t *)&h, sizeof(h)) != sizeof(h)) { uploadDrop(); sendAck(port, cmd, ACK_FULL, 0, 0); return; }
      up.open = true;
      up.ch = p[0];
      up.idx = p[1];
      up.frames = frames;
      up.written = 0;
      up.nextChunk = 0;
      sendAck(port, cmd, ACK_OK, 0, 0);
      return;
    }

    case CMD_SAMPLE_DATA: {
      if (!up.open || len < 2) { sendAck(port, cmd, ACK_BAD_DATA, 0, 0); return; }
      const uint16_t chunk = (uint16_t)(p[0] | (p[1] << 7));
      if (chunk != up.nextChunk) {
        if (chunk + 1 == up.nextChunk) { sendAck(port, cmd, ACK_OK, 0, chunk); return; } // its ACK was lost, it is already written
        sendAck(port, cmd, ACK_BAD_INDEX, 0, up.nextChunk);
        return;
      }
      uint8_t raw[160];
      const uint8_t n = unpack7(p + 2, (uint8_t)(len - 2), raw);
      if (up.written + n > up.frames * 2 || up.file.write(raw, n) != n) { uploadDrop(); sendAck(port, cmd, ACK_BAD_DATA, 0, chunk); return; }
      up.written += n;
      ++up.nextChunk;
      sendAck(port, cmd, ACK_OK, 0, chunk);
      return;
    }

    case CMD_SAMPLE_END: {
      if (!up.open || up.written != up.frames * 2) { uploadDrop(); sendAck(port, cmd, ACK_BAD_DATA, 0, 0); return; }
      up.file.close();
      char path[24];
      samplePath(up.ch, up.idx, path);
      LittleFS.remove(path);
      const bool ok = LittleFS.rename(UPLOAD_TMP, path);
      up.open = false;
      if (!ok) { LittleFS.remove(UPLOAD_TMP); sendAck(port, cmd, ACK_FULL, 0, 0); return; }
      pendingReload.fetch_or(1u << up.ch);
      sendAck(port, cmd, ACK_OK, 0, 0);
      return;
    }

    case CMD_SAMPLE_CLEAR: {
      if (len < 1 || p[0] >= NOFACE_SOUND_CHANNELS) { sendAck(port, cmd, ACK_BAD_DATA, 0, 0); return; }
      for (uint8_t i = 0; i < NOFACE_SAMPLES_PER_CHANNEL; ++i) {
        char path[24];
        samplePath(p[0], i, path);
        if (LittleFS.exists(path)) LittleFS.remove(path);
      }
      pendingReload.fetch_or(1u << p[0]);
      sendAck(port, cmd, ACK_OK, 0, p[0]);
      return;
    }

    case CMD_SAMPLE_INFO: {
      if (len < 2 || p[0] >= NOFACE_SOUND_CHANNELS || p[1] >= NOFACE_SAMPLES_PER_CHANNEL) return;
      SampleHeader h = {};
      const bool present = readHeader(p[0], p[1], h);
      beginReply(CMD_SAMPLE_INFO_DATA);
      appendReply(p[0]);
      appendReply(p[1]);
      appendReply(present ? 1 : 0);
      appendReply(present ? (h.note & 0x7F) : 0);
      const uint32_t frames = present ? h.frames : 0;
      appendReply(frames & 0x7F);
      appendReply((frames >> 7) & 0x7F);
      appendReply((frames >> 14) & 0x7F);
      for (uint8_t i = 0; i < 16; ++i) appendReply(present ? ((uint8_t)h.name[i] & 0x7F) : 0);
      sendReply(port);
      return;
    }

    case CMD_PANEL_GET: { // the panel's readings, for testing: screen address, battery, pots, stick
      auto two = [](uint16_t v) { appendReply(v & 0x7F); appendReply((v >> 7) & 0x7F); };
      beginReply(CMD_PANEL_DATA);
      appendReply(nofacePanel.oledAddress & 0x7F);
      two(nofacePanel.batteryMv < 0 ? 0 : (uint16_t)nofacePanel.batteryMv);
      two(nofacePanel.velPot);
      two(nofacePanel.ceilingPot);
      two(nofacePanel.joyX);
      two(nofacePanel.joyY);
      appendReply(nofacePanel.stickLeft);
      appendReply(nofacePanel.spare);
      appendReply((uint8_t)(nofacePanel.octave + 2));
      sendReply(port);
      return;
    }

    case CMD_DOWNLOAD: { // restart into the chip's own USB download mode, so flash_noface.sh needs no buttons
      static const uint8_t WORD[5] = {'F', 'L', 'A', 'S', 'H'};
      if (len != 5 || memcmp(p, WORD, 5) != 0) return;
      delay(50); // the reply path is idle, let USB settle
      REG_WRITE(RTC_CNTL_OPTION1_REG, RTC_CNTL_FORCE_DOWNLOAD_BOOT);
      usb_persist_restart(RESTART_BOOTLOADER);
      return;
    }

    default:
      return;
  }
}

void nofaceFactoryReset() {
  nofaceKeybedFactoryReset();
  uploadDrop();
  for (uint8_t ch = 0; ch < NOFACE_SOUND_CHANNELS; ++ch) {
    for (uint8_t i = 0; i < NOFACE_SAMPLES_PER_CHANNEL; ++i) {
      char path[24];
      samplePath(ch, i, path);
      if (LittleFS.exists(path)) LittleFS.remove(path);
    }
  }
  portENTER_CRITICAL(&cfgMux);
  memcpy(cfg, FACTORY, sizeof(cfg));
  portEXIT_CRITICAL(&cfgMux);
  saveCfg();
  pendingReload.fetch_or(0x0F);
  pendingApply.fetch_or(0x0F);
}

// The main brain's setup() calls nofaceBegin() before it mounts the flash area, so the sound task mounts it first. LittleFS keeps
// one mount for both.
void nofaceSoundStart() {
  nofaceFsBegin();
  LittleFS.mkdir("/snd");
  loadCfg();
  xTaskCreatePinnedToCore(soundTask, "sound", 12288, nullptr, 4, nullptr, 0);
}
