#include <cpos.h>
#include <stdint.h>

namespace {
    constexpr int32_t WIN_W = 640;
    constexpr int32_t WIN_H = 420;
    constexpr int32_t TOOLBAR_H = 40;
    constexpr int32_t SIDEBAR_W = 164;
    constexpr int32_t STATUS_H = 46;
    constexpr int32_t ROW_H = 28;
    constexpr int32_t DRIVE_CARD_H = 54;
    constexpr int32_t MAX_ENTRIES = 32;

    struct DriveEntry {
        const char* prefix;
        const char* root_path;
        const char* label;
        bool mounted;
        uint64_t used_bytes;
        uint64_t total_bytes;
        char summary[40];
    };

    DriveEntry g_drives[] = {
        { "1:", "1:/", "ComputiOS", false, 0, 0, "Unmounted" },
        { "2:", "2:/", "New Volume (2:/)",   false, 0, 0, "Unmounted" }
    };
    constexpr int DRIVE_COUNT = 2;

    char g_cwd[128]            = "1:/users/michael";
    char g_home[128]           = "1:/users/michael";
    char g_preview[160]        = "Select an item, or click again to open.";
    cpos::sys::DirEntry* g_ents = nullptr;
    int64_t g_count            = 0;
    int32_t g_selected         = 0;
    uint32_t g_new_idx         = 1;

    void append_u32(char* buf, int& pos, int max_len, uint32_t v) {
        char tmp[16];
        int len = 0;
        if (v == 0) tmp[len++] = '0';
        else { while (v > 0) { tmp[len++] = (char)('0' + (v % 10)); v /= 10; } }
        for (int i = len - 1; i >= 0 && pos < max_len - 1; i--) buf[pos++] = tmp[i];
        buf[pos] = '\0';
    }

    void append_str(char* buf, int& pos, int max_len, const char* s) {
        for (int i = 0; s[i] && pos < max_len - 1; i++) buf[pos++] = s[i];
        buf[pos] = '\0';
    }

    void format_size_short(uint64_t bytes, char* buf, int& pos, int max_len) {
        if (bytes >= 1024ULL * 1024ULL) {
            uint64_t mib = bytes / (1024ULL * 1024ULL);
            append_u32(buf, pos, max_len, (uint32_t)mib);
            append_str(buf, pos, max_len, " MiB");
        } else if (bytes >= 1024ULL) {
            uint64_t kib = bytes / 1024ULL;
            append_u32(buf, pos, max_len, (uint32_t)kib);
            append_str(buf, pos, max_len, " KiB");
        } else {
            append_u32(buf, pos, max_len, (uint32_t)bytes);
            append_str(buf, pos, max_len, " B");
        }
    }

    void refresh_drives() {
        for (int d = 0; d < DRIVE_COUNT; d++) {
            cpos::sys::FsStats st{};
            if (cpos::sys::statfs(g_drives[d].root_path, &st) == 0 && st.total_blocks > 0) {
                g_drives[d].mounted     = true;
                g_drives[d].used_bytes  = st.used_blocks * st.block_size;
                g_drives[d].total_bytes = st.total_blocks * st.block_size;

                int p = 0;
                uint64_t free_bytes = st.free_blocks * st.block_size;
                format_size_short(free_bytes, g_drives[d].summary, p, sizeof(g_drives[d].summary));
                append_str(g_drives[d].summary, p, sizeof(g_drives[d].summary), " free / ");
                format_size_short(g_drives[d].total_bytes, g_drives[d].summary, p, sizeof(g_drives[d].summary));
            } else {
                g_drives[d].mounted    = false;
                g_drives[d].used_bytes = 0;
                g_drives[d].total_bytes = 0;
                if (d == 0) {
                    cpos::gui::str_copy(g_drives[d].summary, "Unmounted", sizeof(g_drives[d].summary));
                } else {
                    cpos::gui::str_copy(g_drives[d].summary, "RAW / System", sizeof(g_drives[d].summary));
                }
            }
        }
    }

