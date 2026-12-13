#pragma once

#include <chrono>
#include <filesystem>
#include <system_error>
#include <fstream>
#include <memory>
#include <mutex>

#include "MaaFramework/MaaAPI.h"
#include "MaaFramework/MaaMsg.h"
#include "MaaUtils/Logger.h"
#include "ProjectInterface/Types.h"

MAA_PROJECT_INTERFACE_NS_BEGIN

class RunTrace
{
public:
    RunTrace(MaaTasker* tasker, const RuntimeParam::TraceParam& options)
        : tasker_(tasker)
        , options_(options)
    {
    }

    bool attach()
    {
        const auto now = std::chrono::system_clock::now().time_since_epoch().count();
        std::error_code error;
        std::filesystem::create_directories(options_.directory, error);
        if (error) {
            return false;
        }
        // A run directory must be unique: retry with a suffix when the clock tick is reused.
        bool created = false;
        for (int suffix = 0; suffix < 1000 && !created; ++suffix) {
            auto name = "run-" + std::to_string(now);
            if (suffix > 0) {
                name += "-" + std::to_string(suffix);
            }
            directory_ = options_.directory / name;
            created = std::filesystem::create_directory(directory_, error);
            if (error) {
                return false;
            }
        }
        if (!created) {
            return false;
        }
#ifndef _WIN32
        // Traces contain screenshots and pipeline details; keep them owner-only. Files inside stay unreachable to others.
        std::filesystem::permissions(directory_, std::filesystem::perms::owner_all, std::filesystem::perm_options::replace, error);
        if (error) {
            return false;
        }
#endif
        events_.open(directory_ / "events.jsonl", std::ios::binary);
        return events_.is_open() && MaaTaskerAddSink(tasker_, on_event, this) != MaaInvalidId
               && MaaTaskerAddContextSink(tasker_, on_event, this) != MaaInvalidId;
    }

private:
    static void MAA_CALL on_event(void*, const char* message, const char* details_json, void* context) noexcept
    {
        auto& trace = *static_cast<RunTrace*>(context);
        try {
            trace.record(message, details_json);
        }
        catch (...) {
            LogError << "Failed to record a run trace event";
        }
    }

    void record(const char* message, const char* details_json)
    {
        if (!message || !details_json) {
            return;
        }
        auto details = json::parse(details_json);
        if (!details) {
            return;
        }
        std::lock_guard lock(mutex_);
        const std::string_view name = message;
        if ((options_.raw || options_.draws) && name.starts_with("Node.Recognition.") && name != MaaMsg_Node_Recognition_Starting) {
            if (const auto reco_id = details->find<MaaRecoId>("reco_id"); reco_id && *reco_id != MaaInvalidId) {
                save_images(*reco_id);
            }
        }
        events_ << json::value { { "message", message }, { "details", std::move(*details) } }.dumps() << '\n' << std::flush;
        if (!events_) {
            LogError << "Failed to write a run trace event";
        }
    }

    void save_images(MaaRecoId id) const
    {
        const std::unique_ptr<MaaImageBuffer, decltype(&MaaImageBufferDestroy)> raw(
            options_.raw ? MaaImageBufferCreate() : nullptr,
            MaaImageBufferDestroy);
        const std::unique_ptr<MaaImageListBuffer, decltype(&MaaImageListBufferDestroy)> draws(
            options_.draws ? MaaImageListBufferCreate() : nullptr,
            MaaImageListBufferDestroy);
        if (!MaaTaskerGetRecognitionDetail(tasker_, id, nullptr, nullptr, nullptr, nullptr, nullptr, raw.get(), draws.get())) {
            return;
        }

        const auto name = "reco-" + std::to_string(id);
        if (raw) {
            save_image(raw.get(), name + "-raw.png");
        }
        if (draws) {
            for (MaaSize i = 0; i < MaaImageListBufferSize(draws.get()); ++i) {
                save_image(MaaImageListBufferAt(draws.get(), i), name + "-draw-" + std::to_string(i) + ".jpg");
            }
        }
    }

    void save_image(const MaaImageBuffer* image, const std::string& filename) const
    {
        if (!image || MaaImageBufferIsEmpty(image)) {
            return;
        }
        const auto* data = MaaImageBufferGetEncoded(image);
        const auto size = MaaImageBufferGetEncodedSize(image);
        if (!data || !size) {
            return;
        }
        std::ofstream output(directory_ / filename, std::ios::binary);
        output.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
        if (!output) {
            LogError << "Failed to write a run trace image";
        }
    }

    MaaTasker* tasker_;
    RuntimeParam::TraceParam options_;
    std::filesystem::path directory_;
    std::ofstream events_;
    std::mutex mutex_;
};

MAA_PROJECT_INTERFACE_NS_END
