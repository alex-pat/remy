#include "remy/view-client-gui.hpp"

#include <FL/Fl.H>
#include <FL/Fl_Box.H>
#include <FL/Fl_Button.H>
#include <FL/Fl_Double_Window.H>
#include <FL/Fl_Group.H>
#include <FL/Fl_Multi_Browser.H>
#include <FL/Fl_Progress.H>
#include <FL/Fl_Text_Buffer.H>
#include <FL/Fl_Text_Display.H>
#include <FL/Fl_Tile.H>
#include <FL/fl_ask.H>

#include <algorithm>
#include <format>
#include <iterator>
#include <sstream>
#include <utility>

#include "remy/client.hpp"
#include "remy/utils.hpp"

namespace remy {

namespace {
constexpr int WINDOW_W = 1024;
constexpr int WINDOW_H = 640;
constexpr int PAD = 6;
constexpr int TOP_BAR_H = 26;
constexpr int STATUS_BAR_H = 24;
constexpr int BUTTON_BAR_H = 32;
constexpr int PANEL_HEADER_H = 26;
constexpr int LOGS_H = 140;

constexpr int COPY_WIN_W = 640;
constexpr int COPY_WIN_H = 380;

const int BROWSER_COL_WIDTHS[] = {270, 75, 100, 0};

std::string format_mode(uint16_t mode) {
  std::string out(9, '-');
  if (mode & S_IRUSR) out[0] = 'r';
  if (mode & S_IWUSR) out[1] = 'w';
  if (mode & S_IXUSR) out[2] = 'x';
  if (mode & S_IRGRP) out[3] = 'r';
  if (mode & S_IWGRP) out[4] = 'w';
  if (mode & S_IXGRP) out[5] = 'x';
  if (mode & S_IROTH) out[6] = 'r';
  if (mode & S_IWOTH) out[7] = 'w';
  if (mode & S_IXOTH) out[8] = 'x';
  return out;
}

std::string escape_fltk(const std::string &str) {
  std::string out;
  out.reserve(str.size());
  for (char ch : str) {
    if (ch == '@') {
      out += "@@";
    } else {
      out += ch;
    }
  }
  return out;
}

std::string format_entry_line(const std::string &basename, const FileMetainfo &meta) {
  std::string name = escape_fltk(basename);
  unsigned color = static_cast<unsigned>(FL_FOREGROUND_COLOR);
  bool bold = false;

  if (S_ISDIR(meta.mode)) {
    name += '/';
    color = static_cast<unsigned>(FL_BLUE);
    bold = true;
  } else if (S_ISREG(meta.mode) && (meta.mode & S_IXUSR)) {
    name += '*';
    color = static_cast<unsigned>(FL_DARK_GREEN);
    bold = true;
  } else if (S_ISLNK(meta.mode)) {
    name += "@@";
    color = static_cast<unsigned>(FL_DARK_CYAN);
    bold = true;
  } else if (S_ISCHR(meta.mode)) {
    color = static_cast<unsigned>(FL_DARK_YELLOW);
    bold = true;
  }

  std::string col1 = bold ? std::format("@b@C{} {}", color, name) : std::format("@C{} {}", color, name);
  const unsigned muted = static_cast<unsigned>(FL_DARK3);
  return std::format("{}\t@C{} {:>6}\t@C{} {}", col1, muted, utils::pretty_size(meta.size), muted,
                     format_mode(meta.mode));
}

/**
 * Fl_Multi_Browser subclass adding Enter key activation.
 */
class RemyBrowser final : public Fl_Multi_Browser {
 public:
  using Fl_Multi_Browser::Fl_Multi_Browser;