    bool ends_with(const char* s, const char* suf) {
        int sl = cpos::gui::str_len(s), fl = cpos::gui::str_len(suf);
        if (sl < fl) return false;
        for (int i = 0; i < fl; i++) {
            if (s[sl - fl + i] != suf[i]) return false;
        }
        return true;
    }

    bool ends_with_ci(const char* s, const char* suf) {
        int sl = cpos::gui::str_len(s), fl = cpos::gui::str_len(suf);
        if (sl < fl) return false;
        for (int i = 0; i < fl; i++) {
            char a = s[sl - fl + i], b = suf[i];
            if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
            if (a != b) return false;
        }
        return true;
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

    
    void join_path(const char* base, const char* name, char* out, int max_len) {
        int p = 0;
        for (int i = 0; base[i] && p < max_len - 2; i++) out[p++] = base[i];
        if (p > 0 && out[p - 1] != '/') out[p++] = '/';
        for (int i = 0; name[i] && p < max_len - 1; i++) out[p++] = name[i];
        out[p] = '\0';
    }

    void edit_selected() {
        if (g_selected < 0 || g_selected >= g_count) return;
        if (g_ents[g_selected].type == cpos::sys::TYPE_DIR) return;
        char full[128] = {};
        join_path(g_cwd, g_ents[g_selected].name, full, sizeof(full));
        launch_with_file("1:/cpos/system/launch_edit.txt", full, "1:/cpos/system/editor.elf");
        cpos::gui::str_copy(g_preview, "Opened in Text Editor: ", sizeof(g_preview));
        int p = cpos::gui::str_len(g_preview);
        append_str(g_preview, p, sizeof(g_preview), g_ents[g_selected].name);
    }

    void go_up() {
        int len = cpos::gui::str_len(g_cwd);
        if (len <= 3) return;
        for (int i = len - 1; i >= 3; i--) {
            if (g_cwd[i] == '/') {
                g_cwd[i] = '\0';
                return;
            }
        }
        g_cwd[3] = '\0';
    }

    void refresh() {
        refresh_drives();
        g_count = cpos::sys::readdir(g_cwd, g_ents, MAX_ENTRIES);
        if (g_count < 0) g_count = 0;
        if (g_count == 0) g_selected = -1;
        else if (g_selected < 0 || g_selected >= g_count) g_selected = 0;
    }

    void open_entry(int idx) {
        if (idx < 0 || idx >= g_count) return;
        char full[128] = {};
        join_path(g_cwd, g_ents[idx].name, full, sizeof(full));

        if (g_ents[idx].type == cpos::sys::TYPE_DIR) {
            cpos::gui::str_copy(g_cwd, full, sizeof(g_cwd));
            g_selected = 0;
            refresh();
            cpos::gui::str_copy(g_preview, g_cwd, sizeof(g_preview));
        } else if (ends_with_ci(g_ents[idx].name, ".elf")) {
            cpos::sys::spawn(full);
            cpos::gui::str_copy(g_preview, "Launched executable: ", sizeof(g_preview));
            int p = cpos::gui::str_len(g_preview);
            append_str(g_preview, p, sizeof(g_preview), g_ents[idx].name);
        } else if (ends_with_ci(g_ents[idx].name, ".cmd")) {
            launch_with_file("1:/cpos/system/launch_cmd.txt", full, "1:/cpos/system/terminal.elf");
            cpos::gui::str_copy(g_preview, "Running script in Terminal: ", sizeof(g_preview));
            int p = cpos::gui::str_len(g_preview);
            append_str(g_preview, p, sizeof(g_preview), g_ents[idx].name);
        } else {
            launch_with_file("1:/cpos/system/launch_edit.txt", full, "1:/cpos/system/editor.elf");
            cpos::gui::str_copy(g_preview, "Opened in Text Editor: ", sizeof(g_preview));
            int p = cpos::gui::str_len(g_preview);
            append_str(g_preview, p, sizeof(g_preview), g_ents[idx].name);
        }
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
            cpos::gui::str_copy(g_preview, "Created folder: ", sizeof(g_preview));
            int q = cpos::gui::str_len(g_preview);
            append_str(g_preview, q, sizeof(g_preview), name);
        } else {
            cpos::gui::str_copy(g_preview, "Could not create folder.", sizeof(g_preview));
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
            const char* sample = "ComputiOS Note\nCreated in File Manager.\n";
            cpos::sys::write((int)fd, sample, (uint64_t)cpos::gui::str_len(sample));
            cpos::sys::close((int)fd);
            refresh();
            cpos::gui::str_copy(g_preview, "Created file: ", sizeof(g_preview));
            int q = cpos::gui::str_len(g_preview);
            append_str(g_preview, q, sizeof(g_preview), name);
        } else {
            cpos::gui::str_copy(g_preview, "Could not create file.", sizeof(g_preview));
        }
    }

