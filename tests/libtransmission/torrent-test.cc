// This file Copyright © Mnemosyne LLC.
// It may be used under GPLv2 (SPDX: GPL-2.0-only), GPLv3 (SPDX: GPL-3.0-only),
// or any future license endorsed by Mnemosyne LLC.
// License text can be found in the licenses/ folder.

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <future>
#include <memory>
#include <ranges>
#include <utility>
#include <vector>

#include <libtransmission/transmission.h>

#include <libtransmission/crypto-utils.h>
#include <libtransmission/file-utils.h>
#include <libtransmission/file.h>
#include <libtransmission/log.h>
#include <libtransmission/torrent.h>
#include <libtransmission/torrent-metainfo.h>
#include <libtransmission/utils.h>

#include "test-fixtures.h"

using TorrentTest = tr::test::SessionTest;

namespace
{
auto constexpr TorFilenames = std::array{
    "Android-x86 8.1 r6 iso.torrent"sv,
    "debian-11.2.0-amd64-DVD-1.iso.torrent"sv,
    "ubuntu-18.04.6-desktop-amd64.iso.torrent"sv,
    "ubuntu-20.04.4-desktop-amd64.iso.torrent"sv,
};

[[nodiscard]] std::future<std::vector<tr_stat>> statAsync(tr_session* const session)
{
    // shared, so that a callback that runs after the caller stops waiting still has its promise
    auto const promise = std::make_shared<std::promise<std::vector<tr_stat>>>();
    auto future = promise->get_future();
    tr_torrentStatAsync(session, [promise](std::vector<tr_stat> stats) { promise->set_value(std::move(stats)); });
    return future;
}
} // namespace

TEST_F(TorrentTest, resumeWithEmptyTimeCheckedListDoesNotCrash)
{
    auto const benc = tr_base64_decode(zeroTorrentBencBase64());
    auto* ctor = tr_ctorNew(session_);
    ASSERT_TRUE(ctor->set_metainfo(benc));
    tr_ctorSetPaused(ctor, TR_FORCE, true);

    // time_checked for 3 files: [10, <empty list>, 20]. The middle empty list
    // previously triggered an out-of-bounds (*ll)[0] access in load_progress.
    std::string const resume_benc =
        "d12:time_checkedl"
        "i10e"
        "le"
        "i20e"
        "ee";
    auto const resume_path = ctor->metainfo().resume_file(session_->resumeDir());
    tr_sys_dir_create(tr_sys_path_dirname(resume_path), TR_SYS_DIR_CREATE_PARENTS, 0700);
    ASSERT_TRUE(tr_file_save(resume_path, resume_benc));

    auto* const tor = createTorrentAndWaitForVerifyDone(ctor);
    EXPECT_NE(nullptr, tor);
    tr_ctorFree(ctor);
}

TEST_F(TorrentTest, resumeRejectsInvalidMaxPeersAndFilePriority)
{
    auto const benc = tr_base64_decode(zeroTorrentBencBase64());
    auto* ctor = tr_ctorNew(session_);
    ASSERT_TRUE(ctor->set_metainfo(benc));
    tr_ctorSetPaused(ctor, TR_FORCE, true);
    // Fallback limit must differ from the session default so the assertion
    // distinguishes applying TR_FALLBACK from keeping the session default.
    auto const fallback_limit = static_cast<uint16_t>(session_->peerLimitPerTorrent() == 42U ? 43U : 42U);
    tr_ctorSetPeerLimit(ctor, TR_FALLBACK, fallback_limit);
    ASSERT_EQ(3U, ctor->metainfo().file_count());

    // max_peers 70000 would wrap to 4464 in uint16_t; priority 99 and 2 are
    // invalid (only -1, 0, 1 are valid). Both must be ignored on load.
    std::string const resume_benc =
        "d9:max_peersi70000e"
        "8:priorityli-1ei2ei99eee";
    auto const resume_path = ctor->metainfo().resume_file(session_->resumeDir());
    tr_sys_dir_create(tr_sys_path_dirname(resume_path), TR_SYS_DIR_CREATE_PARENTS, 0700);
    ASSERT_TRUE(tr_file_save(resume_path, resume_benc));

    auto* const tor = createTorrentAndWaitForVerifyDone(ctor);
    tr_ctorFree(ctor);
    ASSERT_NE(nullptr, tor);
    EXPECT_EQ(fallback_limit, tor->peer_limit());
    ASSERT_EQ(3U, tor->file_count());
    EXPECT_EQ(TR_PRI_LOW, tr_torrentFile(tor, 0).priority);
    EXPECT_EQ(TR_PRI_NORMAL, tr_torrentFile(tor, 1).priority);
    EXPECT_EQ(TR_PRI_NORMAL, tr_torrentFile(tor, 2).priority);
}