  int handle(int event) override {
    if (event == FL_KEYBOARD) {
      const int key = Fl::event_key();
      if (key == FL_Enter || key == FL_KP_Enter) {
        do_callback();
        return 1;
      }
    }
    return Fl_Multi_Browser::handle(event);
  }
};

}  // namespace

ClientGUI *ClientGUI::s_instance = nullptr;

ClientGUI::ClientGUI(std::shared_ptr<ClientNet> client) : m_client(std::move(client)) {
  s_instance = this;
  m_panel_ctx[0] = {this, 0};
  m_panel_ctx[1] = {this, 1};
}

ClientGUI::~ClientGUI() {
  Fl::remove_handler(&ClientGUI::handle_global_shortcut);
  if (m_client) {
    m_client->stop();
  }
  if (s_instance == this) {
    s_instance = nullptr;
  }
  delete m_copy.window;
  delete m_window;
}

void ClientGUI::run() {
  Fl::scheme("oxy");
  Fl::lock();

  if (m_client) {
    m_server_label = std::format("Server: {}:{}", m_client->m_conf.addr, m_client->m_conf.port);
  } else {
    m_server_label = "Server: disconnected";
  }

  build_ui();
  build_copy_dialog();
  refresh_panel(0);
  refresh_panel(1);
  refresh_status();

  if (m_client) {
    m_client->run(weak_from_this());
  }

  m_window->show();
  Fl::run();

  if (m_client) {
    m_client->stop();
  }
}

void ClientGUI::post_ui(std::function<void()> task) {
  auto weak_self = weak_from_this();
  auto *fn = new std::function<void()>([weak_self, task = std::move(task)]() mutable {
    if (auto self = weak_self.lock()) {
      task();
    }
  });
  Fl::awake(
      [](void *p) {
        auto *f = static_cast<std::function<void()> *>(p);
        (*f)();
        delete f;
      },
      fn);
}

void ClientGUI::build_ui() {
  m_window = new Fl_Double_Window(WINDOW_W, WINDOW_H, "remy");
  m_window->begin();

  // Top server info bar
  m_server_box = new Fl_Box(PAD, PAD, WINDOW_W - 2 * PAD, TOP_BAR_H);
  m_server_box->copy_label(m_server_label.c_str());
  m_server_box->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
  m_server_box->box(FL_FLAT_BOX);

  // Dual-pane resizable split
  const int tile_y = PAD + TOP_BAR_H + PAD;
  const int bottom_reserved = STATUS_BAR_H + BUTTON_BAR_H + 3 * PAD;
  const int tile_h = WINDOW_H - tile_y - bottom_reserved;
  const int tile_w = WINDOW_W - 2 * PAD;
  const int half_w = tile_w / 2;

  m_tile = new Fl_Tile(PAD, tile_y, tile_w, tile_h);
  m_tile->begin();

  for (UiBrowserId i = 0; i < 2; ++i) {
    const int px = (i == 0) ? PAD : (PAD + half_w);
    const int pw = (i == 0) ? half_w : (tile_w - half_w);

    auto &pnl = m_panels[i];
    pnl.group = new Fl_Group(px, tile_y, pw, tile_h);
    pnl.group->box(FL_DOWN_BOX);
    pnl.group->begin();

    pnl.header = new Fl_Box(px + 2, tile_y + 2, pw - 4, PANEL_HEADER_H);
    pnl.header->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
    pnl.header->labelfont(FL_HELVETICA_BOLD);

    pnl.list = new RemyBrowser(px + 2, tile_y + 2 + PANEL_HEADER_H, pw - 4, tile_h - PANEL_HEADER_H - 4);
    pnl.list->textfont(FL_COURIER);
    pnl.list->column_char('\t');
    pnl.list->column_widths(BROWSER_COL_WIDTHS);
    pnl.list->callback(
        [](Fl_Widget *, void *data) {
          auto *ctx = static_cast<PanelCallbackCtx *>(data);
          ctx->gui->on_panel_click(ctx->panel_id);
          if (Fl::event_clicks() > 0 || Fl::event_key() == FL_Enter || Fl::event_key() == FL_KP_Enter) {
            ctx->gui->on_panel_activate(ctx->panel_id);
          }
        },
        &m_panel_ctx[i]);

    pnl.group->end();
    pnl.group->resizable(pnl.list);
  }

  m_tile->end();

  // Status bar
  const int status_y = tile_y + tile_h + PAD;
  m_status_group = new Fl_Group(PAD, status_y, tile_w, STATUS_BAR_H);
  m_status_group->begin();

  m_client_name_box = new Fl_Box(PAD, status_y, tile_w - 220, STATUS_BAR_H);
  m_client_name_box->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);

  m_attached_box = new Fl_Box(PAD + tile_w - 220, status_y, 220, STATUS_BAR_H);
  m_attached_box->align(FL_ALIGN_RIGHT | FL_ALIGN_INSIDE);

  m_status_group->end();
  m_status_group->resizable(m_client_name_box);

  // Bottom action buttons bar
  const int btn_y = status_y + STATUS_BAR_H + PAD;
  m_buttons_group = new Fl_Group(PAD, btn_y, tile_w, BUTTON_BAR_H);
  m_buttons_group->begin();

  struct ButtonSpec {
    const char *label;
    int width;
    void (*cb)(Fl_Widget *, void *);
  };

  const std::array<ButtonSpec, 7> specs = {{
      {"[F1] Show help", 120, [](Fl_Widget *, void *d) { static_cast<ClientGUI *>(d)->on_help(); }},
      {"Set client [n]ame", 140, [](Fl_Widget *, void *d) { static_cast<ClientGUI *>(d)->on_set_name(); }},
      {"[c]opy", 80, [](Fl_Widget *, void *d) { static_cast<ClientGUI *>(d)->on_copy(); }},
      {"[r]eload", 85, [](Fl_Widget *, void *d) { static_cast<ClientGUI *>(d)->on_reload(); }},
      {"[=] Reset panels", 135, [](Fl_Widget *, void *d) { static_cast<ClientGUI *>(d)->reset_panels(); }},
      {"Show lo[g]s", 105, [](Fl_Widget *, void *d) { static_cast<ClientGUI *>(d)->toggle_logs(); }},
      {"[q]uit", 75, [](Fl_Widget *, void *d) { static_cast<ClientGUI *>(d)->on_quit(); }},
  }};