    void delete_selected() {
        if (g_selected < 0 || g_selected >= g_count) return;
        char removed_name[64] = {};
        cpos::gui::str_copy(removed_name, g_ents[g_selected].name, sizeof(removed_name));

        char full[128] = {};
        join_path(g_cwd, removed_name, full, sizeof(full));
        if (cpos::sys::unlink(full) == 0) {
            cpos::gui::str_copy(g_preview, "Deleted: ", sizeof(g_preview));
            int q = cpos::gui::str_len(g_preview);
            append_str(g_preview, q, sizeof(g_preview), removed_name);
            refresh();
        } else {
            cpos::gui::str_copy(g_preview, "Delete failed (non-empty dir or protected).", sizeof(g_preview));
        }
    }

    void render(cpos::gui::Window& win, cpos::TrueTypeFont* font, const cpos::ui::Palette& pal) {
        auto& s = win.surface;
        s.clear(pal.win_bg);

        // Top toolbar
        s.fill_rect(0, 0, WIN_W, TOOLBAR_H, pal.bar_bg);
        s.fill_rect(0, TOOLBAR_H - 1, WIN_W, 1, pal.bar_border);

        cpos::ui::draw_button(s, font, pal, 8, 7, 42, 26, "Up", false, false);
        cpos::ui::draw_button(s, font, pal, 56, 7, 50, 26, "Open", false, false);
        cpos::ui::draw_button(s, font, pal, 112, 7, 46, 26, "Edit", false, false);
        cpos::ui::draw_button(s, font, pal, 164, 7, 68, 26, "+ Folder", false, false);
        cpos::ui::draw_button(s, font, pal, 238, 7, 56, 26, "+ File", false, false);
        cpos::ui::draw_button(s, font, pal, 300, 7, 56, 26, "Delete", false, false);

        s.fill_rect(364, 7, WIN_W - 372, 26, pal.card_bg);
        s.draw_rect(364, 7, WIN_W - 372, 26, pal.border);
        cpos::ui::draw_label(s, font, 372, 13, g_cwd, pal.text_primary, 13.0f, 1);

        s.fill_rect(338, 7, WIN_W - 346, 26, pal.card_bg);
        s.draw_rect(338, 7, WIN_W - 346, 26, pal.border);
        cpos::ui::draw_label(s, font, 346, 13, g_cwd, pal.text_primary, 13.0f, 1);

        // Left sidebar: Computer (Drives + Capacity Meters) & Quick Access
        int32_t body_h = WIN_H - TOOLBAR_H - STATUS_H;
        s.fill_rect(0, TOOLBAR_H, SIDEBAR_W, body_h, pal.sidebar_bg);
        s.fill_rect(SIDEBAR_W, TOOLBAR_H, 1, body_h, pal.border);

        cpos::ui::draw_label(s, font, 12, TOOLBAR_H + 10, "COMPUTER", pal.text_secondary, 12.0f, 1);
        int32_t sy = TOOLBAR_H + 28;
        for (int d = 0; d < DRIVE_COUNT; d++) {
            bool active_drv = (g_cwd[0] == g_drives[d].prefix[0]);
            s.fill_rect(6, sy, SIDEBAR_W - 12, 48, active_drv ? pal.row_selected : pal.sidebar_bg);
            if (active_drv) s.fill_rect(6, sy, 3, 48, pal.accent_primary);

            cpos::ui::draw_label(s, font, 14, sy + 4, g_drives[d].label, pal.text_primary, 13.0f, 1);

            // Windows 7-style capacity meter bar
            int32_t bar_x = 14, bar_y = sy + 21, bar_w = SIDEBAR_W - 28, bar_h = 8;
            s.fill_rect(bar_x, bar_y, bar_w, bar_h, pal.card_bg);
            s.draw_rect(bar_x, bar_y, bar_w, bar_h, pal.border);

            if (g_drives[d].mounted && g_drives[d].total_bytes > 0) {
                int32_t fill_w = (int32_t)((g_drives[d].used_bytes * (uint64_t)(bar_w - 2)) / g_drives[d].total_bytes);
                if (fill_w < 1 && g_drives[d].used_bytes > 0) fill_w = 1;
                if (fill_w > bar_w - 2) fill_w = bar_w - 2;

                bool near_full = (g_drives[d].used_bytes * 10ULL >= g_drives[d].total_bytes * 9ULL);
                uint32_t meter_col = near_full ? pal.danger : pal.accent_primary;
                s.fill_rect(bar_x + 1, bar_y + 1, fill_w, bar_h - 2, meter_col);
            }

            cpos::ui::draw_label(s, font, 14, sy + 32, g_drives[d].summary, pal.text_secondary, 11.0f, 1);
            sy += DRIVE_CARD_H;
        }

        cpos::ui::draw_label(s, font, 12, sy + 6, "QUICK ACCESS", pal.text_secondary, 12.0f, 1);
        sy += 24;
        struct QuickLink { const char* name; const char* path; };
        QuickLink links[3] = {
            { "Home", g_home },
            { "Apps", "1:/apps" },
            { "System", "1:/cpos/system" }
        };
        for (int q = 0; q < 3; q++) {
            cpos::ui::draw_button(s, font, pal, 10, sy, SIDEBAR_W - 20, 24, links[q].name, false, false);
            sy += 30;
        }

        // Main directory pane
        int32_t list_x = SIDEBAR_W + 8;
        int32_t list_w = WIN_W - list_x - 8;
        int32_t y = TOOLBAR_H + 8;
        int32_t max_rows = (body_h - 12) / ROW_H;

        for (int64_t i = 0; i < g_count && i < max_rows; i++) {
            bool is_dir = (g_ents[i].type == cpos::sys::TYPE_DIR);
            uint32_t badge = is_dir ? 0xEAB308 : pal.accent_primary;

            char meta[24] = {};
            if (is_dir) {
                cpos::gui::str_copy(meta, "Folder", sizeof(meta));
            } else {
                int mp = 0;
                format_size_short(g_ents[i].size, meta, mp, sizeof(meta));
            }

            cpos::ui::draw_list_row(s, font, pal, list_x, y, list_w, ROW_H - 2,
                                    badge, g_ents[i].name, meta,
                                    false, ((int32_t)i == g_selected));
            y += ROW_H;
        }

        // Bottom preview & status bar
        int32_t st_y = WIN_H - STATUS_H;
        s.fill_rect(0, st_y, WIN_W, STATUS_H, pal.bar_bg);
        s.fill_rect(0, st_y, WIN_W, 1, pal.bar_border);
        cpos::ui::draw_label(s, font, 12, st_y + 8, g_preview, pal.text_primary, 13.0f, 1);

        char count_str[32] = {};
        int cp = 0;
        append_u32(count_str, cp, sizeof(count_str), (uint32_t)g_count);
        append_str(count_str, cp, sizeof(count_str), " items");
        int32_t cw = cpos::ui::measure_label(font, count_str, 12.0f, 1);
        cpos::ui::draw_label(s, font, WIN_W - cw - 12, st_y + 26, count_str, pal.text_secondary, 12.0f, 1);

        win.present();
    }
}

