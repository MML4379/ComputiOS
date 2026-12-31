#include <cpos.h>
#include <stdint.h>

namespace {
    constexpr int32_t WIN_W = 740;
    constexpr int32_t WIN_H = 500;
    constexpr int32_t MAX_CPUS = 16;
    constexpr int32_t MAX_PROCS = 32;
    constexpr int32_t HIST_LEN = 60;
    constexpr int32_t VISIBLE_ROWS = 10;

    inline int32_t imin(int32_t a, int32_t b) { return a < b ? a : b; }
    inline int32_t imax(int32_t a, int32_t b) { return a > b ? a : b; }
    inline int32_t iclamp(int32_t v, int32_t lo, int32_t hi) {
        return v < lo ? lo : (v > hi ? hi : v);
    }

    bool hit(int32_t mx, int32_t my, int32_t x, int32_t y, int32_t w, int32_t h) {
        return mx >= x && mx < x + w && my >= y && my < y + h;
    }

    void str_append(char* dst, int& p, int cap, const char* s) {
        while (s && *s && p < cap - 1) dst[p++] = *s++;
        dst[p] = '\0';
    }

    void u64_append(char* dst, int& p, int cap, uint64_t v, bool pad2 = false) {
        char tmp[24];
        int len = 0;
        if (v == 0) {
            tmp[len++] = '0';
        } else {
            while (v > 0 && len < 23) {
                tmp[len++] = static_cast<char>('0' + (v % 10));
                v /= 10;
            }
        }
        if (pad2 && len < 2 && p < cap - 1) dst[p++] = '0';
        for (int i = len - 1; i >= 0 && p < cap - 1; i--) dst[p++] = tmp[i];
        dst[p] = '\0';
    }

    void format_pct10(char* out, int cap, uint32_t pct10) {
        int p = 0;
        out[0] = '\0';
        u64_append(out, p, cap, pct10 / 10);
        str_append(out, p, cap, ".");
        u64_append(out, p, cap, pct10 % 10);
        str_append(out, p, cap, "%");
    }

    void format_mem_bytes(char* out, int cap, uint64_t bytes) {
        int p = 0;
        out[0] = '\0';
        if (bytes >= 1024ULL * 1024ULL) {
            uint64_t tenths = (bytes * 10ULL + (512ULL * 1024ULL)) / (1024ULL * 1024ULL);
            u64_append(out, p, cap, tenths / 10ULL);
            str_append(out, p, cap, ".");
            u64_append(out, p, cap, tenths % 10ULL);
            str_append(out, p, cap, " MiB");
        } else {
            uint64_t kib = (bytes + 512ULL) / 1024ULL;
            u64_append(out, p, cap, kib);
            str_append(out, p, cap, " KiB");
        }
    }

    void format_uptime(char* out, int cap, uint64_t ms) {
        uint64_t sec = ms / 1000ULL;
        uint64_t hrs = sec / 3600ULL;
        uint64_t mins = (sec % 3600ULL) / 60ULL;
        uint64_t secs = sec % 60ULL;
        int p = 0;
        out[0] = '\0';
        u64_append(out, p, cap, hrs, true);
        str_append(out, p, cap, ":");
        u64_append(out, p, cap, mins, true);
        str_append(out, p, cap, ":");
        u64_append(out, p, cap, secs, true);
    }

    struct ProcRow {
        uint32_t pid;
        uint32_t parent_pid;
        uint32_t threads;
        uint32_t handles;
        uint32_t caps;
        uint32_t cpu_pct10;
        uint64_t mem_bytes;
        char name[32];
    };

    struct HistoryRing {
        uint8_t vals[HIST_LEN];
        int head = 0;

        void push(uint8_t v) {
            if (v > 100) v = 100;
            vals[head] = v;
            head = (head + 1) % HIST_LEN;
        }

        uint8_t at(int idx) const {
            return vals[(head + idx) % HIST_LEN];
        }
    };

