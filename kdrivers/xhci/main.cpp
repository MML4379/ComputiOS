#include <kdrv_sdk.hpp>

namespace xhci {
    constexpr uint32_t TRB_NORMAL = 1;
    constexpr uint32_t TRB_SETUP = 2;
    constexpr uint32_t TRB_DATA = 3;
    constexpr uint32_t TRB_STATUS = 4;
    constexpr uint32_t TRB_LINK = 6;
    constexpr uint32_t TRB_ENABLE_SLOT = 9;
    constexpr uint32_t TRB_DISABLE_SLOT = 10;
    constexpr uint32_t TRB_ADDRESS_DEVICE = 11;
    constexpr uint32_t TRB_CONFIGURE_EP = 12;
    constexpr uint32_t TRB_EVALUATE_CTX = 13;
    constexpr uint32_t TRB_RESET_EP = 14;
    constexpr uint32_t TRB_SET_TR_DEQ = 16;

    constexpr uint32_t EVT_TRANSFER = 32;
    constexpr uint32_t EVT_CMD_COMPLETION = 33;
    constexpr uint32_t EVT_PORT_STATUS = 34;

    constexpr uint32_t CC_SUCCESS = 1;
    constexpr uint32_t CC_STALL_ERROR = 6;
    constexpr uint32_t CC_SHORT_PACKET = 13;

    constexpr uint32_t PORTSC_CCS = 1u << 0;
    constexpr uint32_t PORTSC_PED = 1u << 1;
    constexpr uint32_t PORTSC_PR = 1u << 4;
    constexpr uint32_t PORTSC_PP = 1u << 9;
    constexpr uint32_t PORTSC_CSC = 1u << 17;
    constexpr uint32_t PORTSC_PRC = 1u << 21;
    constexpr uint32_t PORTSC_CHANGE_BITS = 0x00FE0000u;
    constexpr uint32_t PORTSC_RWS_MASK = (1u << 9) | (3u << 14) | (7u << 25);

    constexpr uint32_t RING_TRBS = 256;
    constexpr uint32_t MSC_MAX_PAGES = 16;
    constexpr uint32_t MAX_HID_DEVS = 8;
    constexpr uint32_t MAX_MSC_DEVS = 8;
    constexpr uint32_t MAX_HUB_DEVS = 8;
    constexpr uint32_t MAX_SLOTS = 64;
    constexpr uint32_t MAX_PORTS = 64;
    constexpr uint32_t MAX_CONTROLLERS = 8;

    struct Trb {
        uint64_t param;
        uint32_t status;
        uint32_t control;
    } __attribute__((packed));

    struct ErstEntry {
        uint64_t seg_base;
        uint32_t seg_size;
        uint32_t rsv;
    } __attribute__((packed));

    struct UsbDevDesc {
        uint8_t bLength;
        uint8_t bDescriptorType;
        uint16_t bcdUSB;
        uint8_t bDeviceClass;
        uint8_t bDeviceSubClass;
        uint8_t bDeviceProtocol;
        uint8_t bMaxPacketSize0;
        uint16_t idVendor;
        uint16_t idProduct;
        uint16_t bcdDevice;
        uint8_t iManufacturer;
        uint8_t iProduct;
        uint8_t iSerialNumber;
        uint8_t bNumConfigurations;
    } __attribute__((packed));

    struct UsbCfgDesc {
        uint8_t bLength;
        uint8_t bDescriptorType;
        uint16_t wTotalLength;
        uint8_t bNumInterfaces;
        uint8_t bConfigurationValue;
        uint8_t iConfiguration;
        uint8_t bmAttributes;
        uint8_t bMaxPower;
    } __attribute__((packed));

    struct UsbIfaceDesc {
        uint8_t bLength;
        uint8_t bDescriptorType;
        uint8_t bInterfaceNumber;
        uint8_t bAlternateSetting;
        uint8_t bNumEndpoints;
        uint8_t bInterfaceClass;
        uint8_t bInterfaceSubClass;
        uint8_t bInterfaceProtocol;
        uint8_t iInterface;
    } __attribute__((packed));

    struct UsbEpDesc {
        uint8_t bLength;
        uint8_t bDescriptorType;
        uint8_t bEndpointAddress;
        uint8_t bmAttributes;
        uint16_t wMaxPacketSize;
        uint8_t bInterval;
    } __attribute__((packed));

    struct BotCbw {
        uint32_t sig;
        uint32_t tag;
        uint32_t data_len;
        uint8_t flags;
        uint8_t lun;
        uint8_t cb_len;
        uint8_t cb[16];
    } __attribute__((packed));

    struct BotCsw {
        uint32_t sig;
        uint32_t tag;
        uint32_t residue;
        uint8_t status;
    } __attribute__((packed));

    struct Ring {
        uint64_t phys;
        Trb* trbs;
        uint32_t enq;
        uint8_t cycle;
    };

    struct XhciController;

    struct SlotRecord {
        bool active;
        uint8_t slot_id;
        uint8_t root_port_id;
        uint8_t parent_hub_slot;
        uint8_t parent_port;
        uint64_t dev_ctx_phys;
        Ring ep0;
    };

    struct HidDevice {
        bool active;
        bool is_keyboard;
        uint8_t slot_id;
        uint8_t dci;
        uint16_t mps;
        Ring ring;
        uint64_t buf_phys;
        uint8_t prev_mod;
        uint8_t prev_keys[6];
    };

    struct MscDevice {
        bool active;
        XhciController* hc;
        uint8_t slot_id;
        uint8_t in_dci;
        uint8_t out_dci;
        uint8_t in_ep_addr;
        uint8_t out_ep_addr;
        uint16_t in_mps;
        uint16_t out_mps;
        int32_t blk_disk_id;
        Ring* ep0_ring;
        Ring in_ring;
        Ring out_ring;
        uint64_t cbw_phys;
        uint64_t csw_phys;
        uint64_t data_pages[MSC_MAX_PAGES];
        uint32_t tag;
        uint32_t block_size;
        uint64_t block_count;
    };

    struct HubDevice {
        bool active;
        uint8_t slot_id;
        uint8_t root_port_id;
        uint32_t route_string;
        uint8_t depth;
        uint8_t speed;
        uint8_t tt_slot_id;
        uint8_t tt_port_num;
        uint8_t num_ports;
        uint8_t int_dci;
        uint16_t int_mps;
        bool int_armed;
        bool status_dirty;
        Ring int_ring;
        uint64_t int_buf_phys;
        bool port_connected[16];
    };

    struct XhciController {
        kdrv_sdk::Spinlock lock;
        uint64_t mmio_base;
        uint64_t op_base;
        uint64_t rt_base;
        uint64_t db_base;
        uint32_t max_slots;
        uint32_t max_ports;
        uint32_t ctx_size;

        uint64_t dcbaa_phys;
        Ring cmd_ring;

        uint64_t evt_phys;
        Trb* evt_trbs;
        uint64_t erst_phys;
        uint32_t evt_deq;
        uint8_t evt_cycle;

        bool cmd_done;
        Trb cmd_evt;

        bool xfer_wait_active;
        uint8_t xfer_wait_slot;
        uint8_t xfer_wait_dci;
        bool xfer_done;
        Trb xfer_evt;

        bool msi_enabled;
        uint32_t msi_count;
        bool hotplug_pending;

        bool root_port_connected[MAX_PORTS];
        SlotRecord slots[MAX_SLOTS + 1];
        HidDevice hids[MAX_HID_DEVS];
        MscDevice mscs[MAX_MSC_DEVS];
        HubDevice hubs[MAX_HUB_DEVS];
    };

    static XhciController* g_controllers[MAX_CONTROLLERS] = {};
    static uint32_t g_controller_count = 0;
    static uint32_t g_usb_disk_seq = 0;

    static inline uint32_t rd32(uint64_t addr) {
        return *reinterpret_cast<volatile uint32_t*>(addr);
    }

    static inline void wr32(uint64_t addr, uint32_t v) {
        *reinterpret_cast<volatile uint32_t*>(addr) = v;
    }

    static inline void wr64(uint64_t addr, uint64_t v) {
        wr32(addr, (uint32_t)(v & 0xFFFFFFFFu));
        wr32(addr + 4, (uint32_t)(v >> 32));
    }

    static void delay_ms(uint32_t ms) {
        for (uint32_t m = 0; m < ms; m++) {
            uint8_t p61 = kdrv_sdk::inb(0x61);
            kdrv_sdk::outb(0x61, (uint8_t)((p61 & 0xFDu) | 0x01u));
            kdrv_sdk::outb(0x43, 0xB0);
            uint16_t reload = 1193;
            kdrv_sdk::outb(0x42, (uint8_t)(reload & 0xFFu));
            kdrv_sdk::outb(0x42, (uint8_t)(reload >> 8));
            for (uint32_t guard = 0; guard < 200000; guard++) {
                if (kdrv_sdk::inb(0x61) & 0x20u) break;
                asm volatile("pause");
            }
        }
    }

    static bool init_ring(Ring* r) {
        uint64_t p = g_kapi->pmm_alloc_frame();
        if (!p) return false;
        memset((void*)p, 0, 4096);
        r->phys = p;
        r->trbs = reinterpret_cast<Trb*>(p);
        r->enq = 0;
        r->cycle = 1;
        return true;
    }

    static void ring_push(Ring* r, uint64_t param, uint32_t status, uint32_t control, bool chain_link = false) {
        if (r->enq >= RING_TRBS - 1) {
            Trb& link = r->trbs[RING_TRBS - 1];
            link.param = r->phys;
            link.status = 0;
            link.control = (TRB_LINK << 10) | (1u << 1) | (chain_link ? (1u << 4) : 0u) | r->cycle;
            asm volatile("" ::: "memory");
            r->enq = 0;
            r->cycle ^= 1u;
        }
        Trb& t = r->trbs[r->enq++];
        t.param = param;
        t.status = status;
        asm volatile("" ::: "memory");
        t.control = (control & ~1u) | r->cycle;
    }

    static void ring_doorbell(XhciController* hc, uint8_t slot, uint32_t target) {
        asm volatile("mfence" ::: "memory");
        wr32(hc->db_base + (uint64_t)slot * 4ULL, target);
    }

    static uint8_t encode_interrupt_interval(uint8_t speed, uint8_t bInterval) {
        if (speed >= 3) {
            if (bInterval < 1) return 3;
            uint8_t v = (uint8_t)(bInterval - 1);
            return (v > 15) ? 15 : v;
        }
        if (bInterval < 1) bInterval = 10;
        uint32_t microframes = (uint32_t)bInterval * 8u;
        uint8_t exp = 3;
        while (exp < 10 && (1u << (exp + 1)) <= microframes) {
            exp++;
        }
        return exp;
    }

