// +-------------------------------------------------------------------+
// | EN  Verifies tracker snapshots against a local HTTP tracker.      |
// | UK  Перевіряє знімки стану трекерів через локальний HTTP-трекер.  |
// +-------------------------------------------------------------------+
#include "../src/engine/TorrentSession.h"
#include "../src/engine/TorrentSource.h"
#include <chrono>
#include <iostream>
#include <thread>

int wmain(int argc, wchar_t** argv)
{
    if (argc != 4) return 2;
    try {
        TorrentSession session;
        const int successful = session.Add(TorrentSource(argv[1]), argv[3], true);
        const int failing = session.Add(TorrentSource(argv[2]), argv[3], true);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        while (std::chrono::steady_clock::now() < deadline) {
            bool responded = false, failed = false;
            for (const auto& tracker : session.Trackers(successful)) {
                responded |= tracker.state == TrackerState::Responded && !tracker.endpoint.empty() &&
                    tracker.nextAnnounceSeconds.value_or(0) > 0;
            }
            for (const auto& tracker : session.Trackers(failing)) {
                failed |= tracker.state == TrackerState::Failed &&
                    tracker.message.find("fixture rejected announce") != std::string::npos;
            }
            if (responded && failed) {
                std::cout << "Tracker announce success, retry time and failure passed.\n";
                return 0;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        std::cerr << "Timed out waiting for success and failure snapshots.\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
    }
    return 1;
}
