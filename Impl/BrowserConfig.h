#pragma once

#include <boost/regex.hpp>
#include <string_view>

#include "ProjectInterface/Types.h"

MAA_PROJECT_INTERFACE_NS_BEGIN

using BrowserConnection = InterfaceData::Controller::BrowserConfig::Connection;

inline bool is_browser_endpoint(const std::string& address)
{
    static const boost::regex pattern(R"(^(http://[^/@?#\s]+(/(json/version)?)?|ws://[^/@?#\s]+/devtools/browser(/[^#\s]+)?)$)");
    return address.find('\0') == std::string::npos && boost::regex_match(address, pattern);
}

inline std::string_view browser_connection_name(BrowserConnection connection)
{
    switch (connection) {
    case BrowserConnection::Attach:
        return "Attach";
    case BrowserConnection::Endpoint:
        return "Endpoint";
    case BrowserConnection::Launch:
        return "Launch";
    }
    return { };
}

inline MaaBrowserConnection make_browser_connection(const RuntimeParam::BrowserParam& browser)
{
    MaaBrowserConnection options { };
    if (browser.project.connection == BrowserConnection::Launch) {
        options.mode = MaaBrowserConnectionMode_Launch;
        options.url = browser.project.url->c_str();
        options.executable = browser.executable.empty() ? nullptr : browser.executable.c_str();
        options.headless = browser.project.headless.value_or(false);
        options.width = browser.project.width.value_or(0);
        options.height = browser.project.height.value_or(0);
    }
    else if (browser.project.connection == BrowserConnection::Endpoint) {
        options.mode = MaaBrowserConnectionMode_Endpoint;
        options.endpoint = browser.endpoint.c_str();
    }
    else {
        options.mode = MaaBrowserConnectionMode_Attach;
    }
    options.user_data_dir = browser.user_data_dir.empty() ? nullptr : browser.user_data_dir.c_str();
    return options;
}

inline MaaBrowserInputMethod browser_input(const RuntimeParam::BrowserParam& browser)
{
    return browser.project.input == RuntimeParam::BrowserParam::ProjectConfig::Input::Touch ? MaaBrowserInputMethod_Touch
                                                                                            : MaaBrowserInputMethod_Mouse;
}

inline json::object make_browser_profile(const RuntimeParam::BrowserParam& browser)
{
    json::object profile {
        { "connection", std::string(browser_connection_name(browser.project.connection)) },
        { "input", browser_input(browser) == MaaBrowserInputMethod_Touch ? "Touch" : "Mouse" },
    };
    if (browser.project.connection == BrowserConnection::Launch) {
        profile["url"] = *browser.project.url;
        profile["headless"] = browser.project.headless.value_or(false);
        if (browser.project.width) {
            profile["width"] = *browser.project.width;
            profile["height"] = *browser.project.height;
        }
        if (!browser.executable.empty()) {
            profile["executable"] = browser.executable;
        }
    }
    else if (!browser.target_id.empty()) {
        profile["target_id"] = browser.target_id;
    }
    if (!browser.endpoint.empty()) {
        profile["endpoint"] = browser.endpoint;
    }
    if (!browser.user_data_dir.empty()) {
        profile["user_data_dir"] = browser.user_data_dir;
    }
    return profile;
}

inline RuntimeParam::BrowserParam
    resolve_browser(const std::optional<RuntimeParam::BrowserParam::ProjectConfig>& configured, const std::optional<json::object>& saved)
{
    RuntimeParam::BrowserParam result;
    if (configured) {
        result.project = *configured;
    }
    const auto mode = browser_connection_name(result.project.connection);
    const bool same_mode = saved && saved->get("connection", "Attach") == mode;
    if (mode == "Endpoint") {
        result.endpoint = result.project.endpoint.value_or(same_mode ? saved->get("endpoint", "") : "");
        if (same_mode && result.endpoint == saved->get("endpoint", "")) {
            result.target_id = saved->get("target_id", "");
        }
    }
    else if (same_mode) {
        result.user_data_dir = saved->get("user_data_dir", "");
        if (mode == "Launch") {
            result.executable = saved->get("executable", "");
        }
        else {
            result.target_id = saved->get("target_id", "");
        }
    }
    return result;
}

MAA_PROJECT_INTERFACE_NS_END