    static uint16_t default_ep0_mps(uint8_t speed) {
        if (speed >= 4) return 512;
        if (speed == 3) return 64;
        return 8;
    }

    static uint16_t hid_usage_to_ps2(uint8_t u) {
        if (u >= 0x04 && u <= 0x1D) {
            static constexpr uint8_t alpha[26] = {
                0x1E, 0x30, 0x2E, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24,
                0x25, 0x26, 0x32, 0x31, 0x18, 0x19, 0x10, 0x13, 0x1F, 0x14,
                0x16, 0x2F, 0x11, 0x2D, 0x15, 0x2C
            };
            return alpha[u - 0x04];
        }
        if (u >= 0x1E && u <= 0x27) {
            return (uint16_t)(0x02 + (u - 0x1E));
        }
        if (u >= 0x3A && u <= 0x43) {
            return (uint16_t)(0x3B + (u - 0x3A));
        }
        switch (u) {
            case 0x28: return 0x1C;
            case 0x29: return 0x01;
            case 0x2A: return 0x0E;
            case 0x2B: return 0x0F;
            case 0x2C: return 0x39;
            case 0x2D: return 0x0C;
            case 0x2E: return 0x0D;
            case 0x2F: return 0x1A;
            case 0x30: return 0x1B;
            case 0x31: return 0x2B;
            case 0x33: return 0x27;
            case 0x34: return 0x28;
            case 0x35: return 0x29;
            case 0x36: return 0x33;
            case 0x37: return 0x34;
            case 0x38: return 0x35;
            case 0x39: return 0x3A;
            case 0x44: return 0x57;
            case 0x45: return 0x58;
            case 0x49: return 0x152;
            case 0x4A: return 0x147;
            case 0x4B: return 0x149;
            case 0x4C: return 0x153;
            case 0x4D: return 0x14F;
            case 0x4E: return 0x151;
            case 0x4F: return 0x14D;
            case 0x50: return 0x14B;
            case 0x51: return 0x150;
            case 0x52: return 0x148;
            case 0x53: return 0x45;
            case 0x54: return 0x135;
            case 0x55: return 0x37;
            case 0x56: return 0x4A;
            case 0x57: return 0x4E;
            case 0x58: return 0x11C;
            case 0x59: return 0x4F;
            case 0x5A: return 0x50;
            case 0x5B: return 0x51;
            case 0x5C: return 0x4B;
            case 0x5D: return 0x4C;
            case 0x5E: return 0x4D;
            case 0x5F: return 0x47;
            case 0x60: return 0x48;
            case 0x61: return 0x49;
            case 0x62: return 0x52;
            case 0x63: return 0x53;
            default: return 0;
        }
    }

    static constexpr uint16_t HID_MOD_CODES[8] = {
        0x1D, 0x2A, 0x38, 0x15B, 0x11D, 0x36, 0x138, 0x15C
    };

    static void emit_ps2_key(uint16_t code, bool pressed) {
        if (!code) return;
        uint8_t sc = (uint8_t)((code & 0x7Fu) | (pressed ? 0u : 0x80u));
        if (code & 0x100u) g_kapi->input_inject_kb_ext_scancode(sc);
        else g_kapi->input_inject_kb_scancode(sc);
    }

    static void release_hid_keys(HidDevice* dev) {
        if (!dev->is_keyboard) return;
        for (int b = 0; b < 8; b++) {
            if (dev->prev_mod & (1u << b)) {
                emit_ps2_key(HID_MOD_CODES[b], false);
            }
        }
        for (int i = 0; i < 6; i++) {
            if (dev->prev_keys[i] >= 4) {
                emit_ps2_key(hid_usage_to_ps2(dev->prev_keys[i]), false);
            }
        }
        dev->prev_mod = 0;
        memset(dev->prev_keys, 0, sizeof(dev->prev_keys));
    }

    static void handle_hid_report(HidDevice* dev) {
        const auto* rpt = reinterpret_cast<const uint8_t*>(dev->buf_phys);
        if (dev->is_keyboard) {
            uint8_t mod = rpt[0];
            uint8_t diff = mod ^ dev->prev_mod;
            for (int b = 0; b < 8; b++) {
                if (diff & (1u << b)) {
                    emit_ps2_key(HID_MOD_CODES[b], (mod & (1u << b)) != 0);
                }
            }
            dev->prev_mod = mod;

            const uint8_t* keys = rpt + 2;
            bool rollover = (keys[0] == 1 && keys[1] == 1);
            if (!rollover) {
                for (int i = 0; i < 6; i++) {
                    uint8_t old_k = dev->prev_keys[i];
                    if (old_k < 4) continue;
                    bool still = false;
                    for (int j = 0; j < 6; j++) {
                        if (keys[j] == old_k) { still = true; break; }
                    }
                    if (!still) emit_ps2_key(hid_usage_to_ps2(old_k), false);
                }
                for (int i = 0; i < 6; i++) {
                    uint8_t new_k = keys[i];
                    if (new_k < 4) continue;
                    bool had = false;
                    for (int j = 0; j < 6; j++) {
                        if (dev->prev_keys[j] == new_k) { had = true; break; }
                    }
                    if (!had) emit_ps2_key(hid_usage_to_ps2(new_k), true);
                }
                memcpy(dev->prev_keys, keys, 6);
            }
        } else {
            uint8_t btns = rpt[0] & 0x07u;
            int dx = (int)(int8_t)rpt[1];
            int dy = -(int)(int8_t)rpt[2];
            if (dy > 127) dy = 127;
            if (dy < -127) dy = -127;

            uint8_t b0 = (uint8_t)(0x08u | btns | (dx < 0 ? 0x10u : 0u) | (dy < 0 ? 0x20u : 0u));
            uint8_t b1 = (uint8_t)(int8_t)dx;
            uint8_t b2 = (uint8_t)(int8_t)dy;
            g_kapi->input_inject_mouse_packet(b0, b1, b2);
        }
    }

    static void arm_hid_endpoint(XhciController* hc, HidDevice* dev) {
        uint32_t len = dev->is_keyboard ? 8u : 4u;
        if (len > dev->mps) len = dev->mps;
        ring_push(&dev->ring, dev->buf_phys, len, (TRB_NORMAL << 10) | (1u << 5) | (1u << 2));
        ring_doorbell(hc, dev->slot_id, dev->dci);
    }

    static void arm_hub_endpoint(XhciController* hc, HubDevice* hub) {
        if (!hub->active || hub->int_dci == 0 || !hub->int_buf_phys || hub->int_armed) return;
        uint32_t len = hub->int_mps;
        if (len == 0) len = 1;
        if (len > 4) len = 4;
        ring_push(&hub->int_ring, hub->int_buf_phys, len, (TRB_NORMAL << 10) | (1u << 5) | (1u << 2));
        ring_doorbell(hc, hub->slot_id, hub->int_dci);
        hub->int_armed = true;
    }

    static bool poll_events_locked(XhciController* hc) {
        bool any = false;
        for (uint32_t budget = 0; budget < 64; budget++) {
            Trb e = hc->evt_trbs[hc->evt_deq];
            if ((e.control & 1u) != hc->evt_cycle) break;
            any = true;

            hc->evt_deq++;
            if (hc->evt_deq >= RING_TRBS) {
                hc->evt_deq = 0;
                hc->evt_cycle ^= 1u;
            }

            uint32_t type = (e.control >> 10) & 0x3Fu;
            if (type == EVT_CMD_COMPLETION) {
                hc->cmd_evt = e;
                hc->cmd_done = true;
            } else if (type == EVT_PORT_STATUS) {
                __atomic_store_n(&hc->hotplug_pending, true, __ATOMIC_RELEASE);
            } else if (type == EVT_TRANSFER) {
                uint8_t slot = (uint8_t)((e.control >> 24) & 0xFFu);
                uint8_t dci = (uint8_t)((e.control >> 16) & 0x1Fu);
                uint32_t cc = (e.status >> 24) & 0xFFu;

                bool handled = false;
                for (uint32_t i = 0; i < MAX_HID_DEVS; i++) {
                    HidDevice& h = hc->hids[i];
                    if (h.active && h.slot_id == slot && h.dci == dci) {
                        if (cc == CC_SUCCESS || cc == CC_SHORT_PACKET) {
                            handle_hid_report(&h);
                            arm_hid_endpoint(hc, &h);
                        } else {
                            __atomic_store_n(&hc->hotplug_pending, true, __ATOMIC_RELEASE);
                        }
                        handled = true;
                        break;
                    }
                }

                if (!handled) {
                    for (uint32_t i = 0; i < MAX_HUB_DEVS; i++) {
                        HubDevice& hub = hc->hubs[i];
                        if (hub.active && hub.slot_id == slot && hub.int_dci == dci) {
                            hub.int_armed = false;
                            if (cc == CC_SUCCESS || cc == CC_SHORT_PACKET) {
                                hub.status_dirty = true;
                            }
                            __atomic_store_n(&hc->hotplug_pending, true, __ATOMIC_RELEASE);
                            handled = true;
                            break;
                        }
                    }
                }

                if (!handled && hc->xfer_wait_active &&
                    slot == hc->xfer_wait_slot && dci == hc->xfer_wait_dci) {
                    hc->xfer_evt = e;
                    hc->xfer_done = true;
                }
            }
        }

        if (any) {
            uint64_t erdp = hc->evt_phys + (uint64_t)hc->evt_deq * sizeof(Trb);
            wr64(hc->rt_base + 0x20 + 0x18, erdp | (1ULL << 3));
        }
        return any;
    }

    static void xhci_irq_handler(void* ctx) {
        auto* hc = reinterpret_cast<XhciController*>(ctx);
        if (!hc) return;
        if (!hc->lock.try_lock()) return;

        uint32_t sts = rd32(hc->op_base + 0x04);
        if (sts & (1u << 3)) wr32(hc->op_base + 0x04, 1u << 3);
        uint32_t iman = rd32(hc->rt_base + 0x20 + 0x00);
        if (iman & 1u) wr32(hc->rt_base + 0x20 + 0x00, iman | 1u);

        hc->msi_count++;
        poll_events_locked(hc);
        hc->lock.unlock();
    }

    static void xhci_poll_hook(void* ctx) {
        auto* hc = reinterpret_cast<XhciController*>(ctx);
        if (!hc) return;
        if (hc->msi_enabled && hc->msi_count > 0) return;
        if (!hc->lock.try_lock()) return;
        poll_events_locked(hc);
        hc->lock.unlock();
    }

