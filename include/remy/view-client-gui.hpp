#pragma once

#include <array>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "remy/common.hpp"
#include "remy/logger.hpp"
#include "remy/view-client-iface.hpp"

class Fl_Box;
class Fl_Button;
class Fl_Double_Window;
class Fl_Group;
class Fl_Multi_Browser;
class Fl_Progress;
class Fl_Text_Buffer;
class Fl_Text_Display;
class Fl_Tile;

namespace remy {

class ClientNet;

/**
 * FLTK-based GUI client implementation wired to ClientNet.
 */
class ClientGUI final : public IClientUI, public DistLog::Observer {
 public:
  explicit ClientGUI(std::shared_ptr<ClientNet> client);
  ~ClientGUI() override;

  void run() override;

  // Callbacks invoked by ClientNet (from network thread)
  void update_clients(const ClientsListPayload &clients) override;
  void update_name(ClientName &&name) override;
  void show_dents(UiBrowserId id, PathDentsPayload &&path) override;
  void show_warning(std::string &&err_msg) override;
  void critical_error(std::string &&err_msg) override;
  void browser_error(UiBrowserId id) override;
  void update_watcher_info(std::optional<WatcherInfo> &&info) override;
  void show_delete_result(std::string &&msg) override;
  void show_mkdir_result(std::string &&msg) override;

  void log(LogLevel level, std::string_view msg) override;

 private:
  struct ClientsInfo {
    std::vector<ClientId> ids;
    std::vector<ClientName> names;
    std::vector<std::string> pretty_names;
  };

  struct Panel {
    static constexpr int PANEL_CLIENTS = 0;
    static constexpr int PANEL_BROWSER = 1;
    static constexpr int PANEL_WAITING = 2;

    int view_selected = PANEL_CLIENTS;
    int client_menu_index = 0;

    struct Browser {
      ClientId client_id = 0;
      std::string name;
      std::filesystem::path cwd;
      std::string pretty_cwd;
      std::vector<std::string> basenames = {".."};
      std::vector<FileMetainfo> metas;

      RemoteDentries collect_selected_dentries(const Fl_Multi_Browser *list_widget) const;
    } browser;

    Fl_Group *group = nullptr;
    Fl_Box *header = nullptr;
    Fl_Multi_Browser *list = nullptr;
  };

  struct PanelCallbackCtx {
    ClientGUI *gui = nullptr;
    UiBrowserId panel_id = 0;
  };

  struct CopyDialog {
    enum State {
      COPY_DIALOG,
      COPY_PROGRESS,
      COPY_COMPLETED,
      COPY_FAILED,
    };

    bool direction = true;  // true = right-to-left
    State state = COPY_DIALOG;
    RemoteDentries src;
    RemoteDentry dst;
    WatcherInfo progress_info{};

    Fl_Double_Window *window = nullptr;

    // Direction / confirmation group
    Fl_Group *confirm_group = nullptr;
    Fl_Box *left_header = nullptr;
    Fl_Box *right_header = nullptr;
    Fl_Box *dir_arrow = nullptr;
    Fl_Text_Display *left_info = nullptr;
    Fl_Text_Display *right_info = nullptr;
    std::unique_ptr<Fl_Text_Buffer> left_buf;
    std::unique_ptr<Fl_Text_Buffer> right_buf;
    Fl_Button *change_dir_btn = nullptr;
    Fl_Button *proceed_btn = nullptr;
    Fl_Button *cancel_btn = nullptr;

    // Progress / result group
    Fl_Group *progress_group = nullptr;
    Fl_Progress *files_bar = nullptr;
    Fl_Progress *total_bar = nullptr;
    Fl_Progress *cur_bar = nullptr;
    Fl_Box *speed_box = nullptr;
    Fl_Box *eta_box = nullptr;
    Fl_Box *cur_file_box = nullptr;
    Fl_Box *status_box = nullptr;
    Fl_Button *ok_btn = nullptr;
  };

  void build_ui();
  void build_copy_dialog();
  void post_ui(std::function<void()> task);
  void refresh_panel(UiBrowserId id);
  void refresh_status();
  void refresh_copy_dialog();
  void reset_panels();
  void toggle_logs();
  void relayout();
  void append_log_line(const std::string &line);

  bool prepare_copy_payload(bool toggle_direction);
  void on_panel_click(UiBrowserId id);
  void on_panel_activate(UiBrowserId id);
  void on_help();
  void on_set_name();
  void on_copy();
  void on_copy_proceed();
  void on_copy_close();
  void on_reload();
  void on_quit();

  static int handle_global_shortcut(int event);

  std::shared_ptr<ClientNet> m_client;
  ClientsInfo m_clients;
  std::string m_pretty_name = "Client name is unknown";
  std::string m_server_label;

  std::array<Panel, 2> m_panels;
  std::array<PanelCallbackCtx, 2> m_panel_ctx;
  UiBrowserId m_active_panel = 0;
  bool m_logs_shown = false;
  std::vector<std::string> m_pending_logs;

  // FLTK widgets (owned by m_window once constructed)
  Fl_Double_Window *m_window = nullptr;
  Fl_Box *m_server_box = nullptr;
  Fl_Tile *m_tile = nullptr;
  Fl_Group *m_status_group = nullptr;
  Fl_Box *m_client_name_box = nullptr;
  Fl_Box *m_attached_box = nullptr;
  Fl_Group *m_buttons_group = nullptr;
  Fl_Text_Display *m_logs_display = nullptr;
  std::unique_ptr<Fl_Text_Buffer> m_logs_buffer;

  CopyDialog m_copy;

  static ClientGUI *s_instance;
};

}  // namespace remy
