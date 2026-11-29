// +-----------------------------------------------------------------------+
// | EN  Exercises file choices, queue order and task restoration.        |
// | UK  Перевіряє вибір файлів, порядок черги й відновлення задач.        |
// +-----------------------------------------------------------------------+
#include <chrono>
#include <thread>
#include "../src/engine/TorrentSession.h"
#include "../src/engine/TorrentSource.h"
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <chrono>
#include <thread>

namespace {
void Require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}
}

int wmain(int argc, wchar_t** argv)
{
    if (argc != 4) return 2;
    try {
        const std::filesystem::path root(argv[3]);
        const auto profile = root / L"profile";
        {
            TorrentSession session;
            Require(session.Restore(profile) == 0, "Empty profile");
            const int first = session.Add(TorrentSource(argv[1]), root, false, {{4, 0}, {}, true});
            const int second = session.Add(TorrentSource(argv[2]), root, false);
            Require(session.Files(first).at(1).priority == 0, "Initial file exclusion");
            session.SetFilePriority(first, 1, 7);
            session.ReorderFile(first, 1, -1);
            session.MoveTask(second, -1);
            Require(session.QueuePosition(second) < session.QueuePosition(first), "Live queue order");
        }
        bool hasResume = false;
        for (const auto& file : std::filesystem::directory_iterator(profile / L"Resume"))
            hasResume |= file.path().filename().wstring().rfind(L"1.", 0) == 0 &&
                file.path().extension() == L".resume";
        Require(hasResume, "Resume generation was saved");
        {
            TorrentSession session;
            Require(session.Restore(profile) == 0, "Task restore failures");
            const auto tasks = session.Snapshot();
            Require(tasks.size() == 2, "Task count");
            const auto files = session.Files(0);
            Require(files.size() == 2 && files[0].index == 1 && files[0].priority == 7, "Restored file order and priority");
            Require(session.QueuePosition(1) < session.QueuePosition(0), "Restored queue order");
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            auto pauseState = tasks[0].state;
            while (pauseState == L"ui.transfer.checking" && std::chrono::steady_clock::now() < deadline) {
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
                pauseState = session.Snapshot().at(0).state;
            }
            Require(pauseState == L"ui.transfer.paused", "Restored pause state");
        }
        {
            std::ofstream primary(profile / L"Tasks" / L"1.json", std::ios::trunc);
            primary << "{corrupt";
        }
        {
            TorrentSession session;
            Require(session.Restore(profile) == 0, "Could not restore the JSON backup");
            Require(session.Files(0).at(0).index == 1, "Backup lost the saved file order");
            const auto first = root / L"first" / L"a.bin";
            const auto second = root / L"second" / L"a.bin";
            for (const auto& file : {first, second}) {
                std::filesystem::create_directories(file.parent_path());
                std::ofstream(file) << 'x';
                std::ofstream(file.parent_path() / L"b.bin") << 'y';
            }
            Require(session.Folder(0) == root, "Download folder mismatch");
            session.Recheck(0);
            bool rechecked = false;
            for (int attempt = 0; attempt < 60 && !rechecked; ++attempt) {
                const auto task = session.Snapshot().front();
                rechecked = task.completed && task.state == L"ui.transfer.paused";
                if (!rechecked) std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
            Require(rechecked, "Recheck did not verify the payload and return to pause");
            session.Remove(1, true);
            session.Remove(0, false);
            for (int attempt = 0; attempt < 50 && std::filesystem::exists(second); ++attempt) {
                session.Snapshot();
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
            Require(!std::filesystem::exists(second), "Requested payload deletion failed");
            Require(std::filesystem::exists(first), "Remove-only deleted payload");
        }
        {
            TorrentSession session;
            Require(session.Restore(profile) == 0 && session.Snapshot().empty(), "Removed tasks came back");
            Require(std::filesystem::exists(profile / L"Tasks" / L"1.json.deleted"), "Missing tombstone");
        }
        std::cout << "Task, resume, file selection, priority and queue persistence passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