    static bool send_command_locked(XhciController* hc, uint64_t param, uint32_t status, uint32_t control, Trb* out_evt) {
        hc->cmd_done = false;
        ring_push(&hc->cmd_ring, param, status, control);
        ring_doorbell(hc, 0, 0);

        for (uint32_t fast = 0; fast < 250000; fast++) {
            poll_events_locked(hc);
            if (hc->cmd_done) {
                if (out_evt) *out_evt = hc->cmd_evt;
                return ((hc->cmd_evt.status >> 24) & 0xFFu) == CC_SUCCESS;
            }
            asm volatile("pause");
        }

        for (uint32_t ms = 0; ms < 1000; ms++) {
            delay_ms(1);
            poll_events_locked(hc);
            if (hc->cmd_done) {
                if (out_evt) *out_evt = hc->cmd_evt;
                return ((hc->cmd_evt.status >> 24) & 0xFFu) == CC_SUCCESS;
            }
        }
        return false;
    }

    static bool wait_xfer_locked(XhciController* hc, uint32_t* out_cc = nullptr) {
        for (uint32_t fast = 0; fast < 400000; fast++) {
            poll_events_locked(hc);
            if (hc->xfer_done) {
                hc->xfer_wait_active = false;
                uint32_t cc = (hc->xfer_evt.status >> 24) & 0xFFu;
                if (out_cc) *out_cc = cc;
                return (cc == CC_SUCCESS || cc == CC_SHORT_PACKET);
            }
            asm volatile("pause");
        }

        for (uint32_t ms = 0; ms < 2000; ms++) {
            delay_ms(1);
            poll_events_locked(hc);
            if (hc->xfer_done) {
                hc->xfer_wait_active = false;
                uint32_t cc = (hc->xfer_evt.status >> 24) & 0xFFu;
                if (out_cc) *out_cc = cc;
                return (cc == CC_SUCCESS || cc == CC_SHORT_PACKET);
            }
        }
        hc->xfer_wait_active = false;
        if (out_cc) *out_cc = 0;
        return false;
    }

    static bool control_transfer_locked(XhciController* hc, uint8_t slot, Ring* ep0,
                                        uint8_t bmReq, uint8_t bReq, uint16_t wVal, uint16_t wIdx,
                                        uint16_t wLen, uint64_t data_phys, uint32_t* out_cc = nullptr) {
        uint64_t setup = (uint64_t)bmReq |
                         ((uint64_t)bReq << 8) |
                         ((uint64_t)wVal << 16) |
                         ((uint64_t)wIdx << 32) |
                         ((uint64_t)wLen << 48);

        bool dir_in = (bmReq & 0x80u) != 0;
        uint32_t trt = (wLen == 0) ? 0u : (dir_in ? 3u : 2u);

        hc->xfer_done = false;
        hc->xfer_wait_slot = slot;
        hc->xfer_wait_dci = 1;
        hc->xfer_wait_active = true;

        ring_push(ep0, setup, 8u, (TRB_SETUP << 10) | (1u << 6) | (trt << 16));
        if (wLen > 0) {
            ring_push(ep0, data_phys, wLen, (TRB_DATA << 10) | (dir_in ? (1u << 16) : 0u));
        }
        bool status_in = (wLen == 0) || !dir_in;
        ring_push(ep0, 0, 0, (TRB_STATUS << 10) | (1u << 5) | (status_in ? (1u << 16) : 0u));
        ring_doorbell(hc, slot, 1);

        return wait_xfer_locked(hc, out_cc);
    }

    static bool bulk_xfer_locked(XhciController* hc, uint8_t slot, uint8_t dci, Ring* ring,
                                 uint64_t buf_phys, uint32_t len, bool is_in, uint32_t* out_cc = nullptr) {
        hc->xfer_done = false;
        hc->xfer_wait_slot = slot;
        hc->xfer_wait_dci = dci;
        hc->xfer_wait_active = true;

        ring_push(ring, buf_phys, len, (TRB_NORMAL << 10) | (1u << 5) | (is_in ? (1u << 2) : 0u));
        ring_doorbell(hc, slot, dci);
        return wait_xfer_locked(hc, out_cc);
    }

    static bool bulk_xfer_pages_locked(XhciController* hc, uint8_t slot, uint8_t dci, Ring* ring,
                                       const uint64_t* pages, uint32_t len, uint16_t mps, bool is_in, uint32_t* out_cc = nullptr) {
        if (len == 0 || len > MSC_MAX_PAGES * 4096u) return false;
        if (mps == 0) mps = 512;

        hc->xfer_done = false;
        hc->xfer_wait_slot = slot;
        hc->xfer_wait_dci = dci;
        hc->xfer_wait_active = true;

        uint32_t remaining = len;
        uint32_t page_idx = 0;
        while (remaining > 0) {
            uint32_t chunk = (remaining > 4096u) ? 4096u : remaining;
            remaining -= chunk;
            bool is_last = (remaining == 0);

            uint32_t td_size = 0;
            if (!is_last) {
                uint32_t rem_pkts = (remaining + mps - 1u) / mps;
                td_size = (rem_pkts > 31u) ? 31u : rem_pkts;
            }

            uint32_t status = chunk | (td_size << 17);
            uint32_t ctrl = (TRB_NORMAL << 10) | (is_last ? (1u << 5) : (1u << 4));
            if (is_in && is_last) ctrl |= (1u << 2);

            ring_push(ring, pages[page_idx], status, ctrl, page_idx > 0);
            page_idx++;
        }

        ring_doorbell(hc, slot, dci);
        return wait_xfer_locked(hc, out_cc);
    }

    static void clear_ep_halt_locked(MscDevice* dev, uint8_t dci, uint8_t ep_addr, Ring* ring) {
        uint32_t reset_ctrl = (TRB_RESET_EP << 10) | ((uint32_t)dci << 16) | ((uint32_t)dev->slot_id << 24);
        send_command_locked(dev->hc, 0, 0, reset_ctrl, nullptr);
        control_transfer_locked(dev->hc, dev->slot_id, dev->ep0_ring, 0x02, 1, 0, ep_addr, 0, 0);
        uint64_t deq = (ring->phys + (uint64_t)ring->enq * sizeof(Trb)) | ring->cycle;
        uint32_t deq_ctrl = (TRB_SET_TR_DEQ << 10) | ((uint32_t)dci << 16) | ((uint32_t)dev->slot_id << 24);
        send_command_locked(dev->hc, deq, 0, deq_ctrl, nullptr);
    }

    static bool msc_scsi_cmd_locked(MscDevice* dev, const uint8_t* cdb, uint8_t cdb_len,
                                    void* data_buf, uint32_t data_len, bool dir_in) {
        if (data_len > MSC_MAX_PAGES * 4096u) return false;
        auto* cbw = reinterpret_cast<BotCbw*>(dev->cbw_phys);
        memset(cbw, 0, sizeof(BotCbw));
        cbw->sig = 0x43425355u;
        cbw->tag = ++dev->tag;
        cbw->data_len = data_len;
        cbw->flags = dir_in ? 0x80u : 0x00u;
        cbw->lun = 0;
        cbw->cb_len = cdb_len;
        memcpy(cbw->cb, cdb, cdb_len);

        if (data_len > 0 && !dir_in) {
            const auto* src = reinterpret_cast<const uint8_t*>(data_buf);
            uint32_t rem = data_len;
            for (uint32_t p = 0; rem > 0; p++) {
                uint32_t chunk = (rem > 4096u) ? 4096u : rem;
                memcpy((void*)dev->data_pages[p], src, chunk);
                src += chunk;
                rem -= chunk;
            }
        }

        uint32_t cc = 0;
        if (!bulk_xfer_locked(dev->hc, dev->slot_id, dev->out_dci, &dev->out_ring, dev->cbw_phys, 31, false, &cc)) {
            if (cc == CC_STALL_ERROR) {
                clear_ep_halt_locked(dev, dev->out_dci, dev->out_ep_addr, &dev->out_ring);
            }
            return false;
        }

        bool data_stalled = false;
        if (data_len > 0) {
            uint8_t dci = dir_in ? dev->in_dci : dev->out_dci;
            uint8_t ep_addr = dir_in ? dev->in_ep_addr : dev->out_ep_addr;
            uint16_t mps = dir_in ? dev->in_mps : dev->out_mps;
            Ring* r = dir_in ? &dev->in_ring : &dev->out_ring;
            if (!bulk_xfer_pages_locked(dev->hc, dev->slot_id, dci, r, dev->data_pages, data_len, mps, dir_in, &cc)) {
                if (cc == CC_STALL_ERROR) {
                    clear_ep_halt_locked(dev, dci, ep_addr, r);
                    data_stalled = true;
                } else {
                    return false;
                }
            }
        }

        auto* csw = reinterpret_cast<BotCsw*>(dev->csw_phys);
        memset(csw, 0, sizeof(BotCsw));
        if (!bulk_xfer_locked(dev->hc, dev->slot_id, dev->in_dci, &dev->in_ring, dev->csw_phys, 13, true, &cc)) {
            if (cc == CC_STALL_ERROR) {
                clear_ep_halt_locked(dev, dev->in_dci, dev->in_ep_addr, &dev->in_ring);
                if (!bulk_xfer_locked(dev->hc, dev->slot_id, dev->in_dci, &dev->in_ring, dev->csw_phys, 13, true, &cc)) {
                    return false;
                }
            } else {
                return false;
            }
        }

        if (data_stalled || csw->sig != 0x53425355u || csw->tag != dev->tag || csw->status != 0) {
            return false;
        }

        if (data_len > 0 && dir_in) {
            auto* dst = reinterpret_cast<uint8_t*>(data_buf);
            uint32_t rem = data_len;
            for (uint32_t p = 0; rem > 0; p++) {
                uint32_t chunk = (rem > 4096u) ? 4096u : rem;
                memcpy(dst, (void*)dev->data_pages[p], chunk);
                dst += chunk;
                rem -= chunk;
            }
        }
        return true;
    }

    static bool msc_io(MscDevice* dev, uint64_t lba, uint32_t count, void* buf, bool write) {
        if (!dev || !dev->hc || !buf || count == 0) return false;

        auto* ptr = reinterpret_cast<uint8_t*>(buf);
        const uint32_t max_chunk = (MSC_MAX_PAGES * 4096u) / 512u;

        while (count > 0) {
            uint32_t chunk = (count > max_chunk) ? max_chunk : count;
            uint8_t cdb[10] = {};
            cdb[0] = write ? 0x2Au : 0x28u;
            cdb[2] = (uint8_t)((lba >> 24) & 0xFFu);
            cdb[3] = (uint8_t)((lba >> 16) & 0xFFu);
            cdb[4] = (uint8_t)((lba >> 8) & 0xFFu);
            cdb[5] = (uint8_t)(lba & 0xFFu);
            cdb[7] = (uint8_t)((chunk >> 8) & 0xFFu);
            cdb[8] = (uint8_t)(chunk & 0xFFu);

            bool ok = false;
            {
                kdrv_sdk::ScopedIrqLock guard(dev->hc->lock);
                if (!dev->active || dev->block_size != 512) return false;
                ok = msc_scsi_cmd_locked(dev, cdb, 10, ptr, chunk * 512u, !write);
            }
            if (!ok) return false;

            lba += chunk;
            ptr += chunk * 512u;
            count -= chunk;
        }
        return true;
    }

