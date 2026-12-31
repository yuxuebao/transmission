// This file Copyright © Mnemosyne LLC.
// It may be used under GPLv2 (SPDX: GPL-2.0-only), GPLv3 (SPDX: GPL-3.0-only),
// or any future license endorsed by Mnemosyne LLC.
// License text can be found in the licenses/ folder.

#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib> // std::abort()
#include <future>
#include <iostream>
#include <thread>
#include <utility>

#include <libtransmission/web.h>

#ifndef _WIN32
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0 // platforms without MSG_NOSIGNAL (e.g. macOS) use SO_NOSIGPIPE
#endif
#endif

#include "test-fixtures.h"

using namespace std::literals;

class WebTest : public ::tr::test::TransmissionTest
{
protected:
    // A tr_web destructor asks its curl thread to stop and then joins it.
    // The request races the thread's decision to sleep, and roughly one
    // run in 1500 lands in the window where the request can be missed.
    // Keep this high enough that a stuck curl thread fails every run.
    static auto constexpr Reps = 10000;

    // How long the reps get before the test calls the curl thread stuck.
    // The slowest CI machines take thirty times longer than the fastest.
    // This only has to be short enough to beat ctest's own timeout.
    static auto constexpr StuckBudget = std::chrono::seconds{ 120 };

    // Run func on a helper thread and end the process if it overruns.
    // A curl thread that never notices the shutdown request leaves the
    // helper blocked in join(), and that helper can't be cancelled.
    // Aborting turns a stalled CI job into a reported failure.
    // func counts the reps it finishes so that the message can tell a
    // stuck curl thread apart from a slow machine.
    template<typename Func>
    static void runWithinBudget(Func&& func)
    {
        auto n_done = std::atomic<int>{};
        auto promise = std::promise<void>{};
        auto future = promise.get_future();
        auto thread = std::thread{ [&n_done, promise = std::move(promise), func = std::forward<Func>(func)]() mutable
                                   {
                                       func(n_done);
                                       promise.set_value();
                                   } };

        if (future.wait_for(StuckBudget) == std::future_status::timeout)
        {
            std::cerr << "tr_web did not finish within " << StuckBudget.count() << " seconds (" << n_done.load()
                      << " reps done)\n";
            thread.detach();
            std::abort();
        }

        thread.join();
    }
};

TEST_F(WebTest, destroyWhileIdleDoesNotHang)
{
    runWithinBudget(
        [](std::atomic<int>& n_done)
        {
            auto mediator = tr_web::Mediator{};

            for (auto i = 0; i < Reps; ++i)
            {
                auto const web = tr_web::create(mediator);
                EXPECT_TRUE(web->is_idle());
                ++n_done;
            }
        });
}

TEST_F(WebTest, startShutdownThenDestroyDoesNotHang)
{
    runWithinBudget(
        [](std::atomic<int>& n_done)
        {
            auto mediator = tr_web::Mediator{};

            for (auto i = 0; i < Reps; ++i)
            {
                auto const web = tr_web::create(mediator);
                web->startShutdown(0ms);
                ++n_done;
            }
        });
}

