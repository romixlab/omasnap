#pragma once
#include <QString>

/** Draws with notes on and checks numbers, notes, undo and every output. Leaves
 *  pictures of the editor and of the result at `outputRoot`. */
[[nodiscard]] bool runNotesSmoke(const QString &outputRoot, QString &error);