  int bx = PAD;
  for (const auto &spec : specs) {
    auto *btn = new Fl_Button(bx, btn_y, spec.width, BUTTON_BAR_H, spec.label);
    btn->callback(spec.cb, this);
    bx += spec.width + PAD;
  }

  auto *btn_spacer = new Fl_Box(bx, btn_y, std::max(0, PAD + tile_w - bx), BUTTON_BAR_H);
  m_buttons_group->end();
  m_buttons_group->resizable(btn_spacer);

  // Collapsible logs panel (hidden by default)
  m_logs_buffer = std::make_unique<Fl_Text_Buffer>();
  for (const auto &line : m_pending_logs) {
    m_logs_buffer->append((line + "\n").c_str());
  }
  m_pending_logs.clear();

  m_logs_display = new Fl_Text_Display(PAD, WINDOW_H - LOGS_H - PAD, tile_w, LOGS_H);
  m_logs_display->buffer(m_logs_buffer.get());
  m_logs_display->textfont(FL_COURIER);
  m_logs_display->textsize(12);
  m_logs_display->hide();

  m_window->end();
  m_window->resizable(m_tile);
  m_window->size_range(760, 420);

  Fl::add_handler(&ClientGUI::handle_global_shortcut);
}

void ClientGUI::build_copy_dialog() {
  m_copy.window = new Fl_Double_Window(COPY_WIN_W, COPY_WIN_H, "Copy");
  m_copy.window->set_modal();
  m_copy.window->callback(
      [](Fl_Widget *, void *d) {
        auto *gui = static_cast<ClientGUI *>(d);
        if (gui->m_copy.state != CopyDialog::COPY_PROGRESS) {
          gui->on_copy_close();
        }
      },
      this);

  m_copy.window->begin();

  auto *copy_root = new Fl_Group(0, 0, COPY_WIN_W, COPY_WIN_H);
  copy_root->begin();

  // --- Confirm / Choose Direction Group ---
  m_copy.confirm_group = new Fl_Group(0, 0, COPY_WIN_W, COPY_WIN_H);
  m_copy.confirm_group->begin();

  const int side_w = (COPY_WIN_W - 4 * PAD - 40) / 2;
  const int arrow_x = PAD + side_w + PAD;
  const int right_x = arrow_x + 40 + PAD;
  const int info_y = PAD + 26 + PAD;
  const int info_h = COPY_WIN_H - info_y - BUTTON_BAR_H - 2 * PAD;

  auto *hdr_group = new Fl_Group(PAD, PAD, COPY_WIN_W - 2 * PAD, 26);
  hdr_group->begin();

  m_copy.left_header = new Fl_Box(PAD, PAD, side_w, 26);
  m_copy.left_header->labelfont(FL_HELVETICA_BOLD);
  m_copy.left_header->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);

  m_copy.dir_arrow = new Fl_Box(arrow_x, PAD, 40, 26, "->");
  m_copy.dir_arrow->labelfont(FL_HELVETICA_BOLD);
  m_copy.dir_arrow->labelsize(16);
  m_copy.dir_arrow->align(FL_ALIGN_CENTER);

  m_copy.right_header = new Fl_Box(right_x, PAD, side_w, 26);
  m_copy.right_header->labelfont(FL_HELVETICA_BOLD);
  m_copy.right_header->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);

  hdr_group->end();

  const int tile_w = COPY_WIN_W - 2 * PAD;
  const int half_w = tile_w / 2;
  auto *info_tile = new Fl_Tile(PAD, info_y, tile_w, info_h);
  info_tile->begin();

  m_copy.left_buf = std::make_unique<Fl_Text_Buffer>();
  m_copy.left_info = new Fl_Text_Display(PAD, info_y, half_w, info_h);
  m_copy.left_info->buffer(m_copy.left_buf.get());
  m_copy.left_info->textfont(FL_COURIER);
  m_copy.left_info->textsize(12);

  m_copy.right_buf = std::make_unique<Fl_Text_Buffer>();
  m_copy.right_info = new Fl_Text_Display(PAD + half_w, info_y, tile_w - half_w, info_h);
  m_copy.right_info->buffer(m_copy.right_buf.get());
  m_copy.right_info->textfont(FL_COURIER);
  m_copy.right_info->textsize(12);

  info_tile->end();

  const int cbtn_y = COPY_WIN_H - BUTTON_BAR_H - PAD;
  auto *cbtn_group = new Fl_Group(PAD, cbtn_y, tile_w, BUTTON_BAR_H);
  cbtn_group->begin();

  m_copy.cancel_btn = new Fl_Button(PAD, cbtn_y, 100, BUTTON_BAR_H, "Cancel");
  m_copy.cancel_btn->callback([](Fl_Widget *, void *d) { static_cast<ClientGUI *>(d)->on_copy_close(); }, this);

  m_copy.change_dir_btn = new Fl_Button(PAD + 110, cbtn_y, 160, BUTTON_BAR_H, "Change direction");
  m_copy.change_dir_btn->callback(
      [](Fl_Widget *, void *d) {
        auto *gui = static_cast<ClientGUI *>(d);
        if (gui->prepare_copy_payload(true)) {
          gui->refresh_copy_dialog();
        }
      },
      this);

  auto *cbtn_spacer = new Fl_Box(PAD + 276, cbtn_y, std::max(0, tile_w - 276 - 120), BUTTON_BAR_H);

  m_copy.proceed_btn = new Fl_Button(COPY_WIN_W - 120 - PAD, cbtn_y, 120, BUTTON_BAR_H, "Proceed");
  m_copy.proceed_btn->callback([](Fl_Widget *, void *d) { static_cast<ClientGUI *>(d)->on_copy_proceed(); }, this);

  cbtn_group->end();
  cbtn_group->resizable(cbtn_spacer);

  m_copy.confirm_group->end();
  m_copy.confirm_group->resizable(info_tile);

  // --- Progress / Result Group ---
  m_copy.progress_group = new Fl_Group(0, 0, COPY_WIN_W, COPY_WIN_H);
  m_copy.progress_group->begin();

  const int bar_x = PAD + 110;
  const int bar_w = COPY_WIN_W - bar_x - PAD;
  int py = 24;

  auto make_bar_row = [&](const char *lbl_text, Fl_Progress *&bar, Fl_Color color) {
    auto *row = new Fl_Group(PAD, py, tile_w, 26);
    row->begin();
    auto *lbl = new Fl_Box(PAD, py, 100, 26, lbl_text);
    lbl->align(FL_ALIGN_RIGHT | FL_ALIGN_INSIDE);
    bar = new Fl_Progress(bar_x, py, bar_w, 26);
    bar->minimum(0.0f);
    bar->maximum(1.0f);
    bar->selection_color(color);
    row->end();
    row->resizable(bar);
    py += 40;
  };

  make_bar_row("Files:", m_copy.files_bar, FL_DARK_GREEN);
  make_bar_row("Total size:", m_copy.total_bar, FL_DARK_GREEN);
  make_bar_row("Current file:", m_copy.cur_bar, FL_BLUE);
  py += 2;

  auto *stats_row = new Fl_Group(PAD, py, tile_w, 24);
  stats_row->begin();
  m_copy.speed_box = new Fl_Box(PAD, py, tile_w / 2, 24, "Speed: --");
  m_copy.speed_box->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
  m_copy.eta_box = new Fl_Box(PAD + tile_w / 2, py, tile_w - tile_w / 2, 24, "ETA: --");
  m_copy.eta_box->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
  stats_row->end();
  py += 32;

  m_copy.cur_file_box = new Fl_Box(PAD, py, tile_w, 24, "");
  m_copy.cur_file_box->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);
  py += 36;

  m_copy.status_box = new Fl_Box(PAD, py, tile_w, 28, "Copying...");
  m_copy.status_box->labelfont(FL_HELVETICA_BOLD);
  m_copy.status_box->align(FL_ALIGN_CENTER | FL_ALIGN_INSIDE);
  py += 32;

  auto *progress_spacer = new Fl_Box(PAD, py, tile_w, std::max(0, cbtn_y - py));

  auto *ok_row = new Fl_Group(PAD, cbtn_y, tile_w, BUTTON_BAR_H);
  ok_row->begin();
  m_copy.ok_btn = new Fl_Button(COPY_WIN_W / 2 - 50, cbtn_y, 100, BUTTON_BAR_H, "Ok");
  m_copy.ok_btn->callback([](Fl_Widget *, void *d) { static_cast<ClientGUI *>(d)->on_copy_close(); }, this);
  m_copy.ok_btn->deactivate();
  ok_row->end();

  m_copy.progress_group->end();
  m_copy.progress_group->resizable(progress_spacer);
  m_copy.progress_group->hide();

  copy_root->end();
  copy_root->resizable(m_copy.confirm_group);

  m_copy.window->end();
  m_copy.window->resizable(copy_root);
  m_copy.window->size_range(460, 280);
}

