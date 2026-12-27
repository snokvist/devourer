/* SPDX-License-Identifier: BSD-3-Clause-Clear */
#pragma once

/* PcieBus — MT7921E / MT7922E over vfio-pci: BAR0 registers and the WFDMA0
 * descriptor rings. Polled; no interrupt is requested.
 *
 * It opens vfio itself instead of going through src/PcieTransport: that class
 * maps BAR2, addresses registers with 16 bits and picks a Realtek ring engine
 * from the device id. The container/group/slab half is the same and is the part
 * to share. */

#include <string>
#include <vector>

#include "Bus.h"

namespace mt7921 {

class PcieBus : public Bus {
public:
  /* `events`: entries of 2 KiB in the event ring. 8 is the kernel's and enough
   * for command replies; a program that streams through it needs far more. */
  explicit PcieBus(std::string bdf, uint32_t events = 8)
      : _bdf(std::move(bdf)), _events(events) {}
  ~PcieBus() override;

  bool open();
  uint16_t device_id() const { return _did; }

  uint32_t rr(uint32_t addr) override;
  void wr(uint32_t addr, uint32_t val) override;
  bool start() override;
  bool before_firmware() override;
  void after_firmware() override {}
  void stop() override;
  bool send_command(const uint8_t *buf, size_t len) override;
  bool send_firmware(const uint8_t *buf, size_t len) override;
  bool send_frame(const uint32_t txd[8], const uint8_t *frame,
                  size_t len) override;
  size_t frames_in_flight() const override { return _slots - _free.size(); }
  int poll(const RxFn &fn) override;
  /* The event ring alone. Another thread may use rr() and wr() meanwhile, but
   * for addresses at 0x18...... and 0x7......., which share one BAR0 window
   * unless map_fixed() knows them. */
  int poll_events(const RxFn &fn) { return poll_ring(_rx_event, fn); }

  /* The queue to the chip's loader, for a program that goes on sending through
   * it once its own code runs on the chip: nothing here uses it from then on
   * until the next start(). `buf` is the entries' own memory, `head` the entry
   * to fill next, by the chip's register: right in another process too. */
  struct FirmwareRing {
    uint32_t regs;
    void *desc;
    uint32_t n, head;
    uint8_t *buf;
    uint32_t buf_iova;
    size_t buf_len;
  };
  FirmwareRing firmware_ring();

  /* For a process forked between open() and start(), which has the same card and
   * memory, once the other one is dead: go on with the event ring where it
   * stopped, and end what start() began, however far it got. False: the chip
   * doesn't answer and was only cut off from memory. */
  void take_over_events();
  bool halt();
  /* What such a process needs open. */
  std::vector<int> fds() const { return {_container, _group, _device}; }
  void dump() override;

  /* The addresses the core uses that BAR0 has no window for. Anything not in
   * the map is refused: a read of an address nothing answers can hang the
   * Wi-Fi bus until a cold boot. */
  static bool map_fixed(uint32_t addr, uint32_t &off);

protected:
  /* open() from here on: `cfg` answers for config space at `cfg_off`. */
  bool rings(int cfg, uint64_t cfg_off);

  struct Desc {
    volatile uint32_t buf0, ctrl, buf1, info;
  };
  struct Ring {
    uint32_t regs = 0;
    Desc *desc = nullptr;
    uint32_t desc_iova = 0;
    uint8_t *buf = nullptr;
    uint32_t buf_iova = 0;
    uint32_t n = 0, buf_size = 0;
    uint32_t idx = 0; /* TX: next to fill. RX: next to look at. */
    std::vector<uint8_t> part; /* RX: a packet over several descriptors */
    bool skip = false;         /* RX: longer than any packet; drop to its end */
  };

  Ring _tx, _fwdl, _cmd, _rx_event, _rx_data, _rx_wa;

private:
  uint32_t bar_offset(uint32_t addr);
  uint32_t mmio_rr(uint32_t off) const;
  void mmio_wr(uint32_t off, uint32_t v);
  bool cfg_rw(uint32_t off, void *buf, size_t len, bool write);
  bool bus_master(bool on);
  bool carve(Ring &r, uint32_t regs, uint32_t n, uint32_t buf_size);
  void program(Ring &r, bool rx);
  bool dma_disable(bool reset);
  void dma_enable();
  bool ownership(bool driver);
  void rom_idle();
  bool wfsys_reset();
  bool push(Ring &r, const uint8_t *buf, size_t len);
  int poll_ring(Ring &r, const RxFn &fn);
  void tx_free(const uint8_t *p, size_t len);

  std::string _bdf;
  uint32_t _events;
  int _container = -1, _group = -1, _device = -1;
  volatile uint8_t *_mmio = nullptr;
  size_t _mmio_len = 0;
  uint64_t _cfg_off = 0;
  uint16_t _did = 0;
  uint8_t *_slab = nullptr;
  size_t _slab_len = 0, _slab_used = 0;
  bool _running = false, _refused = false;

  /* One slot per frame in flight: TXD + pointer block + the frame. The chip
   * gives a slot back with a TX-free event that carries its index. */
  static constexpr uint32_t kSlotSize = 4096, kSlotHead = 64;
  uint8_t *_slot = nullptr;
  uint32_t _slot_iova = 0;
  size_t _slots = 0;
  std::vector<uint16_t> _free;
  std::vector<bool> _busy;
};

} /* namespace mt7921 */
