// +-----------------------------------------------------------------------+
// | EN  Exercises file choices, queue order and task restoration.        |
// | UK  Перевіряє вибір файлів, порядок черги й відновлення задач.        |
// +-----------------------------------------------------------------------+
#include "../src/engine/TorrentSession.h"
#include "../src/engine/TorrentSource.h"
#include <fstream>
#include <iostream>
#include <stdexcept>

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
            Require(tasks[0].state == L"ui.transfer.paused", "Restored pause state");
        }
        {
            std::ofstream primary(profile / L"Tasks" / L"1.json", std::ios::trunc);
            primary << "{corrupt";
        }
        {
            TorrentSession session;
            Require(session.Restore(profile) == 0, "Could not restore the JSON backup");
            Require(session.Files(0).at(0).index == 1, "Backup lost the saved file order");
        }
        std::cout << "Task, resume, file selection, priority and queue persistence passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