void ClientGUI::refresh_panel(UiBrowserId id) {
  if (id >= m_panels.size()) {
    return;
  }
  auto &pnl = m_panels[id];
  if (!pnl.header || !pnl.list) {
    return;
  }

  pnl.list->clear();
  if (pnl.view_selected == Panel::PANEL_CLIENTS) {
    pnl.header->copy_label("Choose client to connect");
    pnl.header->labelcolor(FL_BLUE);
    pnl.header->align(FL_ALIGN_CENTER | FL_ALIGN_INSIDE);
    for (const auto &name : m_clients.pretty_names) {
      pnl.list->add(escape_fltk(name).c_str());
    }
    if (!m_clients.pretty_names.empty()) {
      const int idx = std::clamp(pnl.client_menu_index, 0, static_cast<int>(m_clients.pretty_names.size()) - 1);
      pnl.list->select(idx + 1);
    }
  } else if (pnl.view_selected == Panel::PANEL_BROWSER) {
    pnl.header->copy_label(pnl.browser.pretty_cwd.c_str());
    pnl.header->labelcolor(FL_DARK_GREEN);
    pnl.header->align(FL_ALIGN_LEFT | FL_ALIGN_INSIDE);

    if (pnl.browser.cwd.empty()) {
      pnl.list->add("@i .. (Disconnect and show clients list)");
    } else {
      pnl.list->add("@i ..");
    }

    for (size_t i = 1; i < pnl.browser.basenames.size(); ++i) {
      if (i < pnl.browser.metas.size()) {
        pnl.list->add(format_entry_line(pnl.browser.basenames[i], pnl.browser.metas[i]).c_str());
      } else {
        pnl.list->add(pnl.browser.basenames[i].c_str());
      }
    }
    if (!pnl.browser.basenames.empty()) {
      pnl.list->select(1);
    }
  } else {
    pnl.header->copy_label("Waiting...");
    pnl.header->labelcolor(FL_FOREGROUND_COLOR);
    pnl.header->align(FL_ALIGN_CENTER | FL_ALIGN_INSIDE);
  }
  pnl.group->redraw();
}

