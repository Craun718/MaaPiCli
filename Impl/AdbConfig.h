#pragma once

#include "ProjectInterface/Types.h"

MAA_PROJECT_INTERFACE_NS_BEGIN

inline bool apply_modavd_config(RuntimeParam::AdbParam& adb, const Configuration::ModAVDDevice& modavd)
{
    auto config = json::parse(adb.config);
    if (!modavd.valid() || !config || !config->is_object()) {
        return false;
    }
    if (!config->contains("extras")) {
        (*config)["extras"] = json::object { };
    }
    auto& extras = (*config)["extras"];
    if (!extras.is_object()) {
        return false;
    }
    extras["modavd"] = json::object {
        { "enable", true },
        { "path", modavd.path },
        { "console_port", modavd.console_port },
    };
    adb.config = config->dumps();
    adb.screencap |= MaaAdbScreencapMethod_EmulatorExtras;
    adb.input |= MaaAdbInputMethod_EmulatorExtras;
    return true;
}

MAA_PROJECT_INTERFACE_NS_END