    void draw_history_chart(cpos::gui::Surface& cv, const cpos::ui::Palette& pal,
                            int32_t x, int32_t y, int32_t w, int32_t h,
                            const HistoryRing& hist, uint32_t line_col) {
        bool dark = (pal.mode == cpos::ui::ThemeMode::Dark);
        uint32_t bg = dark ? 0x09111Cu : 0xEFF5FCu;
        uint32_t grid = dark ? 0x162436u : 0xD2DFEEu;

        cpos::ui::draw_aero_pill(cv, x, y, w, h, bg, bg, bg, pal.border, 245, 7);

        for (int g = 1; g < 4; g++) {
            int32_t gy = y + (h * g) / 4;
            cv.fill_rect(x + 3, gy, w - 6, 1, grid);
        }
        for (int g = 1; g < 6; g++) {
            int32_t gx = x + (w * g) / 6;
            cv.fill_rect(gx, y + 3, 1, h - 6, grid);
        }

        int32_t inner_x = x + 3;
        int32_t inner_y = y + 3;
        int32_t inner_w = w - 6;
        int32_t inner_h = h - 6;
        if (inner_w <= 0 || inner_h <= 0) return;

        uint32_t fill_col = cpos::ui::blend_rgb(line_col, bg, dark ? 92 : 68);
        uint32_t peak_col = cpos::ui::blend_rgb(0xFFFFFFu, line_col, dark ? 60 : 15);

        for (int i = 0; i < HIST_LEN; i++) {
            int32_t x0 = inner_x + (i * inner_w) / HIST_LEN;
            int32_t x1 = inner_x + ((i + 1) * inner_w) / HIST_LEN;
            int32_t cw = imax(1, x1 - x0);
            int32_t pct = hist.at(i);
            int32_t bh = (pct * inner_h) / 100;
            if (bh > 0) {
                int32_t top_y = inner_y + (inner_h - bh);
                cv.fill_rect(x0, top_y, cw, bh, fill_col);
                cv.fill_rect(x0, top_y, cw, imin(2, bh), peak_col);
            }
        }
    }

    void draw_aero_progress(cpos::gui::Surface& cv, const cpos::ui::Palette& pal,
                            int32_t x, int32_t y, int32_t w, int32_t h,
                            int32_t pct, uint32_t fill_col) {
        uint32_t track = (pal.mode == cpos::ui::ThemeMode::Dark) ? 0x09111Cu : 0xDCE5F0u;
        cpos::ui::draw_aero_pill(cv, x, y, w, h, track, track, track, pal.border, 235, h / 2);
        int32_t fw = (iclamp(pct, 0, 100) * (w - 4)) / 100;
        if (fw >= 8) {
            cpos::ui::draw_aero_pill(cv, x + 2, y + 2, fw, h - 4,
                                     cpos::ui::blend_rgb(0xFFFFFFu, fill_col, 115),
                                     fill_col,
                                     cpos::ui::blend_rgb(0x000000u, fill_col, 70),
                                     cpos::ui::blend_rgb(0xFFFFFFu, fill_col, 120),
                                     250, (h - 4) / 2);
        }
    }
}