void ClientGUI::refresh_status() {
  if (m_client_name_box) {
    m_client_name_box->copy_label(m_pretty_name.c_str());
    m_client_name_box->redraw();
  }
  if (m_attached_box) {
    const size_t n_browsers = m_client ? m_client->browser_hosts_count() : 0;
    const auto attached_str = n_browsers > 0 ? std::format("Clients attached: {}", n_browsers) : std::string{};
    m_attached_box->copy_label(attached_str.c_str());
    m_attached_box->redraw();
  }
}

void ClientGUI::refresh_copy_dialog() {
  if (!m_copy.window) {
    return;
  }
  if (m_copy.state == CopyDialog::COPY_DIALOG) {
    m_copy.confirm_group->show();
    m_copy.progress_group->hide();

    m_copy.left_header->copy_label(m_panels[0].browser.name.c_str());
    m_copy.right_header->copy_label(m_panels[1].browser.name.c_str());
    m_copy.dir_arrow->copy_label(m_copy.direction ? "<-" : "->");

    auto make_text = [this](bool is_left) {
      std::ostringstream out;
      if ((is_left && !m_copy.direction) || (!is_left && m_copy.direction)) {
        out << m_copy.src.dentries.size() << " item(s) in '" << m_copy.src.basedir << "':\n";
        std::copy(m_copy.src.dentries.cbegin(), m_copy.src.dentries.cend(),
                  std::ostream_iterator<std::string>(out, "\n"));
      } else {
        out << "Destination directory:\n" << m_copy.dst.second;
      }
      return out.str();
    };

    m_copy.left_buf->text(make_text(true).c_str());
    m_copy.right_buf->text(make_text(false).c_str());
  } else {
    m_copy.confirm_group->hide();
    m_copy.progress_group->show();

    const auto &p = m_copy.progress_info;
    const float files_ratio = p.files_all > 0 ? static_cast<float>(p.files_completed) / p.files_all : 0.0f;
    const float total_ratio = p.total_size > 0 ? static_cast<float>(p.total_progress) / p.total_size : 0.0f;
    const float cur_ratio = p.cur_size > 0 ? static_cast<float>(p.cur_progress) / p.cur_size : 0.0f;

    m_copy.files_bar->value(files_ratio);
    const auto files_str = std::format("{}/{}", p.files_completed, p.files_all);
    m_copy.files_bar->copy_label(files_str.c_str());

    m_copy.total_bar->value(total_ratio);
    const auto total_str = std::format("{}/{}", utils::pretty_size(p.total_progress), utils::pretty_size(p.total_size));
    m_copy.total_bar->copy_label(total_str.c_str());

    m_copy.cur_bar->value(cur_ratio);
    const auto cur_str = std::format("{}/{}", utils::pretty_size(p.cur_progress), utils::pretty_size(p.cur_size));
    m_copy.cur_bar->copy_label(cur_str.c_str());

    const auto speed_str = std::format("Speed: {}/s", utils::pretty_size(p.speed));
    m_copy.speed_box->copy_label(speed_str.c_str());

    const uint64_t remaining = p.total_size > p.total_progress ? p.total_size - p.total_progress : 0;
    const auto eta_str =
        std::format("ETA: {}", p.speed > 0 ? utils::pretty_duration(remaining / p.speed) : std::string("--"));
    m_copy.eta_box->copy_label(eta_str.c_str());

    m_copy.cur_file_box->copy_label(p.cur_file.c_str());

    if (m_copy.state == CopyDialog::COPY_COMPLETED) {
      m_copy.status_box->copy_label("Copy completed!");
      m_copy.status_box->labelcolor(FL_DARK_GREEN);
      m_copy.ok_btn->activate();
    } else if (m_copy.state == CopyDialog::COPY_FAILED) {
      m_copy.status_box->copy_label("Copy failed!");
      m_copy.status_box->labelcolor(FL_RED);
      m_copy.ok_btn->activate();
    } else {
      m_copy.status_box->copy_label("Copying...");
      m_copy.status_box->labelcolor(FL_FOREGROUND_COLOR);
      m_copy.ok_btn->deactivate();
    }
  }
  m_copy.window->redraw();
}