TEST_F(TorrentTest, queueMoveUp)
{
    static constexpr auto ExpectedQueuePosition = std::array{ 0, 1, 3, 2 };
    auto ctor = tr_ctor{ session_ };
    auto torrents = std::array<tr_torrent*, TorFilenames.size()>{};
    std::ranges::transform(
        TorFilenames,
        torrents.begin(),
        [this](auto const filename) { return torrentInitFromFile(filename); });
    auto const move_torrents = std::array{ torrents[0], torrents[1], torrents[3] };

    // Pre-test sanity checks
    for (size_t i = 0; i < torrents.size(); ++i)
    {
        ASSERT_EQ(i, torrents[i]->queue_position());
        ASSERT_EQ(i + 1U, torrents[i]->id());
    }

    tr_torrent::queue_move_up(move_torrents);

    for (size_t i = 0; i < ExpectedQueuePosition.size(); ++i)
    {
        EXPECT_EQ(ExpectedQueuePosition[i], torrents[i]->queue_position()) << i;
    }
}

TEST_F(TorrentTest, queueMoveDown)
{
    static constexpr auto ExpectedQueuePosition = std::array{ 1, 0, 2, 3 };
    auto ctor = tr_ctor{ session_ };
    auto torrents = std::array<tr_torrent*, TorFilenames.size()>{};
    std::ranges::transform(
        TorFilenames,
        torrents.begin(),
        [this](auto const filename) { return torrentInitFromFile(filename); });
    auto const move_torrents = std::array{ torrents[0], torrents[2], torrents[3] };

    // Pre-test sanity checks
    for (size_t i = 0; i < torrents.size(); ++i)
    {
        ASSERT_EQ(i, torrents[i]->queue_position());
        ASSERT_EQ(i + 1U, torrents[i]->id());
    }

    tr_torrent::queue_move_down(move_torrents);

    for (size_t i = 0; i < ExpectedQueuePosition.size(); ++i)
    {
        EXPECT_EQ(ExpectedQueuePosition[i], torrents[i]->queue_position()) << i;
    }
}

TEST_F(TorrentTest, queueMoveTop)
{
    static constexpr auto ExpectedQueuePosition = std::array{ 0, 3, 1, 2 };
    auto ctor = tr_ctor{ session_ };
    auto torrents = std::array<tr_torrent*, TorFilenames.size()>{};
    std::ranges::transform(
        TorFilenames,
        torrents.begin(),
        [this](auto const filename) { return torrentInitFromFile(filename); });
    auto const move_torrents = std::array{ torrents[0], torrents[2], torrents[3] };

    // Pre-test sanity checks
    for (size_t i = 0; i < torrents.size(); ++i)
    {
        ASSERT_EQ(i, torrents[i]->queue_position());
        ASSERT_EQ(i + 1U, torrents[i]->id());
    }

    tr_torrent::queue_move_top(move_torrents);

    for (size_t i = 0; i < ExpectedQueuePosition.size(); ++i)
    {
        EXPECT_EQ(ExpectedQueuePosition[i], torrents[i]->queue_position()) << i;
    }
}