int main() {
    g_ents = static_cast<cpos::sys::DirEntry*>(cpos::sys::mmap(MAX_ENTRIES * sizeof(cpos::sys::DirEntry)));
    if (!g_ents) return 1;

    cpos::gui::Window win;
    if (!win.create("File Manager", WIN_W, WIN_H)) return 1;

    cpos::TrueTypeFont ui_font;
    ui_font.load_from_file("1:/cpos/system/fonts/ui.ttf");
    cpos::TrueTypeFont* font = ui_font.valid() ? &ui_font : nullptr;

    cpos::ui::ThemeMode mode = cpos::ui::ThemeMode::Dark;
    cpos::ui::AccentColor accent = cpos::ui::AccentColor::Blue;
    cpos::ui::load_appearance(&mode, &accent);
    cpos::ui::Palette pal = cpos::ui::make_palette(mode, accent);

    cpos::gui::get_user_home(g_home, sizeof(g_home));
    cpos::gui::str_copy(g_cwd, g_home, sizeof(g_cwd));

    {
        int64_t lfd = cpos::sys::open("1:/cpos/system/launch_fm.txt", cpos::sys::O_READ);
        if (lfd >= 0) {
            char lbuf[128] = {};
            int64_t ln = cpos::sys::read(static_cast<uint64_t>(lfd), lbuf, sizeof(lbuf) - 1);
            cpos::sys::close(static_cast<uint64_t>(lfd));
            cpos::sys::unlink("1:/cpos/system/launch_fm.txt");
            while (ln > 0 && (lbuf[ln - 1] == '\n' || lbuf[ln - 1] == '\r')) ln--;
            if (ln > 0) { 
                lbuf[ln] = '\0';
                cpos::gui::str_copy(g_cwd, lbuf, sizeof(g_cwd));
            }
        }
    }

    refresh();
    render(win, font, pal);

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

        if (msg.type == cpos::sys::MSG_MOUSE_EVENT && msg.a3 == 1) {
            int32_t lx = (int32_t)msg.a0;
            int32_t ly = (int32_t)msg.a1;

            if (ly >= 7 && ly < 33) {
                if (lx >= 8 && lx < 50) {
                    go_up();
                    refresh();
                } else if (lx >= 56 && lx < 106) {
                    open_entry(g_selected);
                } else if (lx >= 112 && lx < 158) {
                    edit_selected();
                } else if (lx >= 164 && lx < 232) {
                    create_new_folder();
                } else if (lx >= 238 && lx < 294) {
                    create_new_file();
                } else if (lx >= 300 && lx < 356) {
                    delete_selected();
                }
                render(win, font, pal);
            } else if (lx < SIDEBAR_W && ly >= TOOLBAR_H) {
                int32_t dy0 = TOOLBAR_H + 28;
                if (ly >= dy0 && ly < dy0 + DRIVE_COUNT * DRIVE_CARD_H) {
                    int d = (ly - dy0) / DRIVE_CARD_H;
                    if (d >= 0 && d < DRIVE_COUNT) {
                        cpos::gui::str_copy(g_cwd, g_drives[d].prefix, sizeof(g_cwd));
                        cpos::gui::str_copy(g_cwd + 2, "/", sizeof(g_cwd) - 2);
                        refresh();
                        render(win, font, pal);
                    }
                } else {
                    int32_t qy0 = dy0 + DRIVE_COUNT * DRIVE_CARD_H + 24;
                    const char* qpaths[3] = { g_home, "1:/apps", "1:/cpos/system" };
                    for (int q = 0; q < 3; q++) {
                        int32_t by = qy0 + q * 30;
                        if (lx >= 10 && lx < SIDEBAR_W - 10 && ly >= by && ly < by + 24) {
                            cpos::gui::str_copy(g_cwd, qpaths[q], sizeof(g_cwd));
                            refresh();
                            render(win, font, pal);
                            break;
                        }
                    }
                }
            } else if (lx > SIDEBAR_W && ly >= TOOLBAR_H + 8 && ly < WIN_H - STATUS_H) {
                int idx = (ly - (TOOLBAR_H + 8)) / ROW_H;
                if (idx >= 0 && idx < g_count) {
                    if (idx == g_selected) {
                        open_entry(idx);
                    } else {
                        g_selected = idx;
                        cpos::gui::str_copy(g_preview, "Selected: ", sizeof(g_preview));
                        int p = cpos::gui::str_len(g_preview);
                        append_str(g_preview, p, sizeof(g_preview), g_ents[idx].name);
                    }
                    render(win, font, pal);
                }
            }
        }
    }
    return 0;
}