void ClientGUI::reset_panels() {
  if (!m_tile) {
    return;
  }
  const int x = m_tile->x();
  const int y = m_tile->y();
  const int w = m_tile->w();
  const int h = m_tile->h();
  const int half = w / 2;

  m_panels[0].group->resize(x, y, half, h);
  m_panels[1].group->resize(x + half, y, w - half, h);
  m_tile->init_sizes();
  m_tile->redraw();
}

void ClientGUI::toggle_logs() {
  m_logs_shown = !m_logs_shown;
  relayout();
}

void ClientGUI::relayout() {
  if (!m_window) {
    return;
  }
  const int w = m_window->w();
  const int h = m_window->h();
  const int content_w = w - 2 * PAD;
  const int tile_y = PAD + TOP_BAR_H + PAD;
  const int logs_reserved = m_logs_shown ? (LOGS_H + PAD) : 0;
  const int bottom_reserved = STATUS_BAR_H + BUTTON_BAR_H + 3 * PAD + logs_reserved;
  const int tile_h = std::max(120, h - tile_y - bottom_reserved);

  const int old_left_w = m_panels[0].group->w();
  const int old_tile_w = std::max(1, m_tile->w());
  const int new_left_w = (old_left_w * content_w) / old_tile_w;

  m_tile->resize(PAD, tile_y, content_w, tile_h);
  m_panels[0].group->resize(PAD, tile_y, new_left_w, tile_h);
  m_panels[1].group->resize(PAD + new_left_w, tile_y, content_w - new_left_w, tile_h);
  m_tile->init_sizes();

  const int status_y = tile_y + tile_h + PAD;
  m_status_group->resize(PAD, status_y, content_w, STATUS_BAR_H);

  const int btn_y = status_y + STATUS_BAR_H + PAD;
  m_buttons_group->resize(PAD, btn_y, content_w, BUTTON_BAR_H);

  if (m_logs_shown) {
    const int logs_y = btn_y + BUTTON_BAR_H + PAD;
    m_logs_display->resize(PAD, logs_y, content_w, LOGS_H);
    m_logs_display->show();
  } else {
    m_logs_display->hide();
  }

  m_window->init_sizes();
  m_window->redraw();
}

void ClientGUI::append_log_line(const std::string &line) {
  if (m_logs_buffer) {
    m_logs_buffer->append((line + "\n").c_str());
    if (m_logs_display) {
      m_logs_display->scroll(m_logs_buffer->count_lines(0, m_logs_buffer->length()), 0);
    }
  } else {
    m_pending_logs.push_back(line);
  }
}

void ClientGUI::on_panel_click(UiBrowserId id) {
  if (id < m_panels.size()) {
    m_active_panel = id;
  }
}

void ClientGUI::on_panel_activate(UiBrowserId id) {
  if (id >= m_panels.size() || !m_client) {
    return;
  }
  m_active_panel = id;
  auto &pnl = m_panels[id];
  const int selected = pnl.list->value();  // 1-based in Fl_Multi_Browser
  if (selected <= 0) {
    return;
  }

  if (pnl.view_selected == Panel::PANEL_CLIENTS) {
    const size_t idx = static_cast<size_t>(selected - 1);
    if (idx < m_clients.ids.size()) {
      pnl.client_menu_index = static_cast<int>(idx);
      const auto client_id = m_clients.ids[idx];
      pnl.browser.client_id = client_id;
      pnl.browser.name = m_clients.names[idx];
      pnl.view_selected = Panel::PANEL_WAITING;
      refresh_panel(id);
      m_client->request_browser_connection(id, client_id);
    }
  } else if (pnl.view_selected == Panel::PANEL_BROWSER) {
    const size_t idx = static_cast<size_t>(selected - 1);
    if (idx == 0) {
      if (pnl.browser.cwd.empty()) {
        m_client->disconnect_browser(id);
        pnl.view_selected = Panel::PANEL_CLIENTS;
        refresh_panel(id);
      } else {
        const auto parent = pnl.browser.cwd.parent_path();
        pnl.view_selected = Panel::PANEL_WAITING;
        refresh_panel(id);
        m_client->cd(id, parent.string());
      }
    } else if (idx < pnl.browser.metas.size() && S_ISDIR(pnl.browser.metas[idx].mode)) {
      const auto next_path = pnl.browser.cwd / pnl.browser.basenames[idx];
      pnl.view_selected = Panel::PANEL_WAITING;
      refresh_panel(id);
      m_client->cd(id, next_path.string());
    }
  }
}

