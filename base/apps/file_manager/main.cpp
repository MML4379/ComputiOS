#include <cpos.h>
#include <stdint.h>

namespace {
    constexpr int32_t INIT_W = 840;
    constexpr int32_t INIT_H = 540;
    constexpr int32_t NAV_H = 40;
    constexpr int32_t CMD_H = 38;
    constexpr int32_t TOP_H = NAV_H + CMD_H;
    constexpr int32_t COL_HDR_H = 28;
    constexpr int32_t SIDEBAR_W = 200;
    constexpr int32_t STATUS_H = 32;
    constexpr int32_t ROW_H = 30;
    constexpr int32_t DRIVE_CARD_H = 56;
    constexpr int32_t MAX_ENTRIES = 64;
    constexpr int32_t MAX_HIST = 32;

    inline int32_t imin(int32_t a, int32_t b) { return a < b ? a : b; }
    inline int32_t imax(int32_t a, int32_t b) { return a > b ? a : b; }

    bool hit(int32_t mx, int32_t my, int32_t x, int32_t y, int32_t w, int32_t h) {
        return mx >= x && mx < x + w && my >= y && my < y + h;
    }

    struct DriveEntry {
        const char* prefix;
        const char* root_path;
        const char* label;
        bool mounted;
        uint64_t used_bytes;
        uint64_t total_bytes;
        char summary[44];
    };

    DriveEntry g_drives[] = {
        { "1:", "1:/", "ComputiOS (1:/)", false, 0, 0, "Unmounted" },
        { "2:", "2:/", "Data Volume (2:/)", false, 0, 0, "Unmounted" }
    };
    constexpr int DRIVE_COUNT = 2;

    struct Breadcrumb {
        int32_t x;
        int32_t w;
        char label[32];
        char target[128];
    };

    char g_home[128] = "1:/users/michael";
    char g_desktop_dir[128] = "1:/users/michael/desktop";
    char g_docs_dir[128] = "1:/users/michael/documents";
    char g_dl_dir[128] = "1:/users/michael/downloads";

    char g_cwd[128] = "1:/users/michael";
    char g_addr_edit[128] = "";
    bool g_addr_focus = false;
    bool g_show_hidden = false;
    char g_status[160] = "Double-click an item or press Enter to open.";

    char g_hist[MAX_HIST][128] = {};
    int g_hist_len = 0;
    int g_hist_idx = -1;

    cpos::sys::DirEntry* g_raw_ents = nullptr;
    cpos::sys::DirEntry* g_ents = nullptr;
    int32_t g_count = 0;
    int32_t g_selected = -1;
    int32_t g_scroll = 0;
    uint32_t g_new_idx = 1;

    int32_t g_last_click_idx = -1;
    uint64_t g_last_click_ms = 0;

    Breadcrumb g_crumbs[12] = {};
    int g_crumb_count = 0;

    void append_u32(char* buf, int& pos, int max_len, uint32_t v) {
        char tmp[16];
        int len = 0;
        if (v == 0) tmp[len++] = '0';
        else { while (v > 0) { tmp[len++] = static_cast<char>('0' + (v % 10)); v /= 10; } }
        for (int i = len - 1; i >= 0 && pos < max_len - 1; i--) buf[pos++] = tmp[i];
        buf[pos] = '\0';
    }

    void append_str(char* buf, int& pos, int max_len, const char* s) {
        for (int i = 0; s && s[i] && pos < max_len - 1; i++) buf[pos++] = s[i];
        buf[pos] = '\0';
    }

    char to_lower_ch(char c) {
        return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
    }

    int str_cmp_ci(const char* a, const char* b) {
        while (*a && *b) {
            char ca = to_lower_ch(*a), cb = to_lower_ch(*b);
            if (ca != cb) return (ca < cb) ? -1 : 1;
            a++; b++;
        }
        if (*a == *b) return 0;
        return (*a == '\0') ? -1 : 1;
    }

    bool ends_with_ci(const char* s, const char* suf) {
        int sl = cpos::gui::str_len(s), fl = cpos::gui::str_len(suf);
        if (sl < fl) return false;
        for (int i = 0; i < fl; i++) {
            if (to_lower_ch(s[sl - fl + i]) != to_lower_ch(suf[i])) return false;
        }
        return true;
    }

    void format_size_short(uint64_t bytes, char* buf, int& pos, int max_len) {
        if (bytes >= 1024ULL * 1024ULL) {
            uint64_t tenths = (bytes * 10ULL + 512ULL * 1024ULL) / (1024ULL * 1024ULL);
            append_u32(buf, pos, max_len, static_cast<uint32_t>(tenths / 10ULL));
            append_str(buf, pos, max_len, ".");
            append_u32(buf, pos, max_len, static_cast<uint32_t>(tenths % 10ULL));
            append_str(buf, pos, max_len, " MiB");
        } else if (bytes >= 1024ULL) {
            append_u32(buf, pos, max_len, static_cast<uint32_t>((bytes + 512ULL) / 1024ULL));
            append_str(buf, pos, max_len, " KiB");
        } else {
            append_u32(buf, pos, max_len, static_cast<uint32_t>(bytes));
            append_str(buf, pos, max_len, " B");
        }
    }