#ifndef _WIN32
TEST_F(WebTest, maxBodySizeAbortsOversizedResponse)
{
    // Minimal loopback HTTP/1.1 server serving three fixed responses:
    // /large -> 65536 bytes with Content-Length (exceeds 1024-byte limit, curl pre-aborts),
    // /unframed-large -> 65536 bytes without Content-Length (exceeds 1024-byte limit via write callback),
    // /small -> 64 bytes.
    auto const listen_fd = ::socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_GE(listen_fd, 0);

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    ASSERT_EQ(0, ::bind(listen_fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)));
    ASSERT_EQ(0, ::listen(listen_fd, 4));

    socklen_t addr_len = sizeof(addr);
    ASSERT_EQ(0, ::getsockname(listen_fd, reinterpret_cast<sockaddr*>(&addr), &addr_len));
    auto const port = ntohs(addr.sin_port);

    auto server = std::thread{ [listen_fd]()
                               {
                                   auto constexpr TimeoutSec = 10;
                                   for (int i = 0; i < 3; ++i)
                                   {
                                       auto const client_fd = ::accept(listen_fd, nullptr, nullptr);
                                       if (client_fd < 0)
                                       {
                                           return;
                                       }
#ifdef SO_NOSIGPIPE
                                       auto const one = 1;
                                       (void)::setsockopt(client_fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
                                       auto tv = timeval{ .tv_sec = TimeoutSec, .tv_usec = 0 };
                                       (void)::setsockopt(client_fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

                                       std::string req;
                                       auto buf = std::array<char, 1024>{};
                                       while (req.find("\r\n\r\n") == std::string::npos && std::size(req) < 16384)
                                       {
                                           auto const n = ::recv(client_fd, buf.data(), buf.size(), 0);
                                           if (n <= 0)
                                           {
                                               break;
                                           }
                                           req.append(buf.data(), static_cast<size_t>(n));
                                       }

                                       bool const is_small = req.find("/small") != std::string::npos;
                                       bool const is_unframed = req.find("/unframed-large") != std::string::npos;
                                       auto const payload_size = is_small ? size_t{ 64 } : size_t{ 65536 };
                                       std::string header = is_unframed ?
                                           "HTTP/1.1 200 OK\r\nConnection: close\r\n\r\n" :
                                           "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(payload_size) +
                                               "\r\nConnection: close\r\n\r\n";
                                       std::string out = std::move(header);
                                       out.append(payload_size, 'x');

                                       size_t sent = 0;
                                       while (sent < out.size())
                                       {
                                           auto const n = ::send(client_fd, out.data() + sent, out.size() - sent, MSG_NOSIGNAL);
                                           if (n <= 0)
                                           {
                                               break; // client aborted after exceeding its body limit
                                           }
                                           sent += static_cast<size_t>(n);
                                       }
                                       (void)::shutdown(client_fd, SHUT_RDWR);
                                       (void)::close(client_fd);
                                   }
                               } };

    class ServerGuard
    {
    public:
        ServerGuard(int fd, std::thread& t)
            : fd_{ fd }
            , t_{ t }
        {
        }
        ServerGuard(ServerGuard const&) = delete;
        ServerGuard(ServerGuard&&) = delete;
        ServerGuard& operator=(ServerGuard const&) = delete;
        ServerGuard& operator=(ServerGuard&&) = delete;
        ~ServerGuard()
        {
            (void)::close(fd_);
            t_.join();
        }

    private:
        int const fd_;
        std::thread& t_;
    };
    auto const guard = ServerGuard{ listen_fd, server };

    auto mediator = tr_web::Mediator{};
    auto web = tr_web::create(mediator);
    auto const base_url = "http://127.0.0.1:" + std::to_string(port);

    auto const run_fetch = [&](std::string const& path, size_t max_body_size)
    {
        auto promise = std::promise<tr_web::FetchResponse>{};
        auto future = promise.get_future();
        auto options = tr_web::FetchOptions{
            base_url + path,
            [&promise](tr_web::FetchResponse const& r) { promise.set_value(r); },
            nullptr,
            10s,
        };
        options.max_body_size = max_body_size;
        web->fetch(std::move(options));
        if (future.wait_for(15s) != std::future_status::ready)
        {
            ADD_FAILURE() << "fetch timed out";
            return tr_web::FetchResponse{};
        }
        return future.get();
    };

    auto const large = run_fetch("/large", 1024);
    EXPECT_EQ(0, large.status);
    EXPECT_TRUE(large.body.empty());

    auto const unframed_large = run_fetch("/unframed-large", 1024);
    EXPECT_EQ(0, unframed_large.status);
    EXPECT_TRUE(unframed_large.body.empty());

    auto const small = run_fetch("/small", 1024);
    EXPECT_EQ(200, small.status);
    EXPECT_EQ(64U, small.body.size());
}

#endif // !_WIN32

TEST_F(WebTest, destroyWithTaskInFlightDoesNotHang)
{
    // A tr_web with work in flight takes the other path out of the loop,
    // where the curl thread cancels the task instead of waiting for one.
    runWithinBudget(
        [](std::atomic<int>& n_done)
        {
            auto mediator = tr_web::Mediator{};
            auto const web = tr_web::create(mediator);

            // TEST-NET-1 (RFC 5737) has no route, so this fetch is still
            // in flight when the tr_web is destroyed.
            web->fetch({ "http://192.0.2.1/"sv, [](tr_web::FetchResponse const&) {}, nullptr, 60s });
            ++n_done;
        });
}
