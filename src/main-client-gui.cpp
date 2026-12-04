#include <boost/program_options.hpp>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <iostream>
#include <memory>
#include <optional>
#include <string>

#include "remy/client.hpp"
#include "remy/logger.hpp"
#include "remy/view-client-gui.hpp"

using namespace boost;

namespace {

void print_help(const program_options::options_description &desc) {
  std::cerr << desc;
#if defined(GIT_REVISION)
  std::cerr << "Revision: " << GIT_REVISION << std::endl;
#endif
}

std::optional<int> parse_opts(int argc, const char *argv[], remy::Config &conf) {
  using namespace boost::program_options;
  options_description desc{"Remy GUI client"};
  std::string dir;

  // clang-format off
  desc.add_options()
      ("help,h", "Help screen")
      ("addr,a", value<std::string>(&conf.addr)->default_value("127.0.0.1"), "Addr")
      ("port,p", value<uint16_t>(&conf.port)->default_value(remy::REMY_DEFAULT_PORT), "Port")
      ("dir,C", value<std::string>(&dir), "Directory")
      ("log-file,o", value<std::string>(&conf.log_path), "Log file");
  // clang-format on

  parsed_options parsed_options = command_line_parser{argc, argv}.options(desc).allow_unregistered().run();

  variables_map vm;
  store(parsed_options, vm);
  notify(vm);

  if (vm.count("help")) {
    print_help(desc);
    return EXIT_SUCCESS;
  }
  if (vm.count("dir")) {
    std::cerr << std::format("INFO: change directory to '{}'\n", dir);
    std::filesystem::current_path(dir);
  }

  return {};
}

}  // namespace

int main(int argc, const char *argv[]) {
  try {
    remy::Config conf;
    if (auto ret = parse_opts(argc, argv, conf); ret.has_value()) {
      return *ret;
    }

    std::shared_ptr<remy::FileLogWriter> file_log;
    if (!conf.log_path.empty()) {
      file_log = std::make_shared<remy::FileLogWriter>(conf.log_path);
      remy::Log.addObserver(file_log);
    }

    auto client_net = std::make_shared<remy::ClientNet>(conf);
    auto gui = std::make_shared<remy::ClientGUI>(client_net);
    remy::Log.addObserver(gui);

    auto l = remy::Log.guard("Remy GUI client");
    gui->run();
  } catch (const std::exception &e) {
    std::cerr << "Error: " << e.what() << std::endl;
    return EXIT_FAILURE;
  } catch (...) {
    std::cerr << "Unknown error" << std::endl;
    return EXIT_FAILURE;
  }

  return EXIT_SUCCESS;
}
