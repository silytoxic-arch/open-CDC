#pragma once

#include "core/Diagnostic.h"
#include "core/Progress.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <optional>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace opencdc::engine::detail {

struct JsonDocumentProblem {
    std::string message;
    std::size_t offset = 0;
    bool duplicateField = false;
};

template <typename Json, typename Cancellation = CancellationToken>
JsonDocumentProblem parseUniqueJson(std::string_view text, Json& root, const Cancellation& cancel = {}) {
    struct ObjectFields {
        std::unordered_set<std::string> seen;
        std::optional<std::string> duplicate;
    };
    using Event = typename Json::parse_event_t;
    std::vector<ObjectFields> objects;
    JsonDocumentProblem problem;
    try {
        root = Json::parse(text, [&](int, Event event, Json& value) {
            cancel.checkpoint();
            // The parser decodes escapes before emitting a key. Check it
            // before the object representation can overwrite an earlier value.
            if (event == Event::object_start) {
                objects.emplace_back();
            }
            else if (event == Event::key) {
                auto& object = objects.back();
                const auto& key = value.template get_ref<const std::string&>();
                if (!object.seen.insert(key).second && !object.duplicate)
                    object.duplicate = key;
            }
            else if (event == Event::object_end) {
                if (const auto& key = objects.back().duplicate; key && problem.message.empty())
                    problem = {"duplicate JSON field '" + *key + "'", value.start_pos(), true};
                objects.pop_back();
            }
            return true;
        });
    }
    catch (const nlohmann::json::exception& e) {
        return {std::string("invalid JSON: ") + e.what()};
    }
    return problem;
}

inline SourceLocation jsonDocumentLocation(const std::string& file, std::string_view text, std::size_t offset) {
    const auto prefix = text.substr(0, offset <= text.size() ? offset : 0);
    const auto last = prefix.rfind('\n');
    return {file, static_cast<std::uint32_t>(std::ranges::count(prefix, '\n') + 1),
            static_cast<std::uint32_t>(last == std::string_view::npos ? prefix.size() + 1 : prefix.size() - last)};
}

} // namespace opencdc::engine::detail
