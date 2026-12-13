#include <charconv>
#include <csignal>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string_view>

#include "MaaFramework/MaaAPI.h"
#include "MaaToolkit/MaaToolkitAPI.h"

#include "MaaUtils/Platform.h"
#include "MaaUtils/Runtime.h"

#include "interactor.h"

#ifdef _WIN32
#include "MaaUtils/SafeWindows.hpp"
#endif

namespace
{
constinit MAA_PROJECT_INTERFACE_NS::RunCancellation cancellation;
}

void request_windows_emulate_vt100()
{
    // copy from https://github.com/ArthurSonzogni/FTXUI/commit/22afacc28badb35680e7fe03461680c52acbe507
#if defined(_WIN32)

    // Enable VT processing on stdout and stdin
    auto stdout_handle = GetStdHandle(STD_OUTPUT_HANDLE);

    DWORD out_mode = 0;
    GetConsoleMode(stdout_handle, &out_mode);

    // https://learn.microsoft.com/en-us/windows/console/setconsolemode
    const int enable_virtual_terminal_processing = 0x0004;
    const int disable_newline_auto_return = 0x0008;
    out_mode |= enable_virtual_terminal_processing;
    out_mode |= disable_newline_auto_return;

    SetConsoleMode(stdout_handle, out_mode);
#endif
}

#ifdef _WIN32
BOOL WINAPI console_handler(DWORD event)
{
    return event == CTRL_C_EVENT && cancellation.request(130);
}
#else
extern "C" void sig_handler(int sig)
{
    if (!cancellation.request(128 + sig)) {
        std::_Exit(128 + sig);
    }
}
#endif

int main(int argc, char** argv)
{
#ifdef _WIN32
    SetConsoleCtrlHandler(console_handler, TRUE);
#else
    struct sigaction action { };
    action.sa_handler = sig_handler;
    sigemptyset(&action.sa_mask);
    sigaction(SIGTERM, &action, nullptr);
    sigaction(SIGINT, &action, nullptr);
#endif

    request_windows_emulate_vt100();

    bool directly = false;
    bool wechat_ocr = false;
    std::optional<MAA_PROJECT_INTERFACE_NS::RuntimeParam::IpcParam> ipc;
    MAA_PROJECT_INTERFACE_NS::RuntimeParam::TraceParam trace;
    std::optional<std::size_t> image_cache_bytes;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        directly |= arg == "-d";
        wechat_ocr |= arg == "--wechat-ocr";
        if (arg == "--ipc-connection-file") {
            if (ipc || i + 1 == argc || std::string_view(argv[i + 1]).starts_with("-")) {
                std::cerr << "Specify one file after --ipc-connection-file.\n";
                return 1;
            }
            std::ifstream file(std::filesystem::path(argv[++i]), std::ios::binary);
            constexpr std::size_t max_connection_size = 16 * 1024;
            std::string connection(max_connection_size + 1, '\0');
            file.read(connection.data(), connection.size());
            connection.resize(static_cast<std::size_t>(file.gcount()));
            if (!file.eof() || file.bad() || connection.empty() || connection.find('\0') != std::string::npos) {
                std::cerr << "Could not read a valid IPC connection file (maximum 16 KiB).\n";
                return 1;
            }
            ipc = MAA_PROJECT_INTERFACE_NS::RuntimeParam::IpcParam { std::move(connection) };
        }
        else if (arg == "--trace-dir") {
            if (!trace.directory.empty() || i + 1 == argc || std::string_view(argv[i + 1]).starts_with("-")) {
                std::cerr << "Specify one directory after --trace-dir.\n";
                return 1;
            }
            trace.directory = std::filesystem::path(argv[++i]);
            if (trace.directory.empty()) {
                std::cerr << "Trace directory must not be empty.\n";
                return 1;
            }
        }
        else if (arg == "--trace-image-cache-bytes") {
            if (image_cache_bytes || i + 1 == argc) {
                std::cerr << "Specify one byte count after --trace-image-cache-bytes.\n";
                return 1;
            }
            std::string_view value = argv[++i];
            std::size_t bytes = 0;
            const auto end = value.data() + value.size();
            const auto result = std::from_chars(value.data(), end, bytes);
            if (result.ec != std::errc() || result.ptr != end) {
                std::cerr << "Trace image cache size must be a nonnegative integer.\n";
                return 1;
            }
            image_cache_bytes = bytes;
        }
        else {
            trace.raw |= arg == "--trace-raw";
            trace.draws |= arg == "--trace-draws";
        }
    }
    if (wechat_ocr && !MAA_PROJECT_INTERFACE_NS::Runner::supports_wechat_ocr()) {
        std::cerr << "--wechat-ocr is only supported on Windows x64 and Linux x64.\n";
        return 1;
    }

    std::string user_path = MAA_NS::path_to_utf8_string(MAA_NS::library_dir());
    std::string resource_path = MAA_NS::path_to_utf8_string(MAA_NS::library_dir());

    MaaToolkitConfigInitOption(user_path.c_str(), "{}");

    if (trace.directory.empty() && (trace.raw || trace.draws || image_cache_bytes)) {
        std::cerr << "Trace image options require --trace-dir.\n";
        return 1;
    }

    std::optional<MAA_PROJECT_INTERFACE_NS::RuntimeParam::TraceParam> trace_param;
    if (!trace.directory.empty()) {
        bool capture_config = true;
        if (!MaaGlobalSetOption(MaaGlobalOption_CaptureConfig, &capture_config, sizeof(capture_config))
            || !MaaGlobalSetOption(MaaGlobalOption_RecoImageRaw, &trace.raw, sizeof(trace.raw))
            || !MaaGlobalSetOption(MaaGlobalOption_RecoImageDraws, &trace.draws, sizeof(trace.draws))
            || (image_cache_bytes
                && !MaaGlobalSetOption(MaaGlobalOption_RecoImageCacheBytes, &*image_cache_bytes, sizeof(*image_cache_bytes)))) {
            std::cerr << "Failed to configure MaaFramework tracing.\n";
            return 1;
        }
        trace_param = std::move(trace);
    }

    Interactor interactor(user_path, &cancellation, wechat_ocr, std::move(ipc), std::move(trace_param));

    if (!interactor.load(resource_path)) {
        return -1;
    }
    if (directly) {
        interactor.print_config();
        const bool result = interactor.run();
        // Note: run() returning true may also mean an elevated instance was started;
        // in either case, we exit the current process gracefully.
        const int exit_code = cancellation.exit_code();
        return exit_code ? exit_code : (result ? 0 : -1);
    }

    const bool result = interactor.interact();
    const int exit_code = cancellation.exit_code();
    return exit_code ? exit_code : (result ? 0 : -1);
}