TEST_F(TorrentTest, queueMoveBottom)
{
    static constexpr auto ExpectedQueuePosition = std::array{ 1, 2, 0, 3 };
    auto ctor = tr_ctor{ session_ };
    auto torrents = std::array<tr_torrent*, TorFilenames.size()>{};
    std::ranges::transform(
        TorFilenames,
        torrents.begin(),
        [this](auto const filename) { return torrentInitFromFile(filename); });
    auto const move_torrents = std::array{ torrents[0], torrents[1], torrents[3] };

    // Pre-test sanity checks
    for (size_t i = 0; i < torrents.size(); ++i)
    {
        ASSERT_EQ(i, torrents[i]->queue_position());
        ASSERT_EQ(i + 1U, torrents[i]->id());
    }

    tr_torrent::queue_move_bottom(move_torrents);

    for (size_t i = 0; i < ExpectedQueuePosition.size(); ++i)
    {
        EXPECT_EQ(ExpectedQueuePosition[i], torrents[i]->queue_position()) << i;
    }
}

TEST_F(TorrentTest, statAsyncCallsBackOnTheSessionThread)
{
    auto const on_session_thread = std::make_shared<std::promise<bool>>();
    auto future = on_session_thread->get_future();
    tr_torrentStatAsync(
        session_,
        [session = session_, on_session_thread](std::vector<tr_stat> const& /*stats*/)
        { on_session_thread->set_value(session->am_in_session_thread()); });

    ASSERT_EQ(std::future_status::ready, future.wait_for(5s));
    EXPECT_TRUE(future.get());
}

TEST_F(TorrentTest, statAsyncRunsAfterQueuedWork)
{
    auto* const tor = zeroTorrentInit(ZeroTorrentState::Complete);
    ASSERT_NE(nullptr, tor);
    tr_torrentStartNow(tor);
    ASSERT_EQ(TR_STATUS_SEED, tr_torrentStat(tor).activity);

    // Hold the session thread, so that the stop is still queued when the stats are requested.
    auto release = std::promise<void>{};
    session_->queue_session_thread([released = release.get_future().share()] { released.wait(); });
    tr_torrentStop(tor);
    EXPECT_EQ(TR_STATUS_SEED, tr_torrentStat(tor).activity); // a synchronous stat runs ahead of the stop
    auto future = statAsync(session_);
    release.set_value();

    ASSERT_EQ(std::future_status::ready, future.wait_for(5s));
    auto const stats = future.get();
    ASSERT_EQ(1U, std::size(stats));
    EXPECT_EQ(TR_STATUS_STOPPED, stats.front().activity);

    tr_torrentRemove(tor, false);
}

TEST_F(TorrentTest, statAsyncReportsEveryTorrentById)
{
    auto torrents = std::array<tr_torrent*, TorFilenames.size()>{};
    std::ranges::transform(
        TorFilenames,
        torrents.begin(),
        [this](auto const filename) { return torrentInitFromFile(filename); });

    auto future = statAsync(session_);
    ASSERT_EQ(std::future_status::ready, future.wait_for(5s));
    auto stats = future.get();
    ASSERT_EQ(std::size(torrents), std::size(stats));
    for (auto const* const tor : torrents)
    {
        auto const iter = std::ranges::find(stats, tor->id(), &tr_stat::id);
        ASSERT_NE(std::end(stats), iter);
        EXPECT_EQ(tor->total_size(), iter->size_when_done); // each torrent has a different size
    }

    // the request queues behind the removal
    auto const removed_id = torrents.front()->id();
    tr_torrentRemove(torrents.front(), false);
    future = statAsync(session_);
    ASSERT_EQ(std::future_status::ready, future.wait_for(5s));
    stats = future.get();
    EXPECT_EQ(std::size(torrents) - 1U, std::size(stats));
    EXPECT_EQ(std::end(stats), std::ranges::find(stats, removed_id, &tr_stat::id));
}

TEST_F(TorrentTest, statAsyncIgnoresAnEmptyCallback)
{
    auto const old_level = tr_logGetLevel();
    tr_logClearQueue();
    tr_logSetLevel(TR_LOG_WARN);
    tr_logSetQueueEnabled(true);

    tr_torrentStatAsync(session_, {});
    auto const msgs = tr_logGetQueue();
    EXPECT_NE(std::end(msgs), std::ranges::find(msgs, "callback != nullptr"sv, &tr_log_message::message));

    // the session thread survives to answer the next request
    auto future = statAsync(session_);
    ASSERT_EQ(std::future_status::ready, future.wait_for(5s));
    EXPECT_TRUE(std::empty(future.get()));

    tr_logSetQueueEnabled(false);
    tr_logSetLevel(old_level);
}

