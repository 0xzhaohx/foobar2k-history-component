#include "stdafx.h"

#include "historyview.h"

#include <ui_extension.h>

namespace {

const GUID guid_history_panel = {0x3c7a51e8, 0x0d94, 0x4b26, {0x85, 0x1f, 0x6a, 0xc2, 0x47, 0x9d, 0x30, 0xb5}};
constexpr const wchar_t* kPanelClass = L"foo_playhistory_panel";

class history_panel : public uie::window {
public:
    history_panel() = default;

    ~history_panel() {
        if (wnd_) destroy_window();
        if (brush_) DeleteObject(brush_);
    }

    const GUID& get_extension_guid() const override { return guid_history_panel; }

    void get_name(pfc::string_base& out) const override { out = "Song Play History"; }

    bool get_description(pfc::string_base& out) const override {
        out = "Lists every recorded play with start and end time.";
        return true;
    }

    void get_category(pfc::string_base& out) const override { out = "Panels"; }

    unsigned get_type() const override { return uie::type_panel; }

    bool is_available(const uie::window_host_ptr&) const override { return true; }

    HWND create_or_transfer_window(HWND parent, const uie::window_host_ptr& host,
                                   const ui_helpers::window_position_t& position) override {
        if (wnd_) {
            ShowWindow(wnd_, SW_HIDE);
            SetParent(wnd_, parent);
            if (host_.is_valid()) host_->relinquish_ownership(wnd_);
            host_ = host;
            SetWindowPos(wnd_, nullptr, position.x, position.y, position.cx, position.cy,
                         SWP_NOZORDER);
            return wnd_;
        }

        register_class();
        host_ = host;
        const int width = position.cx > 0 ? static_cast<int>(position.cx) : 640;
        const int height = position.cy > 0 ? static_cast<int>(position.cy) : 360;
        wnd_ = CreateWindowExW(WS_EX_CONTROLPARENT, kPanelClass, L"", WS_CHILD | WS_CLIPCHILDREN,
                               position.x, position.y, width, height, parent,
                               reinterpret_cast<HMENU>(0), core_api::get_my_instance(), this);
        if (!wnd_) return nullptr;

        list_ = history_view::create_list(wnd_);
        if (!list_) {
            DestroyWindow(wnd_);
            wnd_ = nullptr;
            return nullptr;
        }
        for (int i = 0; i < kColumnCount; ++i) {
            if (widths_[i] > 0) ListView_SetColumnWidth(list_, i, widths_[i]);
        }
        RECT client{};
        GetClientRect(wnd_, &client);
        MoveWindow(list_, 0, 0, client.right, client.bottom, TRUE);
        brush_ = CreateSolidBrush(history_view::background_color());
        history_view::attach(wnd_, list_);
        return wnd_;
    }

    void destroy_window() override {
        if (!wnd_) return;
        history_view::detach(wnd_);
        DestroyWindow(wnd_);
    }

    HWND get_wnd() const override { return wnd_; }

    void set_config(stream_reader* reader, t_size size, abort_callback& abort) override {
        if (!reader || size != sizeof(config_data)) return;
        config_data data{};
        reader->read_object(&data, sizeof(data), abort);
        if (data.magic != kConfigMagic) return;
        for (int i = 0; i < kColumnCount; ++i) widths_[i] = data.widths[i];
    }

    void get_config(stream_writer* writer, abort_callback& abort) const override {
        config_data data{};
        data.magic = kConfigMagic;
        for (int i = 0; i < kColumnCount; ++i)
            data.widths[i] =
                (list_ && IsWindow(list_)) ? ListView_GetColumnWidth(list_, i) : widths_[i];
        writer->write_object(&data, sizeof(data), abort);
    }

private:
    static constexpr int kColumnCount = 8;
    // Layout changed in 0.5.5 (columns reordered); magic makes older width blobs be ignored.
    static constexpr uint32_t kConfigMagic = 0x50485732;

    struct config_data {
        uint32_t magic;
        int widths[kColumnCount];
    };