    const char* file_type_label(const cpos::sys::DirEntry& e) {
        if (e.type == cpos::sys::TYPE_DIR) return "Folder";
        if (ends_with_ci(e.name, ".elf")) return "Application";
        if (ends_with_ci(e.name, ".cmd")) return "Command Script";
        if (ends_with_ci(e.name, ".txt")) return "Text Document";
        if (ends_with_ci(e.name, ".cfg")) return "Config File";
        if (ends_with_ci(e.name, ".bmp")) return "Bitmap Image";
        if (ends_with_ci(e.name, ".ttf")) return "TrueType Font";
        return "File";
    }

    uint32_t file_badge_color(const cpos::sys::DirEntry& e, const cpos::ui::Palette& pal) {
        if (e.type == cpos::sys::TYPE_DIR) return 0xEAB308u;
        if (ends_with_ci(e.name, ".cmd")) return 0x22C55Eu;
        if (ends_with_ci(e.name, ".elf")) return 0xA855F7u;
        if (ends_with_ci(e.name, ".bmp")) return 0x06B6D4u;
        return pal.accent_primary;
    }

    void join_path(const char* base, const char* name, char* out, int max_len) {
        int p = 0;
        for (int i = 0; base[i] && p < max_len - 2; i++) out[p++] = base[i];
        if (p > 0 && out[p - 1] != '/') out[p++] = '/';
        for (int i = 0; name[i] && p < max_len - 1; i++) out[p++] = name[i];
        out[p] = '\0';
    }

    void launch_with_file(const char* handoff_path, const char* target_file, const char* app_elf) {
        int64_t fd = cpos::sys::open(handoff_path,
            cpos::sys::O_WRITE | cpos::sys::O_CREATE | cpos::sys::O_TRUNC);
        if (fd >= 0) {
            cpos::sys::write(static_cast<uint64_t>(fd), target_file,
                static_cast<uint64_t>(cpos::gui::str_len(target_file)));
            cpos::sys::close(static_cast<uint64_t>(fd));
        }
        cpos::sys::spawn(app_elf);
    }

    void refresh_drives() {
        for (int d = 0; d < DRIVE_COUNT; d++) {
            cpos::sys::FsStats st{};
            if (cpos::sys::statfs(g_drives[d].root_path, &st) == 0 && st.total_blocks > 0) {
                g_drives[d].mounted = true;
                g_drives[d].used_bytes = st.used_blocks * st.block_size;
                g_drives[d].total_bytes = st.total_blocks * st.block_size;
                int p = 0;
                uint64_t free_bytes = st.free_blocks * st.block_size;
                format_size_short(free_bytes, g_drives[d].summary, p, sizeof(g_drives[d].summary));
                append_str(g_drives[d].summary, p, sizeof(g_drives[d].summary), " free / ");
                format_size_short(g_drives[d].total_bytes, g_drives[d].summary, p, sizeof(g_drives[d].summary));
            } else {
                g_drives[d].mounted = false;
                g_drives[d].used_bytes = 0;
                g_drives[d].total_bytes = 0;
                cpos::gui::str_copy(g_drives[d].summary, "Unavailable", sizeof(g_drives[d].summary));
            }
        }
    }

    void refresh() {
        refresh_drives();
        int64_t raw_n = cpos::sys::readdir(g_cwd, g_raw_ents, MAX_ENTRIES);
        if (raw_n < 0) raw_n = 0;

        g_count = 0;
        for (int64_t i = 0; i < raw_n; i++) {
            if (!g_show_hidden && g_raw_ents[i].name[0] == '.') continue;
            g_ents[g_count++] = g_raw_ents[i];
        }

        // Sort folders first, then alphabetically (case-insensitive)
        for (int32_t i = 0; i < g_count; i++) {
            for (int32_t j = i + 1; j < g_count; j++) {
                bool di = (g_ents[i].type == cpos::sys::TYPE_DIR);
                bool dj = (g_ents[j].type == cpos::sys::TYPE_DIR);
                bool swap = false;
                if (di != dj) swap = dj;
                else if (str_cmp_ci(g_ents[i].name, g_ents[j].name) > 0) swap = true;
                if (swap) {
                    cpos::sys::DirEntry tmp = g_ents[i];
                    g_ents[i] = g_ents[j];
                    g_ents[j] = tmp;
                }
            }
        }

        if (g_count == 0) {
            g_selected = -1;
            g_scroll = 0;
        } else {
            if (g_selected >= g_count) g_selected = g_count - 1;
            if (g_scroll >= g_count) g_scroll = 0;
        }
    }

    void navigate_to(const char* path, bool record_hist = true) {
        if (!path || !path[0]) return;
        cpos::sys::DirEntry probe[1]{};
        if (cpos::sys::readdir(path, probe, 1) < 0) {
            int p = 0;
            g_status[0] = '\0';
            append_str(g_status, p, sizeof(g_status), "Cannot open folder: ");
            append_str(g_status, p, sizeof(g_status), path);
            return;
        }

        if (record_hist && (g_hist_idx < 0 || !cpos::gui::str_eq(g_hist[g_hist_idx], path))) {
            if (g_hist_idx + 1 >= MAX_HIST) {
                for (int i = 1; i < MAX_HIST; i++) cpos::gui::str_copy(g_hist[i - 1], g_hist[i], 128);
                g_hist_idx = MAX_HIST - 2;
            }
            g_hist_idx++;
            cpos::gui::str_copy(g_hist[g_hist_idx], path, 128);
            g_hist_len = g_hist_idx + 1;
        }

        cpos::gui::str_copy(g_cwd, path, sizeof(g_cwd));
        g_selected = -1;
        g_scroll = 0;
        g_last_click_idx = -1;
        g_addr_focus = false;
        refresh();
        cpos::gui::str_copy(g_status, g_cwd, sizeof(g_status));
    }

