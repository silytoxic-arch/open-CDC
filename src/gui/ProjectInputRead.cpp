#include "gui/ProjectInputRead.h"

#include "core/PathUtil.h"

#include <array>
#include <cerrno>
#include <chrono>
#include <dispatch/dispatch.h>
#include <fcntl.h>
#include <future>
#include <map>
#include <mutex>
#include <system_error>
#include <unistd.h>

namespace opencdc::gui::detail {
namespace {
// macOS may wait inside open() for a folder-access decision. Only this
// isolated read can outlive cancellation. It owns the path and token, and
// never touches the controller, a project, or any Qt object.
using ReadTask = std::packaged_task<Result<std::string>()>;
struct PendingRead {
    std::promise<void> completion;
    std::shared_future<void> finished = completion.get_future().share();
};
struct PendingProjectReads {
    std::mutex mutex;
    std::map<std::filesystem::path, std::shared_ptr<PendingRead>> files;
    unsigned active = 0; ///< includes calls retired by an explicit folder selection
};

PendingProjectReads& pendingProjectReads() {
    // An isolated OS open can outlive Qt and static destruction at shutdown.
    // Keep this small, bounded registry alive until process termination.
    static auto* reads = new PendingProjectReads;
    return *reads;
}

} // namespace

Result<std::string> readProjectInput(const std::filesystem::path& file, const std::shared_ptr<CancellationToken>& token,
                                     const std::function<void()>& waiting) {
    using namespace std::chrono_literals;
    token->checkpoint();
    const auto makeRead = [&] {
        return std::make_unique<ReadTask>([file, token]() -> Result<std::string> {
            const auto failure = [&](int reason) {
                std::string message = "cannot read '" + toUtf8(file) + "': " + std::generic_category().message(reason);
                if (reason == EACCES || reason == EPERM)
                    message += ". Check the folder permissions and macOS Privacy & Security > Files and Folders.";
                return Diagnostic{"PRJ-OPEN", Severity::Error, std::move(message), {toUtf8(file)}, {}};
            };
            token->checkpoint();
            struct Input {
                int fd;
                ~Input() {
                    if (fd >= 0)
                        ::close(fd);
                }
            } input{::open(file.c_str(), O_RDONLY | O_CLOEXEC | O_NOCTTY)};
            if (input.fd < 0)
                return failure(errno);
            std::string contents;
            std::array<char, 65536> chunk;
            for (;;) {
                token->checkpoint();
                const auto size = ::read(input.fd, chunk.data(), chunk.size());
                if (size == 0)
                    return contents;
                if (size < 0) {
                    if (errno == EINTR)
                        continue;
                    return failure(errno);
                }
                contents.append(chunk.data(), static_cast<std::size_t>(size));
            }
        });
    };
    const auto notice = std::chrono::steady_clock::now() + 1s;
    bool shown = false;
    const auto waitFor = [&](auto& future) {
        while (future.wait_for(50ms) != std::future_status::ready) {
            token->checkpoint();
            if (!shown && std::chrono::steady_clock::now() >= notice) {
                waiting();
                shown = true;
            }
        }
        token->checkpoint();
    };
    for (;;) {
        token->checkpoint();
        std::shared_ptr<PendingRead> previous;
        std::shared_ptr<PendingRead> pending;
        std::unique_ptr<ReadTask> task;
        auto& reads = pendingProjectReads();
        {
            const std::lock_guard lock(reads.mutex);
            // Use the exact path spelling. Lexical '..' normalization could
            // conflate different files when a component is a symlink.
            if (const auto found = reads.files.find(file); found != reads.files.end()) {
                previous = found->second;
            }
            else {
                if (reads.active >= 4)
                    return Diagnostic{"PRJ-OPEN", Severity::Error,
                                      "Previous file reads are still waiting on macOS. Check pending access prompts and retry.",
                                      {toUtf8(file)}, {}};
                pending = std::make_shared<PendingRead>();
                task = makeRead();
                reads.files.emplace(file, pending);
                ++reads.active;
            }
        }
        if (previous) {
            // Retrying must not stack another blocked open of the same file.
            // Wait only for completion; never reuse another request's bytes,
            // cancellation, errors, or an inode replaced while it was blocked.
            waitFor(previous->finished);
            continue;
        }
        auto bytes = task->get_future();
        auto completed = pending->finished;
        struct Context {
            std::filesystem::path file;
            std::shared_ptr<PendingRead> pending;
            std::unique_ptr<ReadTask> task;
        };
        auto context = std::make_unique<Context>(file, std::move(pending), std::move(task));
        dispatch_async_f(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), context.release(), [](void* raw) {
            std::unique_ptr<Context> work(static_cast<Context*>(raw));
            (*work->task)(); // packaged_task retains exceptions for its own caller
            auto& registry = pendingProjectReads();
            {
                const std::lock_guard lock(registry.mutex);
                if (const auto current = registry.files.find(work->file);
                    current != registry.files.end() && current->second == work->pending)
                    registry.files.erase(current);
                --registry.active;
            }
            work->pending->completion.set_value();
        });
        waitFor(bytes);
        waitFor(completed); // release the slot before parsing the next input
        return bytes.get();
    }
}

void allowFreshProjectInputRead(const std::filesystem::path& file) {
    auto& registry = pendingProjectReads();
    const std::lock_guard lock(registry.mutex);
    // This is only a new read intent after folder selection, not a grant of
    // access. The old OS call still owns its slot until it actually returns.
    registry.files.erase(file);
}

ProjectInputReadState projectInputReadState() {
    auto& registry = pendingProjectReads();
    const std::lock_guard lock(registry.mutex);
    return {registry.active, registry.files.size()};
}

} // namespace opencdc::gui::detail