    static LRESULT CALLBACK wnd_proc(HWND wnd, UINT msg, WPARAM wparam, LPARAM lparam) {
        history_panel* self =
            reinterpret_cast<history_panel*>(GetWindowLongPtrW(wnd, GWLP_USERDATA));
        if (msg == WM_NCCREATE) {
            auto* create = reinterpret_cast<CREATESTRUCTW*>(lparam);
            self = static_cast<history_panel*>(create->lpCreateParams);
            SetWindowLongPtrW(wnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            self->wnd_ = wnd;
        }
        if (self) {
            switch (msg) {
                case WM_SIZE:
                    if (self->list_ && IsWindow(self->list_))
                        MoveWindow(self->list_, 0, 0, LOWORD(lparam), HIWORD(lparam), TRUE);
                    return 0;
                case WM_ERASEBKGND:
                    self->erase(reinterpret_cast<HDC>(wparam));
                    return 1;
                case WM_SETFOCUS:
                    if (self->list_ && IsWindow(self->list_)) SetFocus(self->list_);
                    return 0;
                case WM_GETMINMAXINFO: {
                    auto* info = reinterpret_cast<MINMAXINFO*>(lparam);
                    info->ptMinTrackSize.x = 240;
                    info->ptMinTrackSize.y = 120;
                    return 0;
                }
                case history_view::kReloadMessage:
                    history_view::fill(self->list_);
                    return 0;
                case history_view::kThemeMessage:
                    self->apply_theme();
                    return 0;
                case WM_NOTIFY: {
                    auto* header = reinterpret_cast<NMHDR*>(lparam);
                    if (header->hwndFrom == self->list_) {
                        if (header->code == static_cast<UINT>(NM_CUSTOMDRAW))
                            return history_view::custom_draw(
                                self->list_, reinterpret_cast<NMLVCUSTOMDRAW*>(lparam));
                        if (header->code == static_cast<UINT>(LVN_COLUMNCLICK)) {
                            auto* view = reinterpret_cast<NMLISTVIEW*>(lparam);
                            history_view::column_clicked(self->list_, view->iSubItem);
                            return 0;
                        }
                        if (header->code == static_cast<UINT>(NM_DBLCLK)) {
                            auto* view = reinterpret_cast<NMITEMACTIVATE*>(lparam);
                            history_view::activate(self->list_, view->iItem);
                            return 0;
                        }
                    }
                    break;
                }
                case WM_NCDESTROY:
                    self->on_destroyed();
                    break;
                default:
                    break;
            }
        }
        return DefWindowProcW(wnd, msg, wparam, lparam);
    }

    static void register_class() {
        static const bool registered = [] {
            WNDCLASSEXW wc{};
            wc.cbSize = sizeof(wc);
            wc.lpfnWndProc = &history_panel::wnd_proc;
            wc.hInstance = core_api::get_my_instance();
            wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            wc.lpszClassName = kPanelClass;
            return RegisterClassExW(&wc) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
        }();
        (void)registered;
    }

    void erase(HDC dc) {
        if (!brush_ || !wnd_) return;
        RECT rc{};
        GetClientRect(wnd_, &rc);
        FillRect(dc, &rc, brush_);
    }

    void apply_theme() {
        if (brush_) DeleteObject(brush_);
        brush_ = CreateSolidBrush(history_view::background_color());
        history_view::apply_theme(list_);
        if (wnd_) InvalidateRect(wnd_, nullptr, TRUE);
    }

    void on_destroyed() {
        history_view::detach(wnd_);
        wnd_ = nullptr;
        list_ = nullptr;
        if (brush_) DeleteObject(brush_);
        brush_ = nullptr;
    }

    HWND wnd_ = nullptr;
    HWND list_ = nullptr;
    HBRUSH brush_ = nullptr;
    uie::window_host_ptr host_;
    int widths_[8] = {160, 180, 300, 150, 150, 80, 80, 320};
};

uie::window_factory<history_panel> g_history_panel_factory;

}  // namespace