    void go_up() {
        int len = cpos::gui::str_len(g_cwd);
        if (len <= 3) return;
        char parent[128] = {};
        cpos::gui::str_copy(parent, g_cwd, sizeof(parent));
        for (int i = len - 1; i >= 3; i--) {
            if (parent[i] == '/') { parent[i] = '\0'; navigate_to(parent); return; }
        }
        parent[3] = '\0';
        navigate_to(parent);
    }

    void go_back() {
        if (g_hist_idx > 0) {
            g_hist_idx--;
            navigate_to(g_hist[g_hist_idx], false);
        }
    }

    void go_forward() {
        if (g_hist_idx + 1 < g_hist_len) {
            g_hist_idx++;
            navigate_to(g_hist[g_hist_idx], false);
        }
    }

    void open_entry(int idx) {
        if (idx < 0 || idx >= g_count) return;
        char full[128] = {};
        join_path(g_cwd, g_ents[idx].name, full, sizeof(full));

        if (g_ents[idx].type == cpos::sys::TYPE_DIR) {
            navigate_to(full);
        } else if (ends_with_ci(g_ents[idx].name, ".elf")) {
            cpos::sys::spawn(full);
            int p = 0; g_status[0] = '\0';
            append_str(g_status, p, sizeof(g_status), "Launched ");
            append_str(g_status, p, sizeof(g_status), g_ents[idx].name);
        } else if (ends_with_ci(g_ents[idx].name, ".cmd")) {
            launch_with_file("1:/cpos/system/launch_cmd.txt", full, "1:/cpos/system/terminal.elf");
            int p = 0; g_status[0] = '\0';
            append_str(g_status, p, sizeof(g_status), "Running script ");
            append_str(g_status, p, sizeof(g_status), g_ents[idx].name);
        } else {
            launch_with_file("1:/cpos/system/launch_edit.txt", full, "1:/cpos/system/editor.elf");
            int p = 0; g_status[0] = '\0';
            append_str(g_status, p, sizeof(g_status), "Opened in Text Editor: ");
            append_str(g_status, p, sizeof(g_status), g_ents[idx].name);
        }
    }

    void edit_selected() {
        if (g_selected < 0 || g_selected >= g_count) return;
        if (g_ents[g_selected].type == cpos::sys::TYPE_DIR) return;
        char full[128] = {};
        join_path(g_cwd, g_ents[g_selected].name, full, sizeof(full));
        launch_with_file("1:/cpos/system/launch_edit.txt", full, "1:/cpos/system/editor.elf");
        int p = 0; g_status[0] = '\0';
        append_str(g_status, p, sizeof(g_status), "Editing ");
        append_str(g_status, p, sizeof(g_status), g_ents[g_selected].name);
    }

    void copy_selected_path() {
        char full[128] = {};
        if (g_selected >= 0 && g_selected < g_count) {
            join_path(g_cwd, g_ents[g_selected].name, full, sizeof(full));
        } else {
            cpos::gui::str_copy(full, g_cwd, sizeof(full));
        }
        cpos::sys::clipboard_set(full, static_cast<uint64_t>(cpos::gui::str_len(full)));
        int p = 0; g_status[0] = '\0';
        append_str(g_status, p, sizeof(g_status), "Copied path: ");
        append_str(g_status, p, sizeof(g_status), full);
    }

    void create_new_folder() {
        char name[32] = {};
        int p = 0;
        append_str(name, p, sizeof(name), "folder_");
        append_u32(name, p, sizeof(name), g_new_idx++);
        char full[128] = {};
        join_path(g_cwd, name, full, sizeof(full));
        if (cpos::sys::mkdir(full) == 0) {
            refresh();
            int q = 0; g_status[0] = '\0';
            append_str(g_status, q, sizeof(g_status), "Created folder: ");
            append_str(g_status, q, sizeof(g_status), name);
        } else {
            cpos::gui::str_copy(g_status, "Could not create folder.", sizeof(g_status));
        }
    }

    void create_new_file() {
        char name[32] = {};
        int p = 0;
        append_str(name, p, sizeof(name), "note_");
        append_u32(name, p, sizeof(name), g_new_idx++);
        append_str(name, p, sizeof(name), ".txt");
        char full[128] = {};
        join_path(g_cwd, name, full, sizeof(full));
        int64_t fd = cpos::sys::open(full, cpos::sys::O_WRITE | cpos::sys::O_CREATE | cpos::sys::O_TRUNC);
        if (fd >= 0) {
            const char* sample = "ComputiOS Note\n";
            cpos::sys::write(static_cast<uint64_t>(fd), sample, static_cast<uint64_t>(cpos::gui::str_len(sample)));
            cpos::sys::close(static_cast<uint64_t>(fd));
            refresh();
            int q = 0; g_status[0] = '\0';
            append_str(g_status, q, sizeof(g_status), "Created file: ");
            append_str(g_status, q, sizeof(g_status), name);
        } else {
            cpos::gui::str_copy(g_status, "Could not create file.", sizeof(g_status));
        }
    }