RemoteDentries ClientGUI::Panel::Browser::collect_selected_dentries(const Fl_Multi_Browser *list_widget) const {
  RemoteDentries entries = {client_id, cwd.string(), {}};

  if (list_widget) {
    for (int line = 2; line <= list_widget->size(); ++line) {
      if (list_widget->selected(line)) {
        const size_t idx = static_cast<size_t>(line - 1);
        if (idx < basenames.size()) {
          entries.dentries.push_back(basenames[idx]);
        }
      }
    }
  }

  if (entries.dentries.empty()) {
    const int active = list_widget ? list_widget->value() : 0;
    if (active <= 1) {
      if (basenames.size() > 1) {
        entries.dentries.assign(std::next(basenames.cbegin()), basenames.cend());
      }
    } else {
      const size_t idx = static_cast<size_t>(active - 1);
      if (idx < basenames.size()) {
        entries.dentries.push_back(basenames[idx]);
      }
    }
  }
  return entries;
}

bool ClientGUI::prepare_copy_payload(bool toggle_direction) {
  if (m_panels[0].view_selected != Panel::PANEL_BROWSER || m_panels[1].view_selected != Panel::PANEL_BROWSER) {
    fl_alert("Two clients must be opened to be able to copy.");
    return false;
  }

  auto &left = m_panels[0].browser;
  auto &right = m_panels[1].browser;

  if (left.basenames.size() <= 1 && right.basenames.size() <= 1) {
    fl_alert("Both directories are empty.");
    return false;
  }

  if (!toggle_direction) {
    m_copy.direction = (m_active_panel == 1);
  } else if (left.basenames.size() <= 1) {
    Log.warn("Left is empty, can only be destination");
    m_copy.direction = true;
  } else if (right.basenames.size() <= 1) {
    Log.warn("Right is empty, can only be destination");
    m_copy.direction = false;
  } else {
    m_copy.direction = !m_copy.direction;
  }

  const UiBrowserId src_id = m_copy.direction ? 1 : 0;
  const UiBrowserId dst_id = m_copy.direction ? 0 : 1;

  m_copy.src = m_panels[src_id].browser.collect_selected_dentries(m_panels[src_id].list);
  m_copy.dst = {m_panels[dst_id].browser.client_id, m_panels[dst_id].browser.cwd.string()};

  if (m_copy.src.dentries.empty()) {
    fl_alert("No entries selected to copy.");
    return false;
  }
  return true;
}

void ClientGUI::on_help() {
  fl_message(
      "Remy GUI\n\n"
      "Double-click or press Enter on a client to connect.\n"
      "Double-click or press Enter on '..' to go up or disconnect.\n"
      "Multi-select: Ctrl+click or Shift+click.\n"
      "Drag the divider between panels to resize.\n\n"
      "Shortcuts:\n"
      "  F1  Show help\n"
      "  n   Set client name\n"
      "  c   Copy selected items\n"
      "  r   Reload clients and directories\n"
      "  =   Reset panels\n"
      "  g   Toggle logs\n"
      "  q   Quit");
}

void ClientGUI::on_set_name() {
  if (!m_client) {
    return;
  }
  const char *res = fl_input("Enter new client name:");
  if (!res) {
    return;
  }
  std::string new_name(res);
  utils::trim_end(new_name);
  if (new_name.empty()) {
    fl_alert("Client name cannot be empty");
    return;
  }
  m_client->set_new_name(new_name);
}

void ClientGUI::on_copy() {
  if (!m_client) {
    return;
  }
  if (!prepare_copy_payload(false)) {
    return;
  }
  m_copy.state = CopyDialog::COPY_DIALOG;
  refresh_copy_dialog();
  m_copy.window->show();
}

void ClientGUI::on_copy_proceed() {
  if (!m_client) {
    return;
  }
  m_client->request_copy(m_copy.src, m_copy.dst);
  m_copy.progress_info = WatcherInfo{.files_all = 1};
  m_copy.state = CopyDialog::COPY_PROGRESS;
  refresh_copy_dialog();
}

void ClientGUI::on_copy_close() {
  const bool was_completed = (m_copy.state == CopyDialog::COPY_COMPLETED);
  m_copy.state = CopyDialog::COPY_DIALOG;
  if (m_copy.window) {
    m_copy.window->hide();
  }
  if (was_completed) {
    on_reload();
  }
}

void ClientGUI::on_reload() {
  if (!m_client) {
    return;
  }
  m_client->request_clients_list();
  for (UiBrowserId id = 0; id < m_panels.size(); ++id) {
    if (m_panels[id].view_selected == Panel::PANEL_BROWSER) {
      m_client->cd(id, m_panels[id].browser.cwd.string());
    }
  }
  refresh_status();
}

void ClientGUI::on_quit() {
  if (m_copy.window) {
    m_copy.window->hide();
  }
  if (m_window) {
    m_window->hide();
  }
}

int ClientGUI::handle_global_shortcut(int event) {
  if (event != FL_SHORTCUT || !s_instance || Fl::modal() != nullptr) {
    return 0;
  }
  const int key = Fl::event_key();
  if (key == FL_F + 1) {
    s_instance->on_help();
    return 1;
  }
  if (key == 'n') {
    s_instance->on_set_name();
    return 1;
  }
  if (key == 'c') {
    s_instance->on_copy();
    return 1;
  }
  if (key == 'r') {
    s_instance->on_reload();
    return 1;
  }
  if (key == '=') {
    s_instance->reset_panels();
    return 1;
  }
  if (key == 'g') {
    s_instance->toggle_logs();
    return 1;
  }
  if (key == 'q') {
    s_instance->on_quit();
    return 1;
  }
  return 0;
}

