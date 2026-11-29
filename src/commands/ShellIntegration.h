// +----------------------------------------------------+
// | EN  Declares per-user Windows shell registration. |
// | UK  Оголошує реєстрацію в оболонці для користувача. |
// +----------------------------------------------------+
#pragma once

bool AutoStartEnabled();
bool SetAutoStart(bool enabled);
bool RegisterTorrentHandlers(bool torrent, bool magnet);