TEST_F(TorrentTest, defaultDownloadLargestFile)
{
    auto* const tor = zeroTorrentInit(ZeroTorrentState::NoFiles, false);
    ASSERT_NE(nullptr, tor);
    ASSERT_EQ(3U, tor->file_count());
    EXPECT_TRUE(tor->file_is_wanted(0));
    EXPECT_FALSE(tor->file_is_wanted(1));
    EXPECT_FALSE(tor->file_is_wanted(2));
    EXPECT_EQ(1048576U, tor->size_when_done());
    EXPECT_EQ(1048576U, tr_torrentStat(tor).size_when_done);
    tr_torrentRemove(tor, false);
}

TEST_F(TorrentTest, defaultDownloadLargestFileCanBeDisabled)
{
    session_->set_default_download_largest_file(false);

    auto* const tor = zeroTorrentInit(ZeroTorrentState::NoFiles, false);
    ASSERT_NE(nullptr, tor);
    ASSERT_EQ(3U, tor->file_count());
    EXPECT_TRUE(tor->file_is_wanted(0));
    EXPECT_TRUE(tor->file_is_wanted(1));
    EXPECT_TRUE(tor->file_is_wanted(2));
    EXPECT_EQ(tor->total_size(), tor->size_when_done());
    tr_torrentRemove(tor, false);
}

TEST_F(TorrentTest, explicitFileSelectionOverridesDefaultLargestFile)
{
    auto* const tor = zeroTorrentInit(
        ZeroTorrentState::NoFiles,
        false,
        [](tr_ctor* const ctor)
        {
            auto const unwanted = std::array<tr_file_index_t, 2>{ 0U, 2U };
            ctor->set_files_wanted(std::data(unwanted), 2U, false);
        });
    ASSERT_NE(nullptr, tor);
    ASSERT_EQ(3U, tor->file_count());
    EXPECT_FALSE(tor->file_is_wanted(0));
    EXPECT_TRUE(tor->file_is_wanted(1));
    EXPECT_FALSE(tor->file_is_wanted(2));
    EXPECT_EQ(4096U + 512U, tor->size_when_done());
    tr_torrentRemove(tor, false);
}

TEST_F(TorrentTest, emptyFilesWantedOverridesDefaultLargestFile)
{
    auto* const tor = zeroTorrentInit(
        ZeroTorrentState::NoFiles,
        false,
        [](tr_ctor* const ctor)
        {
            auto const dummy = tr_file_index_t{ 0U };
            ctor->set_files_wanted(&dummy, 0U, true);
        });
    ASSERT_NE(nullptr, tor);
    ASSERT_EQ(3U, tor->file_count());
    EXPECT_TRUE(tor->file_is_wanted(0));
    EXPECT_TRUE(tor->file_is_wanted(1));
    EXPECT_TRUE(tor->file_is_wanted(2));
    EXPECT_EQ(tor->total_size(), tor->size_when_done());
    tr_torrentRemove(tor, false);
}

TEST_F(TorrentTest, singleFileTorrentRemainsWanted)
{
    auto* const ctor = tr_ctorNew(session_);
    auto const filename = std::string{ LIBTRANSMISSION_TEST_ASSETS_DIR } + "/Android-x86 8.1 r6 iso.torrent";
    ASSERT_TRUE(ctor->set_metainfo_from_file(filename));
    tr_ctorSetPaused(ctor, TR_FORCE, true);
    auto* const tor = createTorrentAndWaitForVerifyDone(ctor);
    tr_ctorFree(ctor);
    ASSERT_NE(nullptr, tor);
    ASSERT_EQ(1U, tor->file_count());
    EXPECT_TRUE(tor->file_is_wanted(0));
    EXPECT_EQ(tor->total_size(), tor->size_when_done());
    tr_torrentRemove(tor, false);
}