void ClientGUI::update_clients(const ClientsListPayload &clients) {
  post_ui([this, clients] {
    Log.info("Got clients list");
    m_clients.ids.clear();
    m_clients.names.clear();
    m_clients.pretty_names.clear();
    for (const auto &[id, name] : clients) {
      m_clients.ids.push_back(id);
      m_clients.names.push_back(name);
      m_clients.pretty_names.push_back(std::format("{} ({})", name, id));
    }
    for (UiBrowserId id = 0; id < m_panels.size(); ++id) {
      if (m_panels[id].view_selected == Panel::PANEL_CLIENTS) {
        refresh_panel(id);
      }
    }
    refresh_status();
  });
}

void ClientGUI::update_name(ClientName &&name) {
  post_ui([this, new_name = std::move(name)]() mutable {
    Log.info("Name updated");
    m_pretty_name = std::format("Client name: {}", new_name);
    refresh_status();
  });
}

void ClientGUI::show_dents(UiBrowserId id, PathDentsPayload &&payload) {
  post_ui([this, id, payload = std::move(payload)]() mutable {
    if (id >= m_panels.size()) {
      return;
    }
    auto &panel = m_panels[id];
    auto &browser = panel.browser;
    auto [path, dents_] = std::move(payload);

    panel.view_selected = Panel::PANEL_BROWSER;
    if (!dents_.has_value()) {
      auto msg = Log.warn("cd to '{}' failed", path);
      refresh_panel(id);
      fl_alert("%s", msg.c_str());
      return;
    }

    Log.info("UI: updating dentries");
    auto dents = std::move(*dents_);

    browser.pretty_cwd = browser.name + ":" + path;
    browser.cwd = std::move(path);

    browser.basenames.resize(1);
    browser.metas.resize(1);
    std::sort(dents.begin(), dents.end(), [](const Dentry &first, const Dentry &second) {
      if ((first.metainfo.mode & S_IFMT) != (second.metainfo.mode & S_IFMT)) {
        if (S_ISDIR(first.metainfo.mode)) {
          return true;
        }
        if (S_ISDIR(second.metainfo.mode)) {
          return false;
        }
      }
      return (first.basename <=> second.basename) <= 0;
    });
    for (auto &[name, meta] : dents) {
      browser.basenames.emplace_back(std::move(name));
      browser.metas.emplace_back(std::move(meta));
    }

    refresh_panel(id);
    refresh_status();
  });
}

void ClientGUI::show_warning(std::string &&err_msg) {
  post_ui([this, msg = std::move(err_msg)]() mutable {
    append_log_line("[WARN] " + msg);
    fl_alert("%s", msg.c_str());
  });
}

void ClientGUI::critical_error(std::string &&err_msg) {
  post_ui([this, msg = std::move(err_msg)]() mutable {
    append_log_line("[CRIT] " + msg);
    fl_alert("Critical error: %s", msg.c_str());
    on_quit();
  });
}

void ClientGUI::browser_error(UiBrowserId id) {
  post_ui([this, id] {
    if (id >= m_panels.size()) {
      return;
    }
    auto &panel = m_panels[id];
    const auto msg = std::format("Client {} unexpectedly disconnected", panel.browser.name);
    panel.view_selected = Panel::PANEL_CLIENTS;
    refresh_panel(id);
    fl_alert("%s", msg.c_str());
  });
}

void ClientGUI::update_watcher_info(std::optional<WatcherInfo> &&info) {
  post_ui([this, new_info = std::move(info)]() mutable {
    if (!new_info.has_value()) {
      Log.err("Copying process failed");
      m_copy.state = CopyDialog::COPY_FAILED;
      refresh_copy_dialog();
      return;
    }
    m_copy.progress_info = std::move(*new_info);
    if (m_copy.progress_info.files_completed != m_copy.progress_info.files_all) {
      m_copy.state = CopyDialog::COPY_PROGRESS;
    } else {
      m_copy.state = CopyDialog::COPY_COMPLETED;
    }
    refresh_copy_dialog();
  });
}

void ClientGUI::show_delete_result(std::string &&msg) {
  post_ui([this, msg = std::move(msg)]() mutable {
    on_reload();
    fl_message("%s", msg.c_str());
  });
}

void ClientGUI::show_mkdir_result(std::string &&msg) {
  post_ui([this, msg = std::move(msg)]() mutable {
    on_reload();
    fl_message("%s", msg.c_str());
  });
}

void ClientGUI::log(LogLevel, std::string_view msg) {
  if (!m_window) {
    m_pending_logs.emplace_back(msg);
    return;
  }
  post_ui([this, line = std::string(msg)] { append_log_line(line); });
}

}  // namespace remy
