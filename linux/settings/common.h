#pragma once

// What the pages of the settings window share.

#include <QAbstractItemModel>
#include <QItemSelectionModel>
#include <QLabel>
#include <QPushButton>
#include <QString>

#include "window.h"

#include <optional>
#include <string>

namespace aster {

inline const QString kTitle = QStringLiteral("Aster の設定");

inline QString qs(const std::string &text) { return QString::fromStdString(text); }
std::string trimmed(const QString &text);

// nullopt: it is there, but cannot be read.
std::optional<std::string> readFile(const std::string &path);
bool writeFile(const std::string &path, const std::string &text);

// Has a running Fcitx5 read conf/aster.conf again.
void reloadFcitx();

QLabel *note(const QString &text);
QPushButton *button(const char *name, const QString &text);

// Keeps `button` enabled only while there is something selected.
template <typename Enable>
void onSelection(Table *table, Enable enable) {
    QObject::connect(table->view->selectionModel(), &QItemSelectionModel::selectionChanged,
                     table->view, enable);
    QObject::connect(table->view->model(), &QAbstractItemModel::modelReset, table->view, enable);
    enable();
}

} // namespace aster