    static bool msc_blk_read(void* ctx, uint64_t lba, uint32_t count, void* buf) {
        return msc_io(reinterpret_cast<MscDevice*>(ctx), lba, count, buf, false);
    }

    static bool msc_blk_write(void* ctx, uint64_t lba, uint32_t count, const void* buf) {
        return msc_io(reinterpret_cast<MscDevice*>(ctx), lba, count, const_cast<void*>(buf), true);
    }

    static void teardown_slot_locked(XhciController* hc, uint8_t slot_id) {
        if (slot_id == 0 || slot_id > hc->max_slots) return;
        SlotRecord& sr = hc->slots[slot_id];
        if (!sr.active) return;
        sr.active = false;

        for (uint32_t s = 1; s <= hc->max_slots; s++) {
            if (hc->slots[s].active && hc->slots[s].parent_hub_slot == slot_id) {
                teardown_slot_locked(hc, (uint8_t)s);
            }
        }

        for (uint32_t i = 0; i < MAX_HID_DEVS; i++) {
            HidDevice& h = hc->hids[i];
            if (h.active && h.slot_id == slot_id) {
                release_hid_keys(&h);
                h.active = false;
                if (h.ring.phys) g_kapi->pmm_free_frame(h.ring.phys);
                if (h.buf_phys) g_kapi->pmm_free_frame(h.buf_phys);
                memset(&h, 0, sizeof(h));
                g_kapi->kprintf("xHCI: USB HID removed (slot=%u)\n", slot_id);
            }
        }

        for (uint32_t i = 0; i < MAX_MSC_DEVS; i++) {
            MscDevice& m = hc->mscs[i];
            if (m.active && m.slot_id == slot_id) {
                m.active = false;
                if (m.blk_disk_id >= 0) {
                    g_kapi->blk_unregister_disk((uint32_t)m.blk_disk_id);
                }
                if (m.in_ring.phys) g_kapi->pmm_free_frame(m.in_ring.phys);
                if (m.out_ring.phys) g_kapi->pmm_free_frame(m.out_ring.phys);
                if (m.cbw_phys) g_kapi->pmm_free_frame(m.cbw_phys);
                if (m.csw_phys) g_kapi->pmm_free_frame(m.csw_phys);
                for (uint32_t p = 0; p < MSC_MAX_PAGES; p++) {
                    if (m.data_pages[p]) g_kapi->pmm_free_frame(m.data_pages[p]);
                }
                memset(&m, 0, sizeof(m));
                g_kapi->kprintf("xHCI: USB Mass Storage removed (slot=%u)\n", slot_id);
            }
        }

        for (uint32_t i = 0; i < MAX_HUB_DEVS; i++) {
            HubDevice& hub = hc->hubs[i];
            if (hub.active && hub.slot_id == slot_id) {
                hub.active = false;
                if (hub.int_ring.phys) g_kapi->pmm_free_frame(hub.int_ring.phys);
                if (hub.int_buf_phys) g_kapi->pmm_free_frame(hub.int_buf_phys);
                memset(&hub, 0, sizeof(hub));
                g_kapi->kprintf("xHCI: USB Hub removed (slot=%u)\n", slot_id);
            }
        }

        send_command_locked(hc, 0, 0, (TRB_DISABLE_SLOT << 10) | ((uint32_t)slot_id << 24), nullptr);
        reinterpret_cast<uint64_t*>(hc->dcbaa_phys)[slot_id] = 0;
        if (sr.dev_ctx_phys) g_kapi->pmm_free_frame(sr.dev_ctx_phys);
        if (sr.ep0.phys) g_kapi->pmm_free_frame(sr.ep0.phys);
        memset(&sr, 0, sizeof(sr));
    }

    static void teardown_port_children_locked(XhciController* hc, uint8_t parent_hub_slot, uint8_t port) {
        for (uint32_t s = 1; s <= hc->max_slots; s++) {
            SlotRecord& sr = hc->slots[s];
            if (!sr.active) continue;
            if (parent_hub_slot == 0) {
                if (sr.parent_hub_slot == 0 && sr.root_port_id == port) {
                    teardown_slot_locked(hc, (uint8_t)s);
                }
            } else {
                if (sr.parent_hub_slot == parent_hub_slot && sr.parent_port == port) {
                    teardown_slot_locked(hc, (uint8_t)s);
                }
            }
        }
    }