    void delete_selected() {
        if (g_selected < 0 || g_selected >= g_count) return;
        char removed_name[64] = {};
        cpos::gui::str_copy(removed_name, g_ents[g_selected].name, sizeof(removed_name));
        char full[128] = {};
        join_path(g_cwd, removed_name, full, sizeof(full));
        if (cpos::sys::unlink(full) == 0) {
            int q = 0; g_status[0] = '\0';
            append_str(g_status, q, sizeof(g_status), "Deleted: ");
            append_str(g_status, q, sizeof(g_status), removed_name);
            refresh();
        } else {
            cpos::gui::str_copy(g_status, "Delete failed (non-empty folder or protected).", sizeof(g_status));
        }
    }

    void build_breadcrumbs(cpos::TrueTypeFont* font, int32_t start_x, int32_t max_w) {
        g_crumb_count = 0;
        int len = cpos::gui::str_len(g_cwd);
        if (len < 3) return;

        int32_t cur_x = start_x + 6;
        int32_t limit_x = start_x + max_w - 8;

        auto push_crumb = [&](const char* lbl, const char* tgt) {
            if (g_crumb_count >= 12) return;
            int32_t tw = cpos::ui::measure_label(font, lbl, 13.0f, 1) + 12;
            if (cur_x + tw > limit_x) return;
            Breadcrumb& b = g_crumbs[g_crumb_count++];
            b.x = cur_x;
            b.w = tw;
            cpos::gui::str_copy(b.label, lbl, sizeof(b.label));
            cpos::gui::str_copy(b.target, tgt, sizeof(b.target));
            cur_x += tw + 14;
        };

        // Drive root (e.g. "1:/")
        char root[4] = { g_cwd[0], g_cwd[1], g_cwd[2], '\0' };
        push_crumb(root, root);

        int i = 3;
        while (i < len) {
            while (i < len && g_cwd[i] == '/') i++;
            if (i >= len) break;
            int start = i;
            while (i < len && g_cwd[i] != '/') i++;
            char seg[32] = {};
            int sl = imin(i - start, 31);
            for (int k = 0; k < sl; k++) seg[k] = g_cwd[start + k];
            seg[sl] = '\0';

            char tgt[128] = {};
            int tl = imin(i, 127);
            for (int k = 0; k < tl; k++) tgt[k] = g_cwd[k];
            tgt[tl] = '\0';
            push_crumb(seg, tgt);
        }
    }

    void ensure_selected_visible(int32_t visible_rows) {
        if (g_selected < 0 || visible_rows <= 0) return;
        if (g_selected < g_scroll) g_scroll = g_selected;
        if (g_selected >= g_scroll + visible_rows) g_scroll = g_selected - visible_rows + 1;
        if (g_scroll < 0) g_scroll = 0;
    }