int main() {
    cpos::gui::Window win;
    if (!win.create("System Monitor", WIN_W, WIN_H)) return 1;

    cpos::TrueTypeFont ui_font;
    ui_font.load_from_file("1:/cpos/system/fonts/ui.ttf");
    cpos::TrueTypeFont* font = ui_font.valid() ? &ui_font : nullptr;

    cpos::ui::ThemeMode mode = cpos::ui::ThemeMode::Dark;
    cpos::ui::AccentColor accent = cpos::ui::AccentColor::Blue;
    cpos::ui::load_appearance(&mode, &accent);
    cpos::ui::Palette pal = cpos::ui::make_palette(mode, accent);

    int64_t inbox_h = cpos::sys::ipc_inbox_handle();
    uint32_t my_pid = static_cast<uint32_t>(cpos::sys::getpid());

    cpos::sys::CpuStat prev_cpus[MAX_CPUS]{};
    int cpu_cnt = 0;
    uint32_t core_pct[MAX_CPUS]{};
    uint32_t total_cpu_pct10 = 0;
    HistoryRing total_hist{};
    HistoryRing core_hist[MAX_CPUS]{};
    bool have_prev_cpu = false;

    uint64_t prev_proc_ticks[MAX_PROCS]{};
    char prev_proc_name[MAX_PROCS][32]{};
    bool have_prev_proc[MAX_PROCS]{};

    ProcRow rows[MAX_PROCS]{};
    int row_cnt = 0;
    uint32_t total_threads = 0;
    uint64_t ram_total_mb = 0;
    uint64_t ram_used_mb = 0;
    int32_t ram_pct = 0;

    int active_tab = 0;
    int selected_pid = -1;
    int scroll_off = 0;
    char status_msg[64] = "";

    auto sample_system = [&](bool push_history) {
        cpos::sys::CpuStat cur_cpus[MAX_CPUS]{};
        int64_t got_cpus = cpos::sys::cpu_stats(cur_cpus, MAX_CPUS);
        if (got_cpus < 0) got_cpus = 0;
        cpu_cnt = static_cast<int>(got_cpus);

        uint64_t dt_all_total = 0;
        uint64_t dt_all_busy = 0;

        if (have_prev_cpu && push_history) {
            for (int c = 0; c < cpu_cnt; c++) {
                uint64_t dt = (cur_cpus[c].total_ticks >= prev_cpus[c].total_ticks)
                              ? (cur_cpus[c].total_ticks - prev_cpus[c].total_ticks) : 0;
                uint64_t di = (cur_cpus[c].idle_ticks >= prev_cpus[c].idle_ticks)
                              ? (cur_cpus[c].idle_ticks - prev_cpus[c].idle_ticks) : 0;
                if (di > dt) di = dt;
                uint64_t busy = dt - di;
                dt_all_total += dt;
                dt_all_busy += busy;

                uint32_t pct = (dt > 0) ? static_cast<uint32_t>((busy * 100ULL + dt / 2) / dt) : 0;
                if (pct > 100) pct = 100;
                core_pct[c] = pct;
                core_hist[c].push(static_cast<uint8_t>(pct));
            }
            total_cpu_pct10 = (dt_all_total > 0)
                              ? static_cast<uint32_t>((dt_all_busy * 1000ULL + dt_all_total / 2) / dt_all_total)
                              : 0;
            if (total_cpu_pct10 > 1000) total_cpu_pct10 = 1000;
            total_hist.push(static_cast<uint8_t>((total_cpu_pct10 + 5) / 10));
        }

        if (push_history || !have_prev_cpu) {
            for (int c = 0; c < cpu_cnt; c++) prev_cpus[c] = cur_cpus[c];
            have_prev_cpu = (cpu_cnt > 0);
        }

        cpos::sys::MemStats ms{};
        if (cpos::sys::mem_stats(&ms) == 0 && ms.total_ram > 0) {
            uint64_t free_bytes = ms.free_frames * ms.frame_size;
            uint64_t used_bytes = (ms.total_ram > free_bytes) ? (ms.total_ram - free_bytes) : 0;
            ram_total_mb = ms.total_ram / (1024ULL * 1024ULL);
            ram_used_mb = used_bytes / (1024ULL * 1024ULL);
            ram_pct = static_cast<int32_t>((used_bytes * 100ULL) / ms.total_ram);
        }

        cpos::sys::ProcInfo plist[MAX_PROCS]{};
        int64_t pcnt = cpos::sys::proc_list(plist, MAX_PROCS);
        if (pcnt < 0) pcnt = 0;

        bool seen[MAX_PROCS]{};
        total_threads = 0;
        row_cnt = 0;

        for (int64_t i = 0; i < pcnt && row_cnt < MAX_PROCS; i++) {
            const cpos::sys::ProcInfo& p = plist[i];
            total_threads += p.thread_count;

            uint32_t pct10 = 0;
            if (p.pid < MAX_PROCS) {
                seen[p.pid] = true;
                bool same = have_prev_proc[p.pid] && cpos::gui::str_eq(prev_proc_name[p.pid], p.name);
                if (push_history && same && dt_all_total > 0 && p.cpu_ticks >= prev_proc_ticks[p.pid]) {
                    uint64_t dp = p.cpu_ticks - prev_proc_ticks[p.pid];
                    pct10 = static_cast<uint32_t>((dp * 1000ULL + dt_all_total / 2) / dt_all_total);
                    if (pct10 > 1000) pct10 = 1000;
                } else if (!push_history) {
                    for (int r = 0; r < row_cnt; r++) {
                        if (rows[r].pid == p.pid) { pct10 = rows[r].cpu_pct10; break; }
                    }
                }
                if (push_history || !same) {
                    prev_proc_ticks[p.pid] = p.cpu_ticks;
                    cpos::gui::str_copy(prev_proc_name[p.pid], p.name, 32);
                    have_prev_proc[p.pid] = true;
                }
            }

            ProcRow& dst = rows[row_cnt++];
            dst.pid = p.pid;
            dst.parent_pid = p.parent_pid;
            dst.threads = p.thread_count;
            dst.handles = p.handle_count;
            dst.caps = p.caps;
            dst.cpu_pct10 = pct10;
            dst.mem_bytes = p.mem_bytes;
            cpos::gui::str_copy(dst.name, p.name[0] ? p.name : "unknown", sizeof(dst.name));
        }

        if (push_history) {
            for (int pid = 0; pid < MAX_PROCS; pid++) {
                if (!seen[pid]) have_prev_proc[pid] = false;
            }
        }

        bool sel_alive = false;
        for (int i = 0; i < row_cnt; i++) {
            if (static_cast<int>(rows[i].pid) == selected_pid) {
                sel_alive = true;
                break;
            }
        }
        if (!sel_alive) selected_pid = (row_cnt > 0) ? static_cast<int>(rows[0].pid) : -1;

        int max_scroll = imax(0, row_cnt - VISIBLE_ROWS);
        if (scroll_off > max_scroll) scroll_off = max_scroll;
    };

    auto end_selected = [&]() {
        if (selected_pid < 0) return;
        if (selected_pid == 0) {
            cpos::gui::str_copy(status_msg, "Cannot terminate kernel (PID 0).", sizeof(status_msg));
            return;
        }
        if (static_cast<uint32_t>(selected_pid) == my_pid) {
            cpos::sys::exit(0);
        }
        if (cpos::sys::kill(static_cast<uint32_t>(selected_pid), -9) == 0) {
            int p = 0;
            status_msg[0] = '\0';
            str_append(status_msg, p, sizeof(status_msg), "Ended PID ");
            u64_append(status_msg, p, sizeof(status_msg), static_cast<uint64_t>(selected_pid));
            sample_system(false);
        } else {
            cpos::gui::str_copy(status_msg, "Failed to terminate process.", sizeof(status_msg));
        }
    };

    auto render = [&]() {
        auto& cv = win.surface;
        bool dark = (pal.mode == cpos::ui::ThemeMode::Dark);
        cv.clear(pal.win_bg);

        // Top Aero bar with pill tabs and uptime badge
        cv.fill_rect(0, 0, WIN_W, 48, pal.bar_bg);
        cv.fill_rect(0, 47, WIN_W, 1, pal.bar_border);
        cpos::ui::fill_alpha(cv, 0, 0, WIN_W, 1, 0xFFFFFFu, dark ? 24 : 110);

        cpos::ui::draw_button(cv, font, pal, 14, 10, 118, 28, "Processes", false, active_tab == 0);
        cpos::ui::draw_button(cv, font, pal, 140, 10, 128, 28, "Performance", false, active_tab == 1);

        char up_buf[32];
        int up_p = 0;
        up_buf[0] = '\0';
        str_append(up_buf, up_p, sizeof(up_buf), "Uptime ");
        char tbuf[16];
        format_uptime(tbuf, sizeof(tbuf), cpos::sys::uptime_ms());
        str_append(up_buf, up_p, sizeof(up_buf), tbuf);
        int32_t up_w = cpos::ui::measure_label(font, up_buf, 12.5f, 1);
        int32_t pill_w = up_w + 22;
        uint32_t up_bg = dark ? 0x0C1524u : 0xE6EFF8u;
        cpos::ui::draw_aero_pill(cv, WIN_W - pill_w - 14, 11, pill_w, 26, up_bg, up_bg, up_bg, pal.border, 230, 13);
        cpos::ui::draw_label(cv, font, WIN_W - pill_w - 3, 17, up_buf, pal.text_secondary, 12.5f, 1);

        if (active_tab == 0) {
            // Top summary metric cards
            int32_t sy = 58;
            int32_t card_w = (WIN_W - 28 - 24) / 4;
            int32_t card_h = 58;

            char cpu_str[16];
            format_pct10(cpu_str, sizeof(cpu_str), total_cpu_pct10);

            char mem_str[32];
            int mp = 0;
            mem_str[0] = '\0';
            u64_append(mem_str, mp, sizeof(mem_str), ram_used_mb);
            str_append(mem_str, mp, sizeof(mem_str), " / ");
            u64_append(mem_str, mp, sizeof(mem_str), ram_total_mb);
            str_append(mem_str, mp, sizeof(mem_str), " MiB");

            char proc_str[16];
            int pp = 0;
            proc_str[0] = '\0';
            u64_append(proc_str, pp, sizeof(proc_str), static_cast<uint64_t>(row_cnt));

            char thr_str[24];
            int tp = 0;
            thr_str[0] = '\0';
            u64_append(thr_str, tp, sizeof(thr_str), static_cast<uint64_t>(total_threads));
            str_append(thr_str, tp, sizeof(thr_str), " (");
            u64_append(thr_str, tp, sizeof(thr_str), static_cast<uint64_t>(cpu_cnt));
            str_append(thr_str, tp, sizeof(thr_str), " CPUs)");

            const char* titles[4] = { "CPU", "Memory", "Processes", "Threads" };
            const char* vals[4]   = { cpu_str, mem_str, proc_str, thr_str };
            const uint32_t accents[4] = { pal.accent_primary, 0x10B981u, 0xA855F7u, 0xF59E0Bu };

            for (int i = 0; i < 4; i++) {
                int32_t cx = 14 + i * (card_w + 8);
                cpos::ui::draw_card(cv, font, pal, cx, sy, card_w, card_h, nullptr);
                cpos::ui::draw_aero_pill(cv, cx + 10, sy + 10, 4, card_h - 20,
                                         cpos::ui::blend_rgb(0xFFFFFFu, accents[i], 100),
                                         accents[i], accents[i], accents[i], 250, 2);
                cpos::ui::draw_label(cv, font, cx + 22, sy + 9, titles[i], pal.text_secondary, 11.5f, 1);
                cpos::ui::draw_label(cv, font, cx + 22, sy + 28, vals[i], pal.text_primary, 15.5f, 2);
            }

            // Rounded Process Table Card
            int32_t tx = 14;
            int32_t ty = 126;
            int32_t tw = WIN_W - 28;
            int32_t hdr_h = 30;
            int32_t row_h = 28;
            int32_t th = hdr_h + VISIBLE_ROWS * row_h + 6;

            cpos::ui::draw_card(cv, font, pal, tx, ty, tw, th, nullptr);
            cv.fill_rect(tx + 2, ty + hdr_h - 1, tw - 4, 1, pal.border);

            int32_t col_name = tx + 16;
            int32_t col_pid  = tx + 224;
            int32_t col_thr  = tx + 282;
            int32_t col_hnd  = tx + 358;
            int32_t col_mem  = tx + 436;
            int32_t col_cpu  = tx + 544;
            int32_t col_role = tx + 624;

            cpos::ui::draw_label(cv, font, col_name, ty + 8, "Name", pal.text_secondary, 12.5f, 1);
            cpos::ui::draw_label(cv, font, col_pid,  ty + 8, "PID", pal.text_secondary, 12.5f, 1);
            cpos::ui::draw_label(cv, font, col_thr,  ty + 8, "Threads", pal.text_secondary, 12.5f, 1);
            cpos::ui::draw_label(cv, font, col_hnd,  ty + 8, "Handles", pal.text_secondary, 12.5f, 1);
            cpos::ui::draw_label(cv, font, col_mem,  ty + 8, "Memory", pal.text_secondary, 12.5f, 1);
            cpos::ui::draw_label(cv, font, col_cpu,  ty + 8, "CPU", pal.text_secondary, 12.5f, 1);
            cpos::ui::draw_label(cv, font, col_role, ty + 8, "Type", pal.text_secondary, 12.5f, 1);

            for (int r = 0; r < VISIBLE_ROWS; r++) {
                int idx = scroll_off + r;
                if (idx >= row_cnt) break;

                const ProcRow& pr = rows[idx];
                int32_t ry = ty + hdr_h + 2 + r * row_h;
                bool sel = (static_cast<int>(pr.pid) == selected_pid);

                if (sel) {
                    uint32_t bg = pal.row_selected;
                    cpos::ui::draw_aero_pill(cv, tx + 6, ry, tw - 12, row_h - 2,
                                             cpos::ui::blend_rgb(0xFFFFFFu, bg, 45), bg, bg,
                                             pal.accent_primary, 240, 6);
                } else if ((r & 1) == 1) {
                    cpos::ui::fill_alpha(cv, tx + 8, ry, tw - 16, row_h - 2,
                                         dark ? 0xFFFFFFu : 0x000000u, 8);
                }

                uint32_t badge = (pr.pid == 0) ? 0xF59E0Bu
                                 : ((pr.caps & cpos::sys::PROC_CAP_DRIVER) ? 0x10B981u : pal.accent_primary);
                cpos::ui::draw_aero_pill(cv, col_name, ry + 7, 8, 12,
                                         cpos::ui::blend_rgb(0xFFFFFFu, badge, 100), badge, badge, badge, 245, 3);

                uint32_t fg = sel ? (dark ? 0xFFFFFFu : pal.text_primary) : pal.text_primary;
                uint32_t sub = sel ? (dark ? 0xDCEBFFu : pal.text_primary) : pal.text_secondary;

                cpos::ui::draw_label(cv, font, col_name + 16, ry + 5, pr.name, fg, 13.5f, 1);

                char num[16];
                int np = 0; num[0] = '\0';
                u64_append(num, np, sizeof(num), pr.pid);
                cpos::ui::draw_label(cv, font, col_pid, ry + 5, num, sub, 13.0f, 1);

                np = 0; num[0] = '\0';
                u64_append(num, np, sizeof(num), pr.threads);
                cpos::ui::draw_label(cv, font, col_thr, ry + 5, num, sub, 13.0f, 1);

                np = 0; num[0] = '\0';
                u64_append(num, np, sizeof(num), pr.handles);
                cpos::ui::draw_label(cv, font, col_hnd, ry + 5, num, sub, 13.0f, 1);

                char pmem[20];
                format_mem_bytes(pmem, sizeof(pmem), pr.mem_bytes);
                cpos::ui::draw_label(cv, font, col_mem, ry + 5, pmem, fg, 13.0f, 1);

                char pcpu[16];
                format_pct10(pcpu, sizeof(pcpu), pr.cpu_pct10);
                cpos::ui::draw_label(cv, font, col_cpu, ry + 5, pcpu, fg, 13.0f, 1);

                const char* role = (pr.pid == 0) ? "Kernel"
                                   : ((pr.caps & cpos::sys::PROC_CAP_DRIVER) ? "Driver" : "App");
                cpos::ui::draw_label(cv, font, col_role, ry + 5, role, sub, 12.5f, 1);
            }

            // Bottom Aero footer action bar
            int32_t fy = WIN_H - 48;
            cv.fill_rect(0, fy, WIN_W, 48, pal.bar_bg);
            cv.fill_rect(0, fy, WIN_W, 1, pal.bar_border);

            if (status_msg[0]) {
                cpos::ui::draw_label(cv, font, 16, fy + 16, status_msg, pal.text_secondary, 13.0f, 1);
            } else if (selected_pid >= 0) {
                char sel_buf[48];
                int sp = 0;
                sel_buf[0] = '\0';
                str_append(sel_buf, sp, sizeof(sel_buf), "Selected PID ");
                u64_append(sel_buf, sp, sizeof(sel_buf), static_cast<uint64_t>(selected_pid));
                cpos::ui::draw_label(cv, font, 16, fy + 16, sel_buf, pal.text_secondary, 13.0f, 1);
            }

            if (row_cnt > VISIBLE_ROWS) {
                cpos::ui::draw_button(cv, font, pal, WIN_W - 302, fy + 10, 34, 28, "^", false, false);
                cpos::ui::draw_button(cv, font, pal, WIN_W - 262, fy + 10, 34, 28, "v", false, false);
            }

            cpos::ui::draw_button(cv, font, pal, WIN_W - 218, fy + 10, 88, 28, "Refresh", false, false);

            int32_t ex = WIN_W - 120;
            int32_t ey = fy + 10;
            bool can_end = (selected_pid > 0);
            if (can_end) {
                cpos::ui::draw_aero_pill(cv, ex, ey, 106, 28, 0xF87171u, 0xDC2626u, 0x991B1Bu, 0xFECACAu, 245, 6);
                int32_t elw = cpos::ui::measure_label(font, "End Process", 13.5f, 1);
                cpos::ui::draw_shadow_label(cv, font, ex + (106 - elw) / 2, ey + 7, "End Process", 0xFFFFFFu, 13.5f, 1);
            } else {
                cpos::ui::draw_button(cv, font, pal, ex, ey, 106, 28, "End Process", false, false);
            }
        } else {
            // Performance Tab
            int32_t px = 14;
            int32_t py = 58;
            int32_t pw = WIN_W - 28;

            cpos::ui::draw_card(cv, font, pal, px, py, pw, 152, "CPU Utilization (Total)");
            char tot_str[16];
            format_pct10(tot_str, sizeof(tot_str), total_cpu_pct10);
            int32_t tsw = cpos::ui::measure_label(font, tot_str, 16.0f, 2);
            cpos::ui::draw_label(cv, font, px + pw - tsw - 16, py + 9, tot_str, pal.accent_primary, 16.0f, 2);
            draw_history_chart(cv, pal, px + 12, py + 40, pw - 24, 100, total_hist, pal.accent_primary);

            int32_t gy = py + 162;
            int cores_show = imin(cpu_cnt, 8);
            int cols = (cores_show <= 2) ? imax(1, cores_show) : ((cores_show <= 4) ? 2 : 4);
            int rows_grid = (cores_show + cols - 1) / cols;
            int32_t gap = 10;
            int32_t cell_w = (pw - gap * (cols - 1)) / cols;
            int32_t cell_h = (rows_grid == 1) ? 156 : 86;

            static constexpr uint32_t CORE_COLORS[8] = {
                0x3A9EF8u, 0x10B981u, 0xF59E0Bu, 0xA855F7u,
                0x06B6D4u, 0xF43F5Eu, 0x84CC16u, 0xEC4899u
            };

            for (int c = 0; c < cores_show; c++) {
                int r = c / cols;
                int col = c % cols;
                int32_t cx = px + col * (cell_w + gap);
                int32_t cy = gy + r * (cell_h + gap);

                cpos::ui::draw_card(cv, font, pal, cx, cy, cell_w, cell_h, nullptr);

                char clbl[16];
                int cp = 0;
                clbl[0] = '\0';
                str_append(clbl, cp, sizeof(clbl), "CPU ");
                u64_append(clbl, cp, sizeof(clbl), static_cast<uint64_t>(c));
                cpos::ui::draw_label(cv, font, cx + 10, cy + 7, clbl, pal.text_primary, 13.0f, 1);

                char cpct[12];
                int pp = 0;
                cpct[0] = '\0';
                u64_append(cpct, pp, sizeof(cpct), core_pct[c]);
                str_append(cpct, pp, sizeof(cpct), "%");
                int32_t pw_lbl = cpos::ui::measure_label(font, cpct, 13.0f, 1);
                cpos::ui::draw_label(cv, font, cx + cell_w - pw_lbl - 10, cy + 7, cpct, pal.text_secondary, 13.0f, 1);

                draw_history_chart(cv, pal, cx + 8, cy + 27, cell_w - 16, cell_h - 35,
                                   core_hist[c], CORE_COLORS[c & 7]);
            }

            int32_t my = gy + rows_grid * (cell_h + gap) + 4;
            int32_t mh = WIN_H - my - 14;
            if (mh >= 72) {
                cpos::ui::draw_card(cv, font, pal, px, my, pw, mh, "Physical Memory");

                char mstat[64];
                int mp = 0;
                mstat[0] = '\0';
                u64_append(mstat, mp, sizeof(mstat), ram_used_mb);
                str_append(mstat, mp, sizeof(mstat), " MiB used / ");
                u64_append(mstat, mp, sizeof(mstat), ram_total_mb);
                str_append(mstat, mp, sizeof(mstat), " MiB total (");
                u64_append(mstat, mp, sizeof(mstat), static_cast<uint64_t>(ram_pct));
                str_append(mstat, mp, sizeof(mstat), "%)");
                int32_t msw = cpos::ui::measure_label(font, mstat, 12.5f, 1);
                cpos::ui::draw_label(cv, font, px + pw - msw - 16, my + 10, mstat, pal.text_secondary, 12.5f, 1);

                draw_aero_progress(cv, pal, px + 14, my + 44, pw - 28, 18, ram_pct, 0x10B981u);
            }
        }

        win.present();
    };

    sample_system(true);
    uint64_t last_sample_ms = cpos::sys::uptime_ms();
    render();

    for (;;) {
        cpos::sys::IpcMessage msg{};
        bool need_render = false;

        while (cpos::sys::ipc_recv(&msg, false) > 0) {
            if (msg.type == cpos::sys::MSG_WIN_CLOSE && msg.a0 == win.win_id) {
                return 0;
            } else if (msg.type == cpos::sys::MSG_THEME_CHANGED) {
                mode = static_cast<cpos::ui::ThemeMode>(msg.a0);
                accent = static_cast<cpos::ui::AccentColor>(msg.a1);
                pal = cpos::ui::make_palette(mode, accent);
                need_render = true;
            } else if (msg.type == cpos::sys::MSG_MOUSE_EVENT && msg.a3 == 1) {
                int32_t mx = static_cast<int32_t>(msg.a0);
                int32_t my = static_cast<int32_t>(msg.a1);
                status_msg[0] = '\0';

                if (hit(mx, my, 14, 10, 118, 28)) {
                    active_tab = 0;
                    need_render = true;
                } else if (hit(mx, my, 140, 10, 128, 28)) {
                    active_tab = 1;
                    need_render = true;
                } else if (active_tab == 0) {
                    int32_t tx = 14;
                    int32_t ty = 126 + 32;
                    int32_t tw = WIN_W - 28;
                    int32_t row_h = 28;
                    if (hit(mx, my, tx, ty, tw, VISIBLE_ROWS * row_h)) {
                        int r = (my - ty) / row_h;
                        int idx = scroll_off + r;
                        if (idx >= 0 && idx < row_cnt) {
                            selected_pid = static_cast<int>(rows[idx].pid);
                            need_render = true;
                        }
                    }

                    int32_t fy = WIN_H - 48;
                    if (row_cnt > VISIBLE_ROWS && hit(mx, my, WIN_W - 302, fy + 10, 34, 28)) {
                        if (scroll_off > 0) scroll_off--;
                        need_render = true;
                    } else if (row_cnt > VISIBLE_ROWS && hit(mx, my, WIN_W - 262, fy + 10, 34, 28)) {
                        int max_s = imax(0, row_cnt - VISIBLE_ROWS);
                        if (scroll_off < max_s) scroll_off++;
                        need_render = true;
                    } else if (hit(mx, my, WIN_W - 218, fy + 10, 88, 28)) {
                        sample_system(false);
                        need_render = true;
                    } else if (hit(mx, my, WIN_W - 120, fy + 10, 106, 28)) {
                        end_selected();
                        need_render = true;
                    }
                }
            } else if (msg.type == cpos::sys::MSG_KEY_EVENT && msg.a1 == 1) {
                uint32_t sc = static_cast<uint32_t>(msg.a0);
                if (sc == 0x0F) {
                    active_tab = 1 - active_tab;
                    need_render = true;
                } else if (active_tab == 0 && (sc == 0x48 || sc == 0x148)) {
                    for (int i = 1; i < row_cnt; i++) {
                        if (static_cast<int>(rows[i].pid) == selected_pid) {
                            selected_pid = static_cast<int>(rows[i - 1].pid);
                            if (i - 1 < scroll_off) scroll_off = i - 1;
                            need_render = true;
                            break;
                        }
                    }
                } else if (active_tab == 0 && (sc == 0x50 || sc == 0x150)) {
                    for (int i = 0; i < row_cnt - 1; i++) {
                        if (static_cast<int>(rows[i].pid) == selected_pid) {
                            selected_pid = static_cast<int>(rows[i + 1].pid);
                            if (i + 1 >= scroll_off + VISIBLE_ROWS) scroll_off = i + 2 - VISIBLE_ROWS;
                            need_render = true;
                            break;
                        }
                    }
                } else if (active_tab == 0 && (sc == 0x53 || sc == 0x153)) {
                    end_selected();
                    need_render = true;
                }
            }
        }

        uint64_t now_ms = cpos::sys::uptime_ms();
        if (now_ms - last_sample_ms >= 500) {
            last_sample_ms = now_ms;
            sample_system(true);
            need_render = true;
        }

        if (need_render) {
            render();
        }

        if (inbox_h > 0) {
            uint64_t elapsed = cpos::sys::uptime_ms() - last_sample_ms;
            uint64_t wait_ms = (elapsed >= 500) ? 10ULL : (500ULL - elapsed);
            cpos::sys::wait_one(static_cast<uint32_t>(inbox_h), wait_ms);
        } else {
            cpos::sys::yield();
        }
    }
}