    static bool init_msc_device_locked(XhciController* hc, uint8_t slot_id, Ring* ep0,
                                       uint8_t in_ep, uint16_t in_mps, uint8_t out_ep, uint16_t out_mps,
                                       uint64_t in_ctx_phys, uint64_t dev_ctx_phys) {
        int free_idx = -1;
        for (uint32_t i = 0; i < MAX_MSC_DEVS; i++) {
            if (!hc->mscs[i].active) { free_idx = (int)i; break; }
        }
        if (free_idx < 0) return false;

        MscDevice& dev = hc->mscs[free_idx];
        memset(&dev, 0, sizeof(dev));
        dev.blk_disk_id = -1;

        auto cleanup_fail = [&]() {
            if (dev.in_ring.phys) g_kapi->pmm_free_frame(dev.in_ring.phys);
            if (dev.out_ring.phys) g_kapi->pmm_free_frame(dev.out_ring.phys);
            if (dev.cbw_phys) g_kapi->pmm_free_frame(dev.cbw_phys);
            if (dev.csw_phys) g_kapi->pmm_free_frame(dev.csw_phys);
            for (uint32_t p = 0; p < MSC_MAX_PAGES; p++) {
                if (dev.data_pages[p]) g_kapi->pmm_free_frame(dev.data_pages[p]);
            }
            memset(&dev, 0, sizeof(dev));
        };

        if (!init_ring(&dev.in_ring) || !init_ring(&dev.out_ring)) {
            cleanup_fail();
            return false;
        }
        dev.cbw_phys = g_kapi->pmm_alloc_frame();
        dev.csw_phys = g_kapi->pmm_alloc_frame();
        if (!dev.cbw_phys || !dev.csw_phys) {
            cleanup_fail();
            return false;
        }
        for (uint32_t i = 0; i < MSC_MAX_PAGES; i++) {
            dev.data_pages[i] = g_kapi->pmm_alloc_frame();
            if (!dev.data_pages[i]) {
                cleanup_fail();
                return false;
            }
        }
        dev.in_mps = in_mps;
        dev.out_mps = out_mps;

        uint8_t in_dci = (uint8_t)(in_ep * 2u + 1u);
        uint8_t out_dci = (uint8_t)(out_ep * 2u);
        uint8_t max_dci = (in_dci > out_dci) ? in_dci : out_dci;

        memset((void*)in_ctx_phys, 0, 4096);
        auto* icc = reinterpret_cast<uint32_t*>(in_ctx_phys);
        icc[1] = (1u << 0) | (1u << in_dci) | (1u << out_dci);

        auto* out_slot = reinterpret_cast<uint32_t*>(dev_ctx_phys);
        auto* in_slot = reinterpret_cast<uint32_t*>(in_ctx_phys + hc->ctx_size);
        memcpy(in_slot, out_slot, hc->ctx_size);
        uint32_t cur_entries = (in_slot[0] >> 27) & 0x1Fu;
        if (max_dci > cur_entries) {
            in_slot[0] = (in_slot[0] & ~(0x1Fu << 27)) | ((uint32_t)max_dci << 27);
        }

        auto* ep_in = reinterpret_cast<uint32_t*>(in_ctx_phys + (uint64_t)(1 + in_dci) * hc->ctx_size);
        ep_in[1] = (3u << 1) | (6u << 3) | ((uint32_t)in_mps << 16);
        ep_in[2] = (uint32_t)(dev.in_ring.phys & 0xFFFFFFFFu) | 1u;
        ep_in[3] = (uint32_t)(dev.in_ring.phys >> 32);
        ep_in[4] = (in_mps >= 1024) ? 1024u : 512u;

        auto* ep_out = reinterpret_cast<uint32_t*>(in_ctx_phys + (uint64_t)(1 + out_dci) * hc->ctx_size);
        ep_out[1] = (3u << 1) | (2u << 3) | ((uint32_t)out_mps << 16);
        ep_out[2] = (uint32_t)(dev.out_ring.phys & 0xFFFFFFFFu) | 1u;
        ep_out[3] = (uint32_t)(dev.out_ring.phys >> 32);
        ep_out[4] = (out_mps >= 1024) ? 1024u : 512u;

        if (!send_command_locked(hc, in_ctx_phys, 0, (TRB_CONFIGURE_EP << 10) | ((uint32_t)slot_id << 24), nullptr)) {
            g_kapi->kputs("xHCI: CONFIGURE_EP failed for USB Mass Storage");
            cleanup_fail();
            return false;
        }

        dev.hc = hc;
        dev.slot_id = slot_id;
        dev.in_dci = in_dci;
        dev.out_dci = out_dci;
        dev.in_ep_addr = (uint8_t)(0x80u | in_ep);
        dev.out_ep_addr = out_ep;
        dev.ep0_ring = ep0;

        delay_ms(50);

        uint8_t inq_cdb[6] = { 0x12, 0, 0, 0, 36, 0 };
        uint8_t inq_buf[36] = {};
        msc_scsi_cmd_locked(&dev, inq_cdb, 6, inq_buf, 36, true);

        uint8_t tur[6] = { 0x00, 0, 0, 0, 0, 0 };
        for (int tries = 0; tries < 10; tries++) {
            if (msc_scsi_cmd_locked(&dev, tur, 6, nullptr, 0, false)) break;
            uint8_t rs[6] = { 0x03, 0, 0, 0, 18, 0 };
            uint8_t sense[18] = {};
            msc_scsi_cmd_locked(&dev, rs, 6, sense, 18, true);
            delay_ms(50);
        }

        uint8_t rc10[10] = { 0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
        uint8_t cap[8] = {};
        bool cap_ok = false;
        for (int tries = 0; tries < 3; tries++) {
            if (msc_scsi_cmd_locked(&dev, rc10, 10, cap, 8, true)) {
                cap_ok = true;
                break;
            }
            delay_ms(50);
        }
        if (!cap_ok) {
            g_kapi->kputs("xHCI: SCSI READ_CAPACITY(10) failed");
            cleanup_fail();
            return false;
        }

        uint32_t last_lba = ((uint32_t)cap[0] << 24) | ((uint32_t)cap[1] << 16) | ((uint32_t)cap[2] << 8) | cap[3];
        uint32_t blk_sz = ((uint32_t)cap[4] << 24) | ((uint32_t)cap[5] << 16) | ((uint32_t)cap[6] << 8) | cap[7];
        dev.block_count = (uint64_t)last_lba + 1ULL;
        dev.block_size = blk_sz ? blk_sz : 512u;
        dev.active = true;

        char name[16] = "UsbDisk0";
        name[7] = (char)('0' + (g_usb_disk_seq++ % 10));

        g_kapi->kprintf("xHCI: USB Mass Storage ready (%u blocks x %u B)\n", (uint32_t)dev.block_count, dev.block_size);
        blk::Ops ops{ msc_blk_read, msc_blk_write };
        dev.blk_disk_id = g_kapi->blk_register_disk(name, blk::Kind::USB, dev.block_size, dev.block_count, ops, &dev);
        return true;
    }

    static bool init_hid_device_locked(XhciController* hc, uint8_t slot_id, uint8_t speed, Ring* ep0,
                                       bool is_keyboard, uint8_t iface_num, uint8_t ep_num, uint16_t mps,
                                       uint8_t bInterval, uint64_t in_ctx_phys, uint64_t dev_ctx_phys) {
        int free_idx = -1;
        for (uint32_t i = 0; i < MAX_HID_DEVS; i++) {
            if (!hc->hids[i].active) { free_idx = (int)i; break; }
        }
        if (free_idx < 0) return false;

        HidDevice& dev = hc->hids[free_idx];
        memset(&dev, 0, sizeof(dev));

        if (!init_ring(&dev.ring)) return false;
        dev.buf_phys = g_kapi->pmm_alloc_frame();
        if (!dev.buf_phys) {
            g_kapi->pmm_free_frame(dev.ring.phys);
            memset(&dev, 0, sizeof(dev));
            return false;
        }
        memset((void*)dev.buf_phys, 0, 4096);

        uint8_t dci = (uint8_t)(ep_num * 2u + 1u);
        uint8_t interval = encode_interrupt_interval(speed, bInterval);

        memset((void*)in_ctx_phys, 0, 4096);
        auto* icc = reinterpret_cast<uint32_t*>(in_ctx_phys);
        icc[1] = (1u << 0) | (1u << dci);

        auto* out_slot = reinterpret_cast<uint32_t*>(dev_ctx_phys);
        auto* in_slot = reinterpret_cast<uint32_t*>(in_ctx_phys + hc->ctx_size);
        memcpy(in_slot, out_slot, hc->ctx_size);
        uint32_t cur_entries = (in_slot[0] >> 27) & 0x1Fu;
        if (dci > cur_entries) {
            in_slot[0] = (in_slot[0] & ~(0x1Fu << 27)) | ((uint32_t)dci << 27);
        }

        auto* ep_ctx = reinterpret_cast<uint32_t*>(in_ctx_phys + (uint64_t)(1 + dci) * hc->ctx_size);
        ep_ctx[0] = (uint32_t)interval << 16;
        ep_ctx[1] = (3u << 1) | (7u << 3) | ((uint32_t)mps << 16);
        ep_ctx[2] = (uint32_t)(dev.ring.phys & 0xFFFFFFFFu) | 1u;
        ep_ctx[3] = (uint32_t)(dev.ring.phys >> 32);
        ep_ctx[4] = (uint32_t)mps | ((uint32_t)mps << 16);

        if (!send_command_locked(hc, in_ctx_phys, 0, (TRB_CONFIGURE_EP << 10) | ((uint32_t)slot_id << 24), nullptr)) {
            g_kapi->kputs("xHCI: CONFIGURE_EP failed for USB HID");
            g_kapi->pmm_free_frame(dev.ring.phys);
            g_kapi->pmm_free_frame(dev.buf_phys);
            memset(&dev, 0, sizeof(dev));
            return false;
        }

        control_transfer_locked(hc, slot_id, ep0, 0x21, 0x0B, 0, iface_num, 0, 0);
        control_transfer_locked(hc, slot_id, ep0, 0x21, 0x0A, 0, iface_num, 0, 0);

        dev.active = true;
        dev.is_keyboard = is_keyboard;
        dev.slot_id = slot_id;
        dev.dci = dci;
        dev.mps = mps;

        arm_hid_endpoint(hc, &dev);
        g_kapi->kprintf("xHCI: USB HID %s ready (slot=%u ep=%u)\n",
                        is_keyboard ? "Keyboard" : "Mouse", slot_id, ep_num);
        return true;
    }

    static void enumerate_device_locked(XhciController* hc, uint32_t root_port_id,
                                        uint8_t parent_hub_slot, uint8_t parent_port,
                                        uint32_t route_string, uint8_t depth,
                                        uint8_t speed, uint8_t tt_slot_id, uint8_t tt_port_num);

    static void scan_hub_ports_locked(XhciController* hc, HubDevice* hub, bool initial_scan) {
        if (!hub || !hub->active || !hc->slots[hub->slot_id].active) return;
        Ring* ep0 = &hc->slots[hub->slot_id].ep0;

        uint64_t buf_phys = g_kapi->pmm_alloc_frame();
        if (!buf_phys) return;

        bool hub_ok = true;
        for (uint8_t p = 1; p <= hub->num_ports; p++) {
            memset((void*)buf_phys, 0, 8);
            if (!control_transfer_locked(hc, hub->slot_id, ep0, 0xA3, 0, 0, p, 4, buf_phys)) {
                hub_ok = false;
                break;
            }
            uint16_t st = *reinterpret_cast<const uint16_t*>(buf_phys);
            uint16_t ch = *reinterpret_cast<const uint16_t*>(buf_phys + 2);

            if (ch & 0x0001u) control_transfer_locked(hc, hub->slot_id, ep0, 0x23, 1, 16, p, 0, 0);
            if (ch & 0x0002u) control_transfer_locked(hc, hub->slot_id, ep0, 0x23, 1, 17, p, 0, 0);
            if (ch & 0x0004u) control_transfer_locked(hc, hub->slot_id, ep0, 0x23, 1, 18, p, 0, 0);
            if (ch & 0x0008u) control_transfer_locked(hc, hub->slot_id, ep0, 0x23, 1, 19, p, 0, 0);
            if (ch & 0x0010u) control_transfer_locked(hc, hub->slot_id, ep0, 0x23, 1, 20, p, 0, 0);

            bool connected = (st & 0x0001u) != 0;
            if (!connected) {
                if (hub->port_connected[p]) {
                    g_kapi->kprintf("xHCI: hub slot %u port %u disconnected\n", hub->slot_id, p);
                    teardown_port_children_locked(hc, hub->slot_id, p);
                    hub->port_connected[p] = false;
                }
                continue;
            }

            if (hub->port_connected[p]) {
                if ((ch & 0x0001u) || !(st & 0x0002u)) {
                    teardown_port_children_locked(hc, hub->slot_id, p);
                    hub->port_connected[p] = false;
                } else {
                    continue;
                }
            }

            if (!initial_scan) {
                delay_ms(100);
                memset((void*)buf_phys, 0, 8);
                if (!control_transfer_locked(hc, hub->slot_id, ep0, 0xA3, 0, 0, p, 4, buf_phys)) {
                    hub_ok = false;
                    break;
                }
                st = *reinterpret_cast<const uint16_t*>(buf_phys);
                if (!(st & 0x0001u)) continue;
            }

            if (hub->speed < 4 || !(st & 0x0002u)) {
                if (!control_transfer_locked(hc, hub->slot_id, ep0, 0x23, 3, 4, p, 0, 0)) continue;
                bool reset_done = false;
                for (uint32_t tries = 0; tries < 125; tries++) {
                    delay_ms(2);
                    if (!control_transfer_locked(hc, hub->slot_id, ep0, 0xA3, 0, 0, p, 4, buf_phys)) break;
                    uint16_t pst = *reinterpret_cast<const uint16_t*>(buf_phys);
                    uint16_t pch = *reinterpret_cast<const uint16_t*>(buf_phys + 2);
                    if ((pch & 0x0010u) || !(pst & 0x0010u)) {
                        reset_done = true;
                        break;
                    }
                }
                if (!reset_done) continue;
                control_transfer_locked(hc, hub->slot_id, ep0, 0x23, 1, 20, p, 0, 0);
                control_transfer_locked(hc, hub->slot_id, ep0, 0x23, 1, 16, p, 0, 0);
                delay_ms(25);
            }

            if (!control_transfer_locked(hc, hub->slot_id, ep0, 0xA3, 0, 0, p, 4, buf_phys)) {
                hub_ok = false;
                break;
            }
            st = *reinterpret_cast<const uint16_t*>(buf_phys);
            if (!(st & 0x0001u) || !(st & 0x0002u)) continue;

            uint8_t child_speed = 1;
            if (hub->speed >= 4) {
                child_speed = 4;
            } else if (st & 0x0200u) {
                child_speed = 2;
            } else if (st & 0x0400u) {
                child_speed = 3;
            } else {
                child_speed = 1;
            }

            uint8_t child_tt_slot = 0;
            uint8_t child_tt_port = 0;
            if (child_speed == 1 || child_speed == 2) {
                if (hub->speed == 3) {
                    child_tt_slot = hub->slot_id;
                    child_tt_port = p;
                } else if (hub->tt_slot_id != 0) {
                    child_tt_slot = hub->tt_slot_id;
                    child_tt_port = hub->tt_port_num;
                }
            }

            uint32_t child_route = hub->route_string | ((uint32_t)(p & 0xFu) << (hub->depth * 4u));
            g_kapi->kprintf("xHCI: hub slot %u port %u device connected (speed=%u)\n", hub->slot_id, p, child_speed);
            hub->port_connected[p] = true;
            enumerate_device_locked(hc, hub->root_port_id, hub->slot_id, p, child_route,
                                    (uint8_t)(hub->depth + 1), child_speed, child_tt_slot, child_tt_port);
        }

        g_kapi->pmm_free_frame(buf_phys);
        hub->status_dirty = false;
        if (hub_ok && hub->active) {
            arm_hub_endpoint(hc, hub);
        }
    }

    static void init_hub_device_locked(XhciController* hc, uint8_t slot_id, uint32_t root_port_id,
                                       uint32_t route_string, uint8_t depth, uint8_t speed,
                                       uint8_t tt_slot_id, uint8_t tt_port_num, uint8_t dev_proto,
                                       Ring* ep0, uint8_t int_ep_num, uint16_t int_mps, uint8_t int_interval,
                                       uint64_t in_ctx_phys, uint64_t dev_ctx_phys, uint64_t ctrl_buf_phys) {
        if (depth >= 4) return;

        int free_idx = -1;
        for (uint32_t i = 0; i < MAX_HUB_DEVS; i++) {
            if (!hc->hubs[i].active) { free_idx = (int)i; break; }
        }
        if (free_idx < 0) return;

        uint16_t desc_val = (speed >= 4) ? 0x2A00u : 0x2900u;
        uint16_t desc_len = (speed >= 4) ? 12u : 9u;
        memset((void*)ctrl_buf_phys, 0, 64);
        if (!control_transfer_locked(hc, slot_id, ep0, 0xA0, 6, desc_val, 0, desc_len, ctrl_buf_phys)) {
            g_kapi->kprintf("xHCI: hub slot %u GET_HUB_DESCRIPTOR failed\n", slot_id);
            return;
        }

        const auto* hdesc = reinterpret_cast<const uint8_t*>(ctrl_buf_phys);
        uint8_t num_ports = hdesc[2];
        if (num_ports == 0) return;
        if (num_ports > 15) num_ports = 15;
        uint16_t hub_chars = (uint16_t)hdesc[3] | ((uint16_t)hdesc[4] << 8);
        uint32_t pwr_wait_ms = (uint32_t)hdesc[5] * 2u;
        if (pwr_wait_ms < 150) pwr_wait_ms = 150;

        if (speed >= 4) {
            control_transfer_locked(hc, slot_id, ep0, 0x20, 12, depth, 0, 0, 0);
        }

        HubDevice& hub = hc->hubs[free_idx];
        memset(&hub, 0, sizeof(hub));

        memset((void*)in_ctx_phys, 0, 4096);
        auto* icc = reinterpret_cast<uint32_t*>(in_ctx_phys);
        icc[1] = (1u << 0);

        auto* out_slot = reinterpret_cast<uint32_t*>(dev_ctx_phys);
        auto* in_slot = reinterpret_cast<uint32_t*>(in_ctx_phys + hc->ctx_size);
        memcpy(in_slot, out_slot, hc->ctx_size);
        in_slot[0] |= (1u << 26);
        if (speed == 3 && dev_proto == 2) {
            in_slot[0] |= (1u << 25);
        }
        in_slot[1] = (in_slot[1] & 0x00FFFFFFu) | ((uint32_t)num_ports << 24);
        if (speed == 3) {
            uint32_t ttt = (hub_chars >> 5) & 3u;
            in_slot[2] = (in_slot[2] & ~(3u << 16)) | (ttt << 16);
        }

        if (int_ep_num > 0 && init_ring(&hub.int_ring)) {
            hub.int_buf_phys = g_kapi->pmm_alloc_frame();
            if (hub.int_buf_phys) {
                memset((void*)hub.int_buf_phys, 0, 4096);
                uint8_t hub_dci = (uint8_t)(int_ep_num * 2u + 1u);
                hub.int_dci = hub_dci;
                hub.int_mps = int_mps ? int_mps : 1u;
                icc[1] |= (1u << hub_dci);
                uint32_t cur_entries = (in_slot[0] >> 27) & 0x1Fu;
                if (hub_dci > cur_entries) {
                    in_slot[0] = (in_slot[0] & ~(0x1Fu << 27)) | ((uint32_t)hub_dci << 27);
                }
                uint8_t iv = encode_interrupt_interval(speed, int_interval);
                auto* ep_ctx = reinterpret_cast<uint32_t*>(in_ctx_phys + (uint64_t)(1 + hub_dci) * hc->ctx_size);
                ep_ctx[0] = (uint32_t)iv << 16;
                ep_ctx[1] = (3u << 1) | (7u << 3) | ((uint32_t)hub.int_mps << 16);
                ep_ctx[2] = (uint32_t)(hub.int_ring.phys & 0xFFFFFFFFu) | 1u;
                ep_ctx[3] = (uint32_t)(hub.int_ring.phys >> 32);
                ep_ctx[4] = (uint32_t)hub.int_mps | ((uint32_t)hub.int_mps << 16);
            } else {
                g_kapi->pmm_free_frame(hub.int_ring.phys);
                hub.int_ring = {};
            }
        }

        if (!send_command_locked(hc, in_ctx_phys, 0, (TRB_CONFIGURE_EP << 10) | ((uint32_t)slot_id << 24), nullptr)) {
            g_kapi->kprintf("xHCI: hub slot %u CONFIGURE_EP failed\n", slot_id);
            if (hub.int_ring.phys) g_kapi->pmm_free_frame(hub.int_ring.phys);
            if (hub.int_buf_phys) g_kapi->pmm_free_frame(hub.int_buf_phys);
            memset(&hub, 0, sizeof(hub));
            return;
        }

        hub.active = true;
        hub.slot_id = slot_id;
        hub.root_port_id = (uint8_t)root_port_id;
        hub.route_string = route_string;
        hub.depth = depth;
        hub.speed = speed;
        hub.tt_slot_id = tt_slot_id;
        hub.tt_port_num = tt_port_num;
        hub.num_ports = num_ports;

        g_kapi->kprintf("xHCI: USB Hub slot %u ready (%u ports, depth=%u)\n", slot_id, num_ports, depth);

        for (uint8_t p = 1; p <= num_ports; p++) {
            control_transfer_locked(hc, slot_id, ep0, 0x23, 3, 8, p, 0, 0);
        }
        delay_ms(pwr_wait_ms);

        scan_hub_ports_locked(hc, &hub, true);
    }

    static void enumerate_device_locked(XhciController* hc, uint32_t root_port_id,
                                        uint8_t parent_hub_slot, uint8_t parent_port,
                                        uint32_t route_string, uint8_t depth,
                                        uint8_t speed, uint8_t tt_slot_id, uint8_t tt_port_num) {
        Trb evt{};
        if (!send_command_locked(hc, 0, 0, TRB_ENABLE_SLOT << 10, &evt)) {
            g_kapi->kprintf("xHCI: ENABLE_SLOT failed (root_port=%u)\n", root_port_id);
            return;
        }
        uint8_t slot_id = (uint8_t)((evt.control >> 24) & 0xFFu);
        if (slot_id == 0 || slot_id > hc->max_slots) return;

        uint64_t dev_ctx_phys = g_kapi->pmm_alloc_frame();
        uint64_t in_ctx_phys = g_kapi->pmm_alloc_frame();
        uint64_t ctrl_buf_phys = g_kapi->pmm_alloc_frame();
        Ring ep0{};
        if (!dev_ctx_phys || !in_ctx_phys || !ctrl_buf_phys || !init_ring(&ep0)) {
            if (dev_ctx_phys) g_kapi->pmm_free_frame(dev_ctx_phys);
            if (in_ctx_phys) g_kapi->pmm_free_frame(in_ctx_phys);
            if (ctrl_buf_phys) g_kapi->pmm_free_frame(ctrl_buf_phys);
            if (ep0.phys) g_kapi->pmm_free_frame(ep0.phys);
            send_command_locked(hc, 0, 0, (TRB_DISABLE_SLOT << 10) | ((uint32_t)slot_id << 24), nullptr);
            return;
        }

        memset((void*)dev_ctx_phys, 0, 4096);
        memset((void*)in_ctx_phys, 0, 4096);
        reinterpret_cast<uint64_t*>(hc->dcbaa_phys)[slot_id] = dev_ctx_phys;

        SlotRecord& sr = hc->slots[slot_id];
        memset(&sr, 0, sizeof(sr));
        sr.active = true;
        sr.slot_id = slot_id;
        sr.root_port_id = (uint8_t)root_port_id;
        sr.parent_hub_slot = parent_hub_slot;
        sr.parent_port = parent_port;
        sr.dev_ctx_phys = dev_ctx_phys;
        sr.ep0 = ep0;

        auto* icc = reinterpret_cast<uint32_t*>(in_ctx_phys);
        icc[1] = (1u << 0) | (1u << 1);

        auto* slot_ctx = reinterpret_cast<uint32_t*>(in_ctx_phys + hc->ctx_size);
        slot_ctx[0] = (1u << 27) | ((uint32_t)speed << 20) | (route_string & 0xFFFFFu);
        slot_ctx[1] = (root_port_id << 16);
        if (tt_slot_id != 0) {
            slot_ctx[2] = ((uint32_t)tt_port_num << 8) | (uint32_t)tt_slot_id;
        }

        uint16_t mps0 = default_ep0_mps(speed);
        auto* ep0_ctx = reinterpret_cast<uint32_t*>(in_ctx_phys + 2ULL * hc->ctx_size);
        ep0_ctx[1] = (3u << 1) | (4u << 3) | ((uint32_t)mps0 << 16);
        ep0_ctx[2] = (uint32_t)(sr.ep0.phys & 0xFFFFFFFFu) | 1u;
        ep0_ctx[3] = (uint32_t)(sr.ep0.phys >> 32);
        ep0_ctx[4] = 8u;

        if (!send_command_locked(hc, in_ctx_phys, 0, (TRB_ADDRESS_DEVICE << 10) | ((uint32_t)slot_id << 24), nullptr)) {
            g_kapi->kprintf("xHCI: ADDRESS_DEVICE failed (root_port=%u route=%x)\n", root_port_id, route_string);
            g_kapi->pmm_free_frame(in_ctx_phys);
            g_kapi->pmm_free_frame(ctrl_buf_phys);
            teardown_slot_locked(hc, slot_id);
            return;
        }
        delay_ms(10);

        memset((void*)ctrl_buf_phys, 0, 64);
        if (!control_transfer_locked(hc, slot_id, &sr.ep0, 0x80, 6, 0x0100, 0, 8, ctrl_buf_phys)) {
            g_kapi->kprintf("xHCI: GET_DEV_DESC(8) failed on slot %u\n", slot_id);
            g_kapi->pmm_free_frame(in_ctx_phys);
            g_kapi->pmm_free_frame(ctrl_buf_phys);
            teardown_slot_locked(hc, slot_id);
            return;
        }

        auto* dd = reinterpret_cast<UsbDevDesc*>(ctrl_buf_phys);
        if (speed == 1 && dd->bMaxPacketSize0 != 0 && dd->bMaxPacketSize0 != mps0) {
            mps0 = dd->bMaxPacketSize0;
            memset((void*)in_ctx_phys, 0, 4096);
            icc[1] = (1u << 1);
            ep0_ctx[1] = (3u << 1) | (4u << 3) | ((uint32_t)mps0 << 16);
            send_command_locked(hc, in_ctx_phys, 0, (TRB_EVALUATE_CTX << 10) | ((uint32_t)slot_id << 24), nullptr);
        }

        if (!control_transfer_locked(hc, slot_id, &sr.ep0, 0x80, 6, 0x0100, 0, 18, ctrl_buf_phys)) {
            g_kapi->kprintf("xHCI: GET_DEV_DESC(18) failed on slot %u\n", slot_id);
            g_kapi->pmm_free_frame(in_ctx_phys);
            g_kapi->pmm_free_frame(ctrl_buf_phys);
            teardown_slot_locked(hc, slot_id);
            return;
        }

        uint8_t dev_class = dd->bDeviceClass;
        uint8_t dev_proto = dd->bDeviceProtocol;
        g_kapi->kprintf("xHCI: slot %u VID=%x PID=%x class=%x\n", slot_id, dd->idVendor, dd->idProduct, dev_class);

        memset((void*)ctrl_buf_phys, 0, 64);
        if (!control_transfer_locked(hc, slot_id, &sr.ep0, 0x80, 6, 0x0200, 0, 9, ctrl_buf_phys)) {
            g_kapi->pmm_free_frame(in_ctx_phys);
            g_kapi->pmm_free_frame(ctrl_buf_phys);
            teardown_slot_locked(hc, slot_id);
            return;
        }
        auto* cfg = reinterpret_cast<UsbCfgDesc*>(ctrl_buf_phys);
        uint16_t total_len = cfg->wTotalLength;
        if (total_len < 9 || total_len > 2048) total_len = 2048;

        memset((void*)ctrl_buf_phys, 0, total_len);
        if (!control_transfer_locked(hc, slot_id, &sr.ep0, 0x80, 6, 0x0200, 0, total_len, ctrl_buf_phys)) {
            g_kapi->pmm_free_frame(in_ctx_phys);
            g_kapi->pmm_free_frame(ctrl_buf_phys);
            teardown_slot_locked(hc, slot_id);
            return;
        }
        uint8_t cfg_val = cfg->bConfigurationValue;

        if (!control_transfer_locked(hc, slot_id, &sr.ep0, 0x00, 9, cfg_val, 0, 0, 0)) {
            g_kapi->pmm_free_frame(in_ctx_phys);
            g_kapi->pmm_free_frame(ctrl_buf_phys);
            teardown_slot_locked(hc, slot_id);
            return;
        }
        delay_ms(20);

        const auto* raw = reinterpret_cast<const uint8_t*>(ctrl_buf_phys);

        if (dev_class == 0x09) {
            uint8_t hub_int_ep = 0;
            uint16_t hub_int_mps = 1;
            uint8_t hub_int_iv = 12;
            for (uint16_t off = 0; off + 2 <= total_len;) {
                uint8_t dlen = raw[off];
                uint8_t dtype = raw[off + 1];
                if (dlen < 2 || off + dlen > total_len) break;
                if (dtype == 5 && dlen >= sizeof(UsbEpDesc)) {
                    const auto* ep = reinterpret_cast<const UsbEpDesc*>(raw + off);
                    if ((ep->bmAttributes & 3u) == 3u && (ep->bEndpointAddress & 0x80u)) {
                        hub_int_ep = ep->bEndpointAddress & 0x0Fu;
                        hub_int_mps = ep->wMaxPacketSize & 0x07FFu;
                        hub_int_iv = ep->bInterval;
                        break;
                    }
                }
                off += dlen;
            }
            init_hub_device_locked(hc, slot_id, root_port_id, route_string, depth, speed,
                                   tt_slot_id, tt_port_num, dev_proto, &sr.ep0,
                                   hub_int_ep, hub_int_mps, hub_int_iv,
                                   in_ctx_phys, dev_ctx_phys, ctrl_buf_phys);
            g_kapi->pmm_free_frame(in_ctx_phys);
            g_kapi->pmm_free_frame(ctrl_buf_phys);
            return;
        }

        uint8_t cur_iface_num = 0;
        uint8_t cur_alt = 0;
        uint8_t cur_class = 0, cur_sub = 0, cur_proto = 0;
        uint8_t msc_in_ep = 0, msc_out_ep = 0;
        uint16_t msc_in_mps = 0, msc_out_mps = 0;
        bool msc_ready = false;

        for (uint16_t off = 0; off + 2 <= total_len;) {
            uint8_t dlen = raw[off];
            uint8_t dtype = raw[off + 1];
            if (dlen < 2 || off + dlen > total_len) break;

            if (dtype == 4 && dlen >= sizeof(UsbIfaceDesc)) {
                const auto* id = reinterpret_cast<const UsbIfaceDesc*>(raw + off);
                cur_iface_num = id->bInterfaceNumber;
                cur_alt = id->bAlternateSetting;
                cur_class = id->bInterfaceClass;
                cur_sub = id->bInterfaceSubClass;
                cur_proto = id->bInterfaceProtocol;
                msc_in_ep = 0;
                msc_out_ep = 0;
                msc_ready = false;
            } else if (dtype == 5 && dlen >= sizeof(UsbEpDesc) && cur_alt == 0) {
                const auto* ep = reinterpret_cast<const UsbEpDesc*>(raw + off);
                uint8_t ep_num = ep->bEndpointAddress & 0x0Fu;
                bool is_in = (ep->bEndpointAddress & 0x80u) != 0;
                uint8_t xtype = ep->bmAttributes & 0x03u;
                uint16_t mps = ep->wMaxPacketSize & 0x07FFu;

                if (cur_class == 3 && cur_sub == 1 && (cur_proto == 1 || cur_proto == 2) &&
                    xtype == 3 && is_in && ep_num > 0) {
                    init_hid_device_locked(hc, slot_id, speed, &sr.ep0, (cur_proto == 1),
                                           cur_iface_num, ep_num, mps, ep->bInterval, in_ctx_phys, dev_ctx_phys);
                } else if (cur_class == 8 && cur_sub == 6 && cur_proto == 0x50 && xtype == 2 && ep_num > 0 && !msc_ready) {
                    if (is_in) {
                        msc_in_ep = ep_num;
                        msc_in_mps = mps;
                    } else {
                        msc_out_ep = ep_num;
                        msc_out_mps = mps;
                    }
                    if (msc_in_ep && msc_out_ep) {
                        msc_ready = init_msc_device_locked(hc, slot_id, &sr.ep0, msc_in_ep, msc_in_mps,
                                                           msc_out_ep, msc_out_mps, in_ctx_phys, dev_ctx_phys);
                    }
                }
            }
            off += dlen;
        }

        g_kapi->pmm_free_frame(in_ctx_phys);
        g_kapi->pmm_free_frame(ctrl_buf_phys);
    }

    static void enumerate_port_locked(XhciController* hc, uint32_t port_idx) {
        uint64_t portsc_addr = hc->op_base + 0x400ULL + (uint64_t)port_idx * 0x10ULL;
        uint32_t sc = rd32(portsc_addr);
        if (!(sc & PORTSC_CCS)) return;

        uint32_t port_id = port_idx + 1;
        if (!(sc & PORTSC_PED)) {
            wr32(portsc_addr, (sc & PORTSC_RWS_MASK) | PORTSC_PR);
            bool reset_ok = false;
            for (uint32_t ms = 0; ms < 250; ms++) {
                sc = rd32(portsc_addr);
                if ((sc & PORTSC_PRC) || ((sc & PORTSC_PED) && !(sc & PORTSC_PR))) {
                    reset_ok = true;
                    break;
                }
                delay_ms(1);
            }
            if (!reset_ok) {
                g_kapi->kprintf("xHCI: port %u reset timeout (sc=%x)\n", port_id, sc);
                return;
            }
            wr32(portsc_addr, (sc & PORTSC_RWS_MASK) | PORTSC_CHANGE_BITS);
            delay_ms(20);
            sc = rd32(portsc_addr);
            if (!(sc & PORTSC_PED)) {
                g_kapi->kprintf("xHCI: port %u not enabled after reset (sc=%x)\n", port_id, sc);
                return;
            }
        } else {
            wr32(portsc_addr, (sc & PORTSC_RWS_MASK) | PORTSC_CHANGE_BITS);
            delay_ms(10);
        }

        uint8_t speed = (uint8_t)((sc >> 10) & 0xFu);
        g_kapi->kprintf("xHCI: port %u enabled (speed=%u)\n", port_id, speed);
        hc->root_port_connected[port_idx] = true;
        enumerate_device_locked(hc, port_id, 0, (uint8_t)port_id, 0, 0, speed, 0, 0);
    }

    static void process_hotplug_locked(XhciController* hc) {
        for (uint32_t p = 0; p < hc->max_ports; p++) {
            uint64_t portsc_addr = hc->op_base + 0x400ULL + (uint64_t)p * 0x10ULL;
            uint32_t sc = rd32(portsc_addr);
            bool connected = (sc & PORTSC_CCS) != 0;
            bool csc = (sc & PORTSC_CSC) != 0;
            bool ped = (sc & PORTSC_PED) != 0;
            uint8_t port_id = (uint8_t)(p + 1);

            if (!connected) {
                if (sc & PORTSC_CHANGE_BITS) {
                    wr32(portsc_addr, (sc & PORTSC_RWS_MASK) | PORTSC_CHANGE_BITS);
                }
                if (hc->root_port_connected[p]) {
                    g_kapi->kprintf("xHCI: port %u disconnected\n", port_id);
                    teardown_port_children_locked(hc, 0, port_id);
                    hc->root_port_connected[p] = false;
                }
                continue;
            }

            if (hc->root_port_connected[p]) {
                if (csc || !ped) {
                    g_kapi->kprintf("xHCI: port %u re-enumerating (sc=%x)\n", port_id, sc);
                    teardown_port_children_locked(hc, 0, port_id);
                    hc->root_port_connected[p] = false;
                } else {
                    if (sc & PORTSC_CHANGE_BITS) {
                        wr32(portsc_addr, (sc & PORTSC_RWS_MASK) | PORTSC_CHANGE_BITS);
                    }
                    continue;
                }
            }

            if (sc & PORTSC_CHANGE_BITS) {
                wr32(portsc_addr, (sc & PORTSC_RWS_MASK) | PORTSC_CHANGE_BITS);
            }
            delay_ms(100);
            if (rd32(portsc_addr) & PORTSC_CCS) {
                enumerate_port_locked(hc, p);
            }
        }

        for (uint32_t i = 0; i < MAX_HUB_DEVS; i++) {
            HubDevice& hub = hc->hubs[i];
            if (hub.active && (hub.status_dirty || !hub.int_armed)) {
                scan_hub_ports_locked(hc, &hub, false);
            }
        }
    }

    static void bios_handoff(uint64_t mmio_base, uint32_t hccparams1) {
        uint32_t xecp = ((hccparams1 >> 16) & 0xFFFFu) * 4u;
        for (int hops = 0; xecp != 0 && hops < 64; hops++) {
            uint32_t val = rd32(mmio_base + xecp);
            uint8_t cap_id = (uint8_t)(val & 0xFFu);
            if (cap_id == 1) {
                if (val & (1u << 16)) {
                    wr32(mmio_base + xecp, val | (1u << 24));
                    for (uint32_t ms = 0; ms < 1000; ms++) {
                        if ((rd32(mmio_base + xecp) & (1u << 16)) == 0) break;
                        delay_ms(1);
                    }
                    if (rd32(mmio_base + xecp) & (1u << 16)) {
                        g_kapi->kputs("xHCI: BIOS handoff timed out, forcing ownership");
                        wr32(mmio_base + xecp, (rd32(mmio_base + xecp) & ~(1u << 16)) | (1u << 24));
                    }
                }
                uint32_t ctls = rd32(mmio_base + xecp + 4);
                wr32(mmio_base + xecp + 4, (ctls & ~0x0000E011u) | 0xE0000000u);
                break;
            }
            uint32_t next = ((val >> 8) & 0xFFu) * 4u;
            if (next == 0) break;
            xecp += next;
        }
    }

    static bool xhci_probe(kdm::Device* dev) {
        g_kapi->kprintf("xHCI: probing PCI device (%x:%x:%x)\n",
                        dev->u.pci.bus, dev->u.pci.slot, dev->u.pci.func);

        PciBar bar0{};
        if (!g_kapi->pci_read_bar(dev->u.pci.bus, dev->u.pci.slot, dev->u.pci.func, 0, &bar0) || bar0.is_io) {
            g_kapi->kputs("xHCI: BAR0 missing or invalid");
            return false;
        }

        g_kapi->pci_enable_bus_master(dev->u.pci.bus, dev->u.pci.slot, dev->u.pci.func);

        size_t map_sz = (bar0.size > 0x100000ULL) ? 0x100000ULL : (size_t)bar0.size;
        uint64_t mmio = g_kapi->vmm_map_mmio(bar0.base, map_sz);
        if (!mmio) {
            g_kapi->kputs("xHCI: failed to map MMIO");
            return false;
        }

        uint32_t cap0 = rd32(mmio + 0x00);
        uint8_t cap_len = (uint8_t)(cap0 & 0xFFu);
        uint32_t hcsparams1 = rd32(mmio + 0x04);
        uint32_t hcsparams2 = rd32(mmio + 0x08);
        uint32_t hccparams1 = rd32(mmio + 0x10);
        uint32_t dboff = rd32(mmio + 0x14) & ~0x3u;
        uint32_t rtsoff = rd32(mmio + 0x18) & ~0x1Fu;

        bios_handoff(mmio, hccparams1);

        auto* hc = new XhciController{};
        memset(hc, 0, sizeof(XhciController));
        hc->mmio_base = mmio;
        hc->op_base = mmio + cap_len;
        hc->rt_base = mmio + rtsoff;
        hc->db_base = mmio + dboff;
        hc->max_slots = hcsparams1 & 0xFFu;
        if (hc->max_slots > MAX_SLOTS) hc->max_slots = MAX_SLOTS;
        hc->max_ports = (hcsparams1 >> 24) & 0xFFu;
        if (hc->max_ports > MAX_PORTS) hc->max_ports = MAX_PORTS;
        hc->ctx_size = (hccparams1 & (1u << 2)) ? 64u : 32u;

        wr32(hc->op_base + 0x00, rd32(hc->op_base + 0x00) & ~1u);
        for (uint32_t ms = 0; ms < 500; ms++) {
            if (rd32(hc->op_base + 0x04) & 1u) break;
            delay_ms(1);
        }

        wr32(hc->op_base + 0x00, 1u << 1);
        for (uint32_t ms = 0; ms < 1000; ms++) {
            if (!(rd32(hc->op_base + 0x00) & (1u << 1)) && !(rd32(hc->op_base + 0x04) & (1u << 11))) {
                break;
            }
            delay_ms(1);
        }
        if ((rd32(hc->op_base + 0x00) & (1u << 1)) || (rd32(hc->op_base + 0x04) & (1u << 11))) {
            g_kapi->kputs("xHCI: controller reset timed out");
            delete hc;
            return false;
        }

        wr32(hc->op_base + 0x38, hc->max_slots);

        hc->dcbaa_phys = g_kapi->pmm_alloc_frame();
        hc->evt_phys = g_kapi->pmm_alloc_frame();
        hc->erst_phys = g_kapi->pmm_alloc_frame();
        if (!hc->dcbaa_phys || !hc->evt_phys || !hc->erst_phys || !init_ring(&hc->cmd_ring)) {
            g_kapi->kputs("xHCI: failed to allocate DMA rings");
            delete hc;
            return false;
        }

        memset((void*)hc->dcbaa_phys, 0, 4096);
        memset((void*)hc->evt_phys, 0, 4096);
        memset((void*)hc->erst_phys, 0, 4096);
        hc->evt_trbs = reinterpret_cast<Trb*>(hc->evt_phys);
        hc->evt_deq = 0;
        hc->evt_cycle = 1;

        uint32_t sp_hi = (hcsparams2 >> 21) & 0x1Fu;
        uint32_t sp_lo = (hcsparams2 >> 27) & 0x1Fu;
        uint32_t max_sp = (sp_hi << 5) | sp_lo;
        if (max_sp > 0) {
            if (max_sp > 512) max_sp = 512;
            uint64_t sp_arr_phys = g_kapi->pmm_alloc_frame();
            if (sp_arr_phys) {
                auto* sp_arr = reinterpret_cast<uint64_t*>(sp_arr_phys);
                memset(sp_arr, 0, 4096);
                for (uint32_t i = 0; i < max_sp; i++) {
                    uint64_t p = g_kapi->pmm_alloc_frame();
                    if (p) memset((void*)p, 0, 4096);
                    sp_arr[i] = p;
                }
                reinterpret_cast<uint64_t*>(hc->dcbaa_phys)[0] = sp_arr_phys;
            }
        }

        wr64(hc->op_base + 0x30, hc->dcbaa_phys);
        wr64(hc->op_base + 0x18, hc->cmd_ring.phys | 1ULL);

        auto* erst = reinterpret_cast<ErstEntry*>(hc->erst_phys);
        erst[0].seg_base = hc->evt_phys;
        erst[0].seg_size = RING_TRBS;
        erst[0].rsv = 0;

        wr32(hc->rt_base + 0x20 + 0x08, 1);
        wr64(hc->rt_base + 0x20 + 0x18, hc->evt_phys | (1ULL << 3));
        wr64(hc->rt_base + 0x20 + 0x10, hc->erst_phys);
        wr32(hc->rt_base + 0x20 + 0x04, 0x000001F4u);
        wr32(hc->rt_base + 0x20 + 0x00, 0x03u);

        uint8_t bsp_lapic = (uint8_t)g_kapi->apic_lapic_id();
        uint8_t vec = g_kapi->irq_alloc_msi_vector(xhci_irq_handler, hc);
        if (vec && g_kapi->pci_enable_msi_or_msix(dev->u.pci.bus, dev->u.pci.slot, dev->u.pci.func, vec, bsp_lapic)) {
            hc->msi_enabled = true;
            g_kapi->kprintf("xHCI: MSI/MSI-X enabled on vector %u\n", vec);
        }
        g_kapi->irq_register_poll_hook(xhci_poll_hook, hc);

        wr32(hc->op_base + 0x00, (1u << 0) | (1u << 2));
        for (uint32_t ms = 0; ms < 500; ms++) {
            if ((rd32(hc->op_base + 0x04) & 1u) == 0) break;
            delay_ms(1);
        }

        for (uint32_t p = 0; p < hc->max_ports; p++) {
            uint64_t pa = hc->op_base + 0x400ULL + (uint64_t)p * 0x10ULL;
            uint32_t sc = rd32(pa);
            if (!(sc & PORTSC_PP)) {
                wr32(pa, (sc & PORTSC_RWS_MASK) | PORTSC_PP);
            }
        }
        delay_ms(300);

        g_kapi->kprintf("xHCI: online (ports=%u slots=%u ctx=%uB scratchpads=%u)\n",
                        hc->max_ports, hc->max_slots, hc->ctx_size, max_sp);

        dev->driver_data = hc;

        uint32_t msc_cnt = 0;
        uint32_t hid_cnt = 0;
        {
            kdrv_sdk::ScopedIrqLock guard(hc->lock);
            for (uint32_t p = 0; p < hc->max_ports; p++) {
                enumerate_port_locked(hc, p);
            }
            poll_events_locked(hc);
            __atomic_store_n(&hc->hotplug_pending, false, __ATOMIC_RELEASE);
            for (uint32_t i = 0; i < MAX_MSC_DEVS; i++) if (hc->mscs[i].active) msc_cnt++;
            for (uint32_t i = 0; i < MAX_HID_DEVS; i++) if (hc->hids[i].active) hid_cnt++;
        }

        if (g_controller_count < MAX_CONTROLLERS) {
            g_controllers[g_controller_count++] = hc;
        }

        g_kapi->kprintf("xHCI: controller done (%u USB disks, %u HID devices)\n", msc_cnt, hid_cnt);
        return true;
    }

    static void poll_hotplug() {
        for (uint32_t i = 0; i < g_controller_count; i++) {
            XhciController* hc = g_controllers[i];
            if (!hc) continue;

            if (!hc->msi_enabled || hc->msi_count == 0) {
                kdrv_sdk::ScopedIrqLock guard(hc->lock);
                poll_events_locked(hc);
            }

            if (__atomic_exchange_n(&hc->hotplug_pending, false, __ATOMIC_ACQ_REL)) {
                kdrv_sdk::ScopedIrqLock guard(hc->lock);
                process_hotplug_locked(hc);
            }
        }
    }

    static void hotplug_loop_cb(void*) {
        poll_hotplug();
    }

    static const kdm::MatchRule g_xhci_rules[] = {
        kdm::make_pci_class(0x0C, 0x03, 0x30, 10),
    };

    static kdm::Driver g_xhci_driver = {
        .name = "xhci",
        .bus = kdm::BusType::PCI,
        .probe = xhci_probe,
        .remove = nullptr,
        .rules = g_xhci_rules,
        .rule_count = 1,
        .match = nullptr,
        .priority = 0,
    };
}

extern "C" KDRV_EXPORT bool drv_entry(const kapi::KernelApi* api) {
    if (!api || api->abi_version != kapi::KDRV_ABI_VERSION) return false;
    g_kapi = api;
    g_kapi->register_loop_hook(xhci::hotplug_loop_cb, nullptr);
    return g_kapi->kdm_register_driver(xhci::g_xhci_driver);
}