    void render(cpos::gui::Window& win, cpos::TrueTypeFont* font, const cpos::ui::Palette& pal) {
        auto& s = win.surface;
        int32_t w = s.w;
        int32_t h = s.h;
        bool dark = (pal.mode == cpos::ui::ThemeMode::Dark);
        s.clear(pal.win_bg);

        // --- Row 1: Navigation & Breadcrumb Address Bar ---
        s.fill_rect(0, 0, w, NAV_H, pal.bar_bg);
        s.fill_rect(0, NAV_H - 1, w, 1, pal.border);

        cpos::ui::draw_button(s, font, pal, 8, 7, 32, 26, "<", false, false);
        cpos::ui::draw_button(s, font, pal, 44, 7, 32, 26, ">", false, false);
        cpos::ui::draw_button(s, font, pal, 80, 7, 32, 26, "^", false, false);

        int32_t addr_x = 120;
        int32_t addr_w = imax(120, w - 206);
        s.fill_rect(addr_x, 7, addr_w, 26, pal.card_bg);
        s.draw_rect(addr_x, 7, addr_w, 26, g_addr_focus ? pal.accent_primary : pal.border);

        if (g_addr_focus) {
            char disp[132] = {};
            cpos::gui::str_copy(disp, g_addr_edit, sizeof(disp));
            int dl = cpos::gui::str_len(disp);
            if (dl < 130) { disp[dl] = '_'; disp[dl + 1] = '\0'; }
            cpos::ui::draw_label(s, font, addr_x + 8, 13, disp, pal.text_primary, 13.0f, 1);
        } else {
            build_breadcrumbs(font, addr_x, addr_w);
            for (int c = 0; c < g_crumb_count; c++) {
                bool is_last = (c == g_crumb_count - 1);
                if (is_last) {
                    cpos::ui::fill_alpha(s, g_crumbs[c].x, 10, g_crumbs[c].w, 20, pal.accent_primary, 45);
                }
                cpos::ui::draw_label(s, font, g_crumbs[c].x + 6, 13, g_crumbs[c].label,
                                     is_last ? pal.text_primary : pal.text_secondary, 13.0f, 1);
                if (!is_last) {
                    cpos::ui::draw_label(s, font, g_crumbs[c].x + g_crumbs[c].w + 3, 13, ">",
                                         pal.text_secondary, 12.0f, 1);
                }
            }
        }

        cpos::ui::draw_button(s, font, pal, w - 78, 7, 70, 26, "Refresh", false, false);

        // --- Row 2: Action Command Bar ---
        s.fill_rect(0, NAV_H, w, CMD_H, pal.sidebar_bg);
        s.fill_rect(0, TOP_H - 1, w, 1, pal.bar_border);

        bool has_sel = (g_selected >= 0 && g_selected < g_count);
        bool sel_is_file = has_sel && (g_ents[g_selected].type != cpos::sys::TYPE_DIR);

        int32_t cy = NAV_H + 6;
        cpos::ui::draw_button(s, font, pal, 8,   cy, 62, 26, "Open", false, has_sel);
        cpos::ui::draw_button(s, font, pal, 78,  cy, 58, 26, "Edit", false, false);
        cpos::ui::draw_button(s, font, pal, 144, cy, 82, 26, "+ Folder", false, false);
        cpos::ui::draw_button(s, font, pal, 234, cy, 68, 26, "+ File", false, false);
        cpos::ui::draw_button(s, font, pal, 310, cy, 90, 26, "Copy Path", false, false);

        // Delete button (danger accent when an item is selected)
        int32_t del_x = 408;
        s.fill_rect(del_x, cy, 70, 26, has_sel ? pal.danger : pal.card_bg);
        s.draw_rect(del_x, cy, 70, 26, has_sel ? 0xFF9898u : pal.border);
        int32_t dlw = cpos::ui::measure_label(font, "Delete", 13.5f, 1);
        cpos::ui::draw_label(s, font, del_x + (70 - dlw) / 2, cy + 6,
                             "Delete", has_sel ? 0xFFFFFFu : pal.text_secondary, 13.5f, 1);

        // Right-aligned Hidden files toggle
        cpos::ui::draw_button(s, font, pal, w - 102, cy, 94, 26,
                              g_show_hidden ? "Hidden: On" : "Hidden: Off", false, g_show_hidden);
        (void)sel_is_file;

        // --- Left Sidebar: Quick Access + This PC ---
        int32_t body_h = h - TOP_H - STATUS_H;
        s.fill_rect(0, TOP_H, SIDEBAR_W, body_h, pal.sidebar_bg);
        s.fill_rect(SIDEBAR_W, TOP_H, 1, body_h, pal.border);

        int32_t sy = TOP_H + 10;
        cpos::ui::draw_label(s, font, 14, sy, "QUICK ACCESS", pal.text_secondary, 11.5f, 1);
        sy += 20;

        struct QuickLink { const char* name; const char* path; };
        QuickLink links[6] = {
            { "Desktop",   g_desktop_dir },
            { "Documents", g_docs_dir },
            { "Downloads", g_dl_dir },
            { "Home",      g_home },
            { "Apps",      "1:/apps" },
            { "System",    "1:/cpos/system" }
        };
        for (int q = 0; q < 6; q++) {
            bool active = cpos::gui::str_eq(g_cwd, links[q].path);
            if (active) {
                s.fill_rect(8, sy, SIDEBAR_W - 16, 26, pal.row_selected);
                s.fill_rect(8, sy, 3, 26, pal.accent_primary);
            }
            cpos::ui::draw_label(s, font, 20, sy + 6, links[q].name,
                                 active ? pal.text_primary : pal.text_secondary, 13.5f, 1);
            sy += 28;
        }

        sy += 8;
        s.fill_rect(12, sy, SIDEBAR_W - 24, 1, pal.border);
        sy += 10;
        cpos::ui::draw_label(s, font, 14, sy, "THIS PC", pal.text_secondary, 11.5f, 1);
        sy += 20;

        for (int d = 0; d < DRIVE_COUNT; d++) {
            bool active_drv = (g_cwd[0] == g_drives[d].prefix[0]);
            if (active_drv) {
                s.fill_rect(8, sy, SIDEBAR_W - 16, 50, pal.row_selected);
                s.fill_rect(8, sy, 3, 50, pal.accent_primary);
            }
            cpos::ui::draw_label(s, font, 16, sy + 5, g_drives[d].label, pal.text_primary, 13.0f, 1);

            int32_t bar_x = 16, bar_y = sy + 23, bar_w = SIDEBAR_W - 32, bar_h = 8;
            s.fill_rect(bar_x, bar_y, bar_w, bar_h, pal.card_bg);
            s.draw_rect(bar_x, bar_y, bar_w, bar_h, pal.border);
            if (g_drives[d].mounted && g_drives[d].total_bytes > 0) {
                int32_t fw = static_cast<int32_t>((g_drives[d].used_bytes * static_cast<uint64_t>(bar_w - 2)) / g_drives[d].total_bytes);
                if (fw < 1 && g_drives[d].used_bytes > 0) fw = 1;
                if (fw > bar_w - 2) fw = bar_w - 2;
                bool near_full = (g_drives[d].used_bytes * 10ULL >= g_drives[d].total_bytes * 9ULL);
                s.fill_rect(bar_x + 1, bar_y + 1, fw, bar_h - 2, near_full ? pal.danger : pal.accent_primary);
            }
            cpos::ui::draw_label(s, font, 16, sy + 34, g_drives[d].summary, pal.text_secondary, 11.0f, 1);
            sy += DRIVE_CARD_H;
        }

        // --- Main Explorer Table Pane ---
        int32_t pane_x = SIDEBAR_W + 1;
        int32_t pane_w = w - pane_x;

        // Column header strip
        s.fill_rect(pane_x, TOP_H, pane_w, COL_HDR_H, pal.card_bg);
        s.fill_rect(pane_x, TOP_H + COL_HDR_H - 1, pane_w, 1, pal.border);

        int32_t col_name = pane_x + 36;
        int32_t col_type = pane_x + imax(220, pane_w - 210);
        int32_t col_size = pane_x + imax(320, pane_w - 92);

        cpos::ui::draw_label(s, font, col_name, TOP_H + 7, "Name", pal.text_secondary, 12.5f, 1);
        cpos::ui::draw_label(s, font, col_type, TOP_H + 7, "Type", pal.text_secondary, 12.5f, 1);
        cpos::ui::draw_label(s, font, col_size, TOP_H + 7, "Size", pal.text_secondary, 12.5f, 1);

        int32_t list_y0 = TOP_H + COL_HDR_H + 4;
        int32_t list_h = h - STATUS_H - list_y0 - 4;
        int32_t visible_rows = imax(1, list_h / ROW_H);
        int32_t max_scroll = imax(0, g_count - visible_rows);
        if (g_scroll > max_scroll) g_scroll = max_scroll;

        if (g_count == 0) {
            cpos::ui::draw_label(s, font, pane_x + 24, list_y0 + 18,
                                 "This folder is empty.", pal.text_secondary, 14.0f, 1);
        } else {
            int32_t row_w = pane_w - ((g_count > visible_rows) ? 20 : 12);
            for (int32_t r = 0; r < visible_rows; r++) {
                int32_t idx = g_scroll + r;
                if (idx >= g_count) break;

                int32_t ry = list_y0 + r * ROW_H;
                bool sel = (idx == g_selected);

                if (sel) {
                    s.fill_rect(pane_x + 6, ry, row_w, ROW_H - 2, pal.row_selected);
                    s.draw_rect(pane_x + 6, ry, row_w, ROW_H - 2, pal.accent_primary);
                } else if ((r & 1) == 1) {
                    cpos::ui::fill_alpha(s, pane_x + 6, ry, row_w, ROW_H - 2,
                                         dark ? 0xFFFFFFu : 0x000000u, 8);
                }

                uint32_t badge = file_badge_color(g_ents[idx], pal);
                s.fill_rect(pane_x + 14, ry + 7, 14, 14, badge);
                s.draw_rect(pane_x + 14, ry + 7, 14, 14, dark ? 0x0A1018u : 0xFFFFFFu);

                uint32_t fg = sel ? (dark ? 0xFFFFFFu : pal.text_primary) : pal.text_primary;
                uint32_t sub = sel ? (dark ? 0xDCEBFFu : pal.text_primary) : pal.text_secondary;

                cpos::ui::draw_label(s, font, col_name, ry + 6, g_ents[idx].name, fg, 14.0f, 1);
                cpos::ui::draw_label(s, font, col_type, ry + 7, file_type_label(g_ents[idx]), sub, 12.5f, 1);

                if (g_ents[idx].type != cpos::sys::TYPE_DIR) {
                    char sz[24] = {};
                    int sp = 0;
                    format_size_short(g_ents[idx].size, sz, sp, sizeof(sz));
                    cpos::ui::draw_label(s, font, col_size, ry + 7, sz, sub, 12.5f, 1);
                }
            }

            // Simple scrollbar when items overflow
            if (g_count > visible_rows) {
                int32_t sbx = w - 11;
                int32_t sby = list_y0;
                int32_t sbh = visible_rows * ROW_H - 2;
                s.fill_rect(sbx, sby, 6, sbh, pal.card_bg);
                int32_t thumb_h = imax(24, (sbh * visible_rows) / g_count);
                int32_t thumb_y = sby + ((sbh - thumb_h) * g_scroll) / imax(1, max_scroll);
                s.fill_rect(sbx, thumb_y, 6, thumb_h, pal.accent_primary);
            }
        }

        // --- Bottom Status Bar ---
        int32_t st_y = h - STATUS_H;
        s.fill_rect(0, st_y, w, STATUS_H, pal.bar_bg);
        s.fill_rect(0, st_y, w, 1, pal.bar_border);

        char count_str[32] = {};
        int cp = 0;
        append_u32(count_str, cp, sizeof(count_str), static_cast<uint32_t>(g_count));
        append_str(count_str, cp, sizeof(count_str), (g_count == 1) ? " item" : " items");
        cpos::ui::draw_label(s, font, 14, st_y + 9, count_str, pal.text_secondary, 12.5f, 1);
        s.fill_rect(96, st_y + 7, 1, STATUS_H - 14, pal.border);
        cpos::ui::draw_label(s, font, 108, st_y + 9, g_status, pal.text_primary, 12.5f, 1);

        win.present();
    }
}