TEST_F(TorrentTest, defaultDownloadLargestFilePicksFirstOnTie)
{
    static auto constexpr BencBase64 =
        "ZDQ6aW5mb2Q1OmZpbGVzbGQ2Omxlbmd0aGkxMGU0OnBhdGhsMTphZWVkNjpsZW5ndGhpMTBlNDpwYXRobDE6YmVlZTQ6bmFtZTE6eDEyOnBpZWNlIGxlbmd0aGkxNjM4NGU2OnBpZWNlczIwOjAxMjM0NTY3ODkwMTIzNDU2Nzg5ZWU=";
    auto const benc = tr_base64_decode(BencBase64);

    auto* const ctor = tr_ctorNew(session_);
    auto error = tr_error{};
    ASSERT_TRUE(tr_ctorSetMetainfo(ctor, std::data(benc), std::size(benc), &error));
    EXPECT_FALSE(error) << error;
    tr_ctorSetPaused(ctor, TR_FORCE, true);
    auto* const tor = createTorrentAndWaitForVerifyDone(ctor);
    tr_ctorFree(ctor);
    ASSERT_NE(nullptr, tor);
    ASSERT_EQ(2U, tor->file_count());
    EXPECT_TRUE(tor->file_is_wanted(0));
    EXPECT_FALSE(tor->file_is_wanted(1));
    EXPECT_EQ(20U, tor->size_when_done());
    tr_torrentRemove(tor, false);
}

TEST_F(TorrentTest, resumePreservesFileSelectionOverDefaultLargestFile)
{
    auto* const tor = zeroTorrentInit(ZeroTorrentState::NoFiles, false);
    ASSERT_NE(nullptr, tor);
    ASSERT_TRUE(tor->file_is_wanted(0));

    auto const unwanted = std::array<tr_file_index_t, 2>{ 0U, 2U };
    auto const wanted = std::array<tr_file_index_t, 1>{ 1U };
    tor->set_files_wanted(std::data(unwanted), 2U, false);
    tor->set_files_wanted(std::data(wanted), 1U, true);
    EXPECT_FALSE(tor->file_is_wanted(0));
    EXPECT_TRUE(tor->file_is_wanted(1));
    EXPECT_FALSE(tor->file_is_wanted(2));
    tor->save_resume_file();

    auto const hash = tor->info_hash();
    closeSession();

    session_ = tr_sessionInit(sandboxDir(), false, *settings());
    auto* const ctor = tr_ctorNew(session_);
    ctor->set_paused(TR_FORCE, true);
    ASSERT_EQ(1U, tr_sessionLoadTorrents(session_, ctor));
    tr_ctorFree(ctor);

    auto* const reloaded = session_->torrents().get(hash);
    ASSERT_NE(nullptr, reloaded);
    EXPECT_FALSE(reloaded->file_is_wanted(0));
    EXPECT_TRUE(reloaded->file_is_wanted(1));
    EXPECT_FALSE(reloaded->file_is_wanted(2));
    EXPECT_EQ(4096U + 512U, reloaded->size_when_done());
}

TEST_F(TorrentTest, defaultDownloadLargestFilePersistsAcrossRestart)
{
    auto* const tor = zeroTorrentInit(ZeroTorrentState::NoFiles, false);
    ASSERT_NE(nullptr, tor);
    ASSERT_TRUE(tor->file_is_wanted(0));
    ASSERT_FALSE(tor->file_is_wanted(1));

    auto const hash = tor->info_hash();
    closeSession();

    session_ = tr_sessionInit(sandboxDir(), false, *settings());
    auto* const ctor = tr_ctorNew(session_);
    ctor->set_paused(TR_FORCE, true);
    ASSERT_EQ(1U, tr_sessionLoadTorrents(session_, ctor));
    tr_ctorFree(ctor);

    auto* const reloaded = session_->torrents().get(hash);
    ASSERT_NE(nullptr, reloaded);
    EXPECT_TRUE(reloaded->file_is_wanted(0));
    EXPECT_FALSE(reloaded->file_is_wanted(1));
    EXPECT_FALSE(reloaded->file_is_wanted(2));
    EXPECT_EQ(1048576U, reloaded->size_when_done());
}
