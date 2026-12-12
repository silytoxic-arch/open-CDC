#include "gui/ProjectInputRead.h"
#include "../TestUtil.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <fcntl.h>
#include <future>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>

using namespace opencdc;
using namespace opencdc::gui::detail;
using namespace std::chrono_literals;

namespace {
template<class Predicate>
bool until(Predicate predicate, std::chrono::milliseconds timeout = 3000ms) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    do {
        if (predicate())
            return true;
        std::this_thread::sleep_for(2ms);
    } while (std::chrono::steady_clock::now() < deadline);
    return predicate();
}

struct ReadJob {
    std::shared_ptr<CancellationToken> token = std::make_shared<CancellationToken>();
    std::shared_ptr<std::atomic<bool>> waiting = std::make_shared<std::atomic<bool>>(false);
    std::future<Result<std::string>> future;
};

struct InputFixture {
    test::TempDir dir;
    struct Pipe {
        std::filesystem::path path, alias;
        int writer = -1;
    };
    std::vector<Pipe> pipes;
    std::vector<std::unique_ptr<ReadJob>> jobs;

    ~InputFixture() {
        for (const auto& job : jobs)
            job->token->cancel();
        for (std::size_t i = 0; i < pipes.size(); ++i)
            release(i);
        (void)until([] {return projectInputReadState().active == 0;}, 2000ms);
        for (const auto& pipe : pipes)
            if (pipe.writer >= 0)
                ::close(pipe.writer);
        for (const auto& job : jobs)
            if (job->future.valid())
                job->future.wait();
    }

    std::size_t pipe(const std::string& name) {
        const auto path = dir.path() / name;
        REQUIRE(::mkfifo(path.c_str(), 0600) == 0);
        const auto alias = dir.path() / ("release-" + std::to_string(pipes.size()));
        std::filesystem::create_hard_link(path, alias);
        pipes.push_back({path, alias, -1});
        return pipes.size() - 1;
    }
    void release(std::size_t index) {
        auto& pipe = pipes[index];
        if (pipe.writer < 0)
            pipe.writer = ::open(pipe.alias.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
    }
    ReadJob& read(const std::filesystem::path& path) {
        auto job = std::make_unique<ReadJob>();
        job->future = std::async(std::launch::async, [path, token = job->token, waiting = job->waiting] {
            return readProjectInput(path, token, [waiting] {waiting->store(true);});
        });
        jobs.push_back(std::move(job));
        return *jobs.back();
    }
};

void blocked(ReadJob& job) {
    REQUIRE(until([&] {return job.waiting->load();}, 5000ms));
}
void cancel(ReadJob& job) {
    job.token->cancel();
    REQUIRE(job.future.wait_for(3s) == std::future_status::ready);
    CHECK_THROWS_AS(job.future.get(), OperationCancelled);
}
void contents(ReadJob& job, const std::string& expected) {
    REQUIRE(job.future.wait_for(3s) == std::future_status::ready);
    const auto value = job.future.get();
    REQUIRE(value.ok());
    CHECK(value.value() == expected);
}
} // namespace

TEST_CASE("Repeated cancelled input waiters preserve unrelated read capacity", "[project-input-read]") {
    InputFixture io;
    const auto pipe = io.pipe("waiting.f");
    const auto path = io.pipes[pipe].path;
    auto& original = io.read(path);
    blocked(original);
    cancel(original);
    for (int attempt = 0; attempt < 6; ++attempt) {
        auto& retry = io.read(path);
        CHECK(retry.future.wait_for(100ms) == std::future_status::timeout);
        CHECK(projectInputReadState().active == 1);
        cancel(retry);
    }
    auto& readable = io.read(io.dir.write("readable.f", "current contents\n"));
    contents(readable, "current contents\n");
    CHECK(projectInputReadState().active == 1);
    io.release(pipe);
    REQUIRE(until([] {return projectInputReadState().active == 0;}));
}

TEST_CASE("Folder selection reads a replacement inode while the old open remains pending", "[project-input-read]") {
    InputFixture io;
    const auto pipe = io.pipe("waiting.f");
    const auto path = io.pipes[pipe].path;
    auto& original = io.read(path);
    blocked(original);
    cancel(original);
    std::filesystem::remove(path);
    io.dir.write("waiting.f", "new inode\n");
    allowFreshProjectInputRead(path);
    auto& fresh = io.read(path);
    contents(fresh, "new inode\n");
    CHECK(projectInputReadState().active == 1);
    auto& reload = io.read(path);
    contents(reload, "new inode\n");
    CHECK(projectInputReadState().active == 1);
    io.release(pipe);
    REQUIRE(until([] {return projectInputReadState().active == 0;}));
}

TEST_CASE("A retired read completing late cannot erase a newer wait", "[project-input-read]") {
    InputFixture io;
    const auto first = io.pipe("waiting.f");
    const auto path = io.pipes[first].path;
    auto& original = io.read(path);
    blocked(original);
    cancel(original);
    allowFreshProjectInputRead(path);
    std::filesystem::remove(path);
    const auto second = io.pipe("waiting.f");
    auto& newer = io.read(path);
    blocked(newer);
    CHECK(projectInputReadState().active == 2);
    io.release(first);
    REQUIRE(until([] {return projectInputReadState().active == 1;}));
    auto& retry = io.read(path);
    CHECK(retry.future.wait_for(100ms) == std::future_status::timeout);
    CHECK(projectInputReadState().active == 1);
    cancel(retry);
    cancel(newer);
    io.release(second);
    REQUIRE(until([] {return projectInputReadState().active == 0;}));
}

TEST_CASE("Retired OS reads retain capacity until their calls complete", "[project-input-read]") {
    InputFixture io;
    for (int i = 0; i < 4; ++i) {
        const auto pipe = io.pipe("waiting-" + std::to_string(i) + ".f");
        const auto path = io.pipes[pipe].path;
        auto& read = io.read(path);
        blocked(read);
        cancel(read);
        allowFreshProjectInputRead(path);
    }
    const auto path = io.dir.write("readable.f", "readable\n");
    auto& rejected = io.read(path);
    REQUIRE(rejected.future.wait_for(3s) == std::future_status::ready);
    const auto result = rejected.future.get();
    REQUIRE_FALSE(result.ok());
    CHECK(result.error().code == "PRJ-OPEN");
    CHECK(projectInputReadState().active == 4);
    io.release(0);
    REQUIRE(until([] {return projectInputReadState().active == 3;}));
    auto& retry = io.read(path);
    contents(retry, "readable\n");
    CHECK(projectInputReadState().active == 3);
}
