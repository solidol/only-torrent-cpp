# Only Torrent C++

Нативний BitTorrent-клієнт для Windows x64 на Microsoft Visual C++, WTL і libtorrent. Інтерфейс і функціональний план походять із Delphi-проєкту `C:\GIT\Only Torrent`.

Щоб почати, відкрийте локальний `.torrent` через `Ctrl+O`, виберіть папку та натисніть «Завантажити зараз». Для роздачі вже наявних файлів виберіть папку, де вони лежать у структурі торрента. Libtorrent перевірить наявні дані й почне роздачу після успішної перевірки. Список показує стан, прогрес і швидкості, а кнопки «Пуск» і «Пауза» діють на вибрані задачі.

Список задач живе до закриття клієнта. Інші форми доступні для перегляду. Параметри `--preview-add-torrent` і `--preview-uninstall` відкривають відповідні форми напряму.

Мову інтерфейсу можна вибрати в «Налаштування → Параметри → Інтерфейс». Зміна застосовується після перезапуску. Переклади з еталона та додаткові рядки клієнта містяться в `Languages/` поруч із EXE. Вибір мови зберігається в `settings.json` у `%APPDATA%\Only Torrent Cpp` або в `OT_PROFILE_DIR`, якщо його задано.

Опис форм та іконки зберігаються в репозиторії. Для повторного імпорту з Delphi використати `python tools/import-reference-ui.py`.

Іконки команд і станів походять із Microsoft Fluent UI System Icons (MIT). Ревізію та SHA-256 джерел зафіксовано в [маніфесті](resources/icons/fluent-source.json). Значок EXE — фірмовий знак Only Torrent. [Ліцензія Fluent](resources/icons/FLUENT-LICENSE.txt)

## Збірка

Потрібні Visual Studio 2022 з MSVC x64, ATL, Windows SDK і CMake, а також базовий репозиторій у `C:\GIT\Only Torrent` із підготовленими залежностями.

1. Один раз скопіювати `deps/libtorrent-sdk/1.2.19` базового проєкту в `.deps/libtorrent-1.2.19`. SHA-256 оригінальної DLL — `5ae5e1fd589ad613887147f389e7097f2521f2d25ce4ab58ae4e2cd1598e6850`. Заголовки Boost 1.78.0 беруться з `deps/boost_1_78_0` базового проєкту.
2. Розпакувати [архів WTL](https://codeload.github.com/Win32-WTL/WTL/zip/065ef5597383c1231bd4892cf8e94331b29bdb97) так, щоб `atlapp.h` був у `.deps/WTL-main/Include/`. SHA-256 використаного архіву гілки `main` на цьому коміті — `14f19beaaf7d7bc227fe2080f919897bb25667af7666fa16681930c3caa25b9b`.
3. Запустити `build.cmd`. Готовий комплект з EXE, DLL і ліцензіями з'явиться в `out/Release/`.

Версія задається у `version.json` у форматі `Major.Minor.Release.Build`. Стартова версія — `0.0.0.1`. Кожна збірка клієнта в MSBuild або Visual Studio резервує наступний Build і записує його в EXE. Лічильник наскрізний, включно з невдалими компіляціями. `tools/version.ps1 -NextRelease` змінює Release, після 10 піднімає Minor і встановлює Release 1. Major змінюється вручну.

Для перевірки трекерів зібрати ціль `otorrent_tracker_test` у конфігурації Release і виконати `python tests/trackers.py build/Release/otorrent_tracker_test.exe out/Release`. Тест перевіряє успішну відповідь, наступне звернення та помилку через локальний HTTP-трекер.

- [Правила розробки](AGENTS.md)
- [План перенесення і пріоритети](docs/ROADMAP.md)
- [Архітектура та структура коду](docs/ARCHITECTURE.md)