int main() {
    g_raw_ents = static_cast<cpos::sys::DirEntry*>(cpos::sys::mmap(MAX_ENTRIES * sizeof(cpos::sys::DirEntry)));
    g_ents = static_cast<cpos::sys::DirEntry*>(cpos::sys::mmap(MAX_ENTRIES * sizeof(cpos::sys::DirEntry)));
    if (!g_raw_ents || !g_ents) return 1;

    cpos::gui::Window win;
    if (!win.create("File Manager", INIT_W, INIT_H)) return 1;

    cpos::TrueTypeFont ui_font;
    ui_font.load_from_file("1:/cpos/system/fonts/ui.ttf");
    cpos::TrueTypeFont* font = ui_font.valid() ? &ui_font : nullptr;

    cpos::ui::ThemeMode mode = cpos::ui::ThemeMode::Dark;
    cpos::ui::AccentColor accent = cpos::ui::AccentColor::Blue;
    cpos::ui::load_appearance(&mode, &accent);
    cpos::ui::Palette pal = cpos::ui::make_palette(mode, accent);

    cpos::gui::get_user_home(g_home, sizeof(g_home));
    join_path(g_home, "desktop", g_desktop_dir, sizeof(g_desktop_dir));
    join_path(g_home, "documents", g_docs_dir, sizeof(g_docs_dir));
    join_path(g_home, "downloads", g_dl_dir, sizeof(g_dl_dir));

    char start_dir[128] = {};
    cpos::gui::str_copy(start_dir, g_home, sizeof(start_dir));
    {
        int64_t lfd = cpos::sys::open("1:/cpos/system/launch_fm.txt", cpos::sys::O_READ);
        if (lfd >= 0) {
            char lbuf[128] = {};
            int64_t ln = cpos::sys::read(static_cast<uint64_t>(lfd), lbuf, sizeof(lbuf) - 1);
            cpos::sys::close(static_cast<uint64_t>(lfd));
            cpos::sys::unlink("1:/cpos/system/launch_fm.txt");
            while (ln > 0 && (lbuf[ln - 1] == '\n' || lbuf[ln - 1] == '\r')) ln--;
            if (ln > 0) { lbuf[ln] = '\0'; cpos::gui::str_copy(start_dir, lbuf, sizeof(start_dir)); }
        }
    }

    navigate_to(start_dir);
    render(win, font, pal);

    bool shift = false;
    cpos::sys::IpcMessage msg{};
    while (cpos::sys::ipc_recv(&msg, true) > 0) {
        if (msg.type == cpos::sys::MSG_WIN_CLOSE) break;

        if (msg.type == cpos::sys::MSG_THEME_CHANGED) {
            mode = static_cast<cpos::ui::ThemeMode>(msg.a0);
            accent = static_cast<cpos::ui::AccentColor>(msg.a1);
            pal = cpos::ui::make_palette(mode, accent);
            render(win, font, pal);
            continue;
        }

        if (msg.type == cpos::sys::MSG_WIN_RESIZE && msg.a0 == win.win_id) {
            if (win.resize(static_cast<int32_t>(msg.a1), static_cast<int32_t>(msg.a2))) {
                render(win, font, pal);
            }
            continue;
        }

        int32_t w = win.surface.w;
        int32_t h = win.surface.h;
        int32_t list_y0 = TOP_H + COL_HDR_H + 4;
        int32_t visible_rows = imax(1, (h - STATUS_H - list_y0 - 4) / ROW_H);

        if (msg.type == cpos::sys::MSG_KEY_EVENT) {
            uint32_t code = static_cast<uint32_t>(msg.a0);
            bool pressed = (msg.a1 != 0);
            if (code == 0x2A || code == 0x36) { shift = pressed; continue; }
            if (!pressed) continue;

            if (g_addr_focus) {
                if (code == 0x01) {
                    g_addr_focus = false;
                } else {
                    char ch = cpos::gui::scancode_to_ascii(code, shift);
                    int len = cpos::gui::str_len(g_addr_edit);
                    if (ch == '\b') {
                        if (len > 0) g_addr_edit[len - 1] = '\0';
                    } else if (ch == '\n') {
                        g_addr_focus = false;
                        navigate_to(g_addr_edit);
                    } else if (ch >= 32 && ch < 127 && len < 126) {
                        g_addr_edit[len] = ch;
                        g_addr_edit[len + 1] = '\0';
                    }
                }
                render(win, font, pal);
                continue;
            }

            if (code == 0x48 || code == 0x148) { // Up
                if (g_count > 0) {
                    g_selected = (g_selected <= 0) ? 0 : (g_selected - 1);
                    ensure_selected_visible(visible_rows);
                    render(win, font, pal);
                }
            } else if (code == 0x50 || code == 0x150) { // Down
                if (g_count > 0) {
                    g_selected = (g_selected < 0) ? 0 : imin(g_count - 1, g_selected + 1);
                    ensure_selected_visible(visible_rows);
                    render(win, font, pal);
                }
            } else if (code == 0x49 || code == 0x149) { // PageUp
                g_scroll = imax(0, g_scroll - visible_rows);
                render(win, font, pal);
            } else if (code == 0x51 || code == 0x151) { // PageDown
                g_scroll = imin(imax(0, g_count - visible_rows), g_scroll + visible_rows);
                render(win, font, pal);
            } else if (code == 0x1C || code == 0x11C) { // Enter
                if (g_selected >= 0 && g_selected < g_count) {
                    open_entry(g_selected);
                    render(win, font, pal);
                }
            } else if (code == 0x0E) { // Backspace
                go_up();
                render(win, font, pal);
            } else if (code == 0x53 || code == 0x153) { // Delete
                delete_selected();
                render(win, font, pal);
            } else if (code == 0x3F) { // F5 Refresh
                refresh();
                render(win, font, pal);
            }
            continue;
        }

        if (msg.type == cpos::sys::MSG_MOUSE_EVENT && msg.a3 == 1) {
            int32_t lx = static_cast<int32_t>(msg.a0);
            int32_t ly = static_cast<int32_t>(msg.a1);

            // Row 1: Nav + Breadcrumbs + Refresh
            if (ly < NAV_H) {
                g_addr_focus = false;
                int32_t addr_x = 120;
                int32_t addr_w = imax(120, w - 206);
                if (hit(lx, ly, 8, 7, 32, 26)) {
                    go_back();
                } else if (hit(lx, ly, 44, 7, 32, 26)) {
                    go_forward();
                } else if (hit(lx, ly, 80, 7, 32, 26)) {
                    go_up();
                } else if (hit(lx, ly, w - 78, 7, 70, 26)) {
                    refresh();
                } else if (hit(lx, ly, addr_x, 7, addr_w, 26)) {
                    bool clicked_crumb = false;
                    for (int c = 0; c < g_crumb_count; c++) {
                        if (lx >= g_crumbs[c].x && lx < g_crumbs[c].x + g_crumbs[c].w) {
                            navigate_to(g_crumbs[c].target);
                            clicked_crumb = true;
                            break;
                        }
                    }
                    if (!clicked_crumb) {
                        g_addr_focus = true;
                        cpos::gui::str_copy(g_addr_edit, g_cwd, sizeof(g_addr_edit));
                    }
                }
                render(win, font, pal);
                continue;
            }

            // Row 2: Command Bar
            if (ly < TOP_H) {
                g_addr_focus = false;
                int32_t cy = NAV_H + 6;
                if (hit(lx, ly, 8, cy, 62, 26)) open_entry(g_selected);
                else if (hit(lx, ly, 78, cy, 58, 26)) edit_selected();
                else if (hit(lx, ly, 144, cy, 82, 26)) create_new_folder();
                else if (hit(lx, ly, 234, cy, 68, 26)) create_new_file();
                else if (hit(lx, ly, 310, cy, 90, 26)) copy_selected_path();
                else if (hit(lx, ly, 408, cy, 70, 26)) delete_selected();
                else if (hit(lx, ly, w - 102, cy, 94, 26)) {
                    g_show_hidden = !g_show_hidden;
                    refresh();
                }
                render(win, font, pal);
                continue;
            }

            g_addr_focus = false;

            // Left Sidebar
            if (lx < SIDEBAR_W && ly < h - STATUS_H) {
                const char* qpaths[6] = {
                    g_desktop_dir, g_docs_dir, g_dl_dir, g_home, "1:/apps", "1:/cpos/system"
                };
                int32_t qy0 = TOP_H + 30;
                for (int q = 0; q < 6; q++) {
                    if (ly >= qy0 + q * 28 && ly < qy0 + q * 28 + 26) {
                        navigate_to(qpaths[q]);
                        render(win, font, pal);
                        goto done_mouse;
                    }
                }
                int32_t dy0 = qy0 + 6 * 28 + 38;
                for (int d = 0; d < DRIVE_COUNT; d++) {
                    if (ly >= dy0 + d * DRIVE_CARD_H && ly < dy0 + d * DRIVE_CARD_H + 50) {
                        navigate_to(g_drives[d].root_path);
                        render(win, font, pal);
                        goto done_mouse;
                    }
                }
            } else if (lx > SIDEBAR_W && ly >= list_y0 && ly < h - STATUS_H) {
                // Scrollbar click
                if (g_count > visible_rows && lx >= w - 16) {
                    int32_t mid = list_y0 + (visible_rows * ROW_H) / 2;
                    if (ly < mid) g_scroll = imax(0, g_scroll - visible_rows / 2);
                    else g_scroll = imin(g_count - visible_rows, g_scroll + visible_rows / 2);
                    render(win, font, pal);
                    continue;
                }

                int32_t row = (ly - list_y0) / ROW_H;
                int32_t idx = g_scroll + row;
                if (idx >= 0 && idx < g_count) {
                    uint64_t now = cpos::sys::uptime_ms();
                    if (idx == g_last_click_idx && (now - g_last_click_ms) < 450ULL) {
                        g_last_click_idx = -1;
                        open_entry(idx);
                    } else {
                        g_selected = idx;
                        g_last_click_idx = idx;
                        g_last_click_ms = now;
                        int p = 0; g_status[0] = '\0';
                        append_str(g_status, p, sizeof(g_status), g_ents[idx].name);
                        append_str(g_status, p, sizeof(g_status), "  |  ");
                        append_str(g_status, p, sizeof(g_status), file_type_label(g_ents[idx]));
                        if (g_ents[idx].type != cpos::sys::TYPE_DIR) {
                            append_str(g_status, p, sizeof(g_status), "  |  ");
                            format_size_short(g_ents[idx].size, g_status, p, sizeof(g_status));
                        }
                    }
                    render(win, font, pal);
                } else {
                    g_selected = -1;
                    g_last_click_idx = -1;
                    render(win, font, pal);
                }
            }
            done_mouse:;
        }
    }
    return 0;
}