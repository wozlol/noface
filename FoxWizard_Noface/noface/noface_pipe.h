#pragma once

// The serial links of the Hella, in memory. Each link is two one-way rings, one task writes and one task reads each ring, so the
// head and tail indexes are all the locking there is. NofacePipe has the parts of the serial port API the link code uses.

#include <stddef.h>
#include <stdint.h>
#include <atomic>
#include <new>
#include <stdlib.h>
#include "esp_heap_caps.h"

// A big table in PSRAM instead of internal RAM, made when the globals are, before setup(). The core has PSRAM ready by then.
template <typename T> struct NofaceBox { T v; };
template <typename T> T &nofacePsram() {
  void *p = heap_caps_calloc(1, sizeof(NofaceBox<T>), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!p) p = calloc(1, sizeof(NofaceBox<T>));
  return (new (p) NofaceBox<T>())->v;
}

template <size_t N>
struct NofaceRing {
  static_assert((N & (N - 1)) == 0, "a power of two");
  std::atomic<uint32_t> head{0}; // written by the writer
  std::atomic<uint32_t> tail{0}; // written by the reader
  uint8_t buf[N];

  size_t count() const { return head.load(std::memory_order_acquire) - tail.load(std::memory_order_acquire); }
  size_t space() const { return N - count(); }
  bool push(uint8_t b) {
    const uint32_t h = head.load(std::memory_order_relaxed);
    if (h - tail.load(std::memory_order_acquire) >= N) return false;
    buf[h & (N - 1)] = b;
    head.store(h + 1, std::memory_order_release);
    return true;
  }
  int pop() {
    const uint32_t t = tail.load(std::memory_order_relaxed);
    if (head.load(std::memory_order_acquire) == t) return -1;
    const uint8_t b = buf[t & (N - 1)];
    tail.store(t + 1, std::memory_order_release);
    return b;
  }
};

constexpr size_t NOFACE_PIPE_BYTES = 8192;
typedef NofaceRing<NOFACE_PIPE_BYTES> NofacePipeRing;

class NofacePipe {
 public:
  NofacePipe(NofacePipeRing &in, NofacePipeRing &out) : in_(in), out_(out) {}
  template <typename... A> void begin(A...) {}
  void setRxBufferSize(size_t) {}
  void setTxBufferSize(size_t) {}
  int available() const { return (int)in_.count(); }
  int read() { return in_.pop(); }
  int availableForWrite() const { return (int)out_.space(); }
  size_t write(uint8_t b) { return out_.push(b) ? 1 : 0; }
  size_t write(const uint8_t *p, size_t n) {
    size_t i = 0;
    while (i < n && out_.push(p[i])) ++i;
    return i;
  }
  void flush() {}

 private:
  NofacePipeRing &in_;
  NofacePipeRing &out_;
};

// The two ends of each link. The main brain's ends stand where its PIO serial ports were.
NofacePipe &noface_host_pipe_main(); // main brain to the USB Host side
NofacePipe &noface_host_pipe_far();  // the USB Host side (the sound engine) to the main brain
NofacePipe &noface_bt_pipe_main();   // main brain to the Bluetooth side
NofacePipe &noface_bt_pipe();        // the Bluetooth side to the main brain
