// SPDX-License-Identifier: MIT
#include "layout_store.hpp"

#include <window_system/window_manager.hpp>

#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSaveFile>
#include <utility>

namespace muxora {

LayoutStore::LayoutStore(window_system::WindowManager& windows, QString path, QObject* parent)
    : QObject(parent), windows_(windows), path_(std::move(path))
{
    timer_.setSingleShot(true); timer_.setInterval(700);
    connect(&timer_, &QTimer::timeout, this, &LayoutStore::save);
}

LayoutFileRestore LayoutStore::restore() { return restoreLayoutFile(windows_, path_); }

void LayoutStore::start()
{
    connect(&windows_, &window_system::WindowManager::lastWindowAboutToClose, this, [this] { if (!kept_) save(); });
    connect(&windows_, &window_system::WindowManager::layoutChanged, &timer_, qOverload<>(&QTimer::start));
    timer_.start();
}

bool LayoutStore::save()
{
    if (windows_.model().windows().isEmpty()) return true;
    QDir().mkpath(QFileInfo(path_).path());
    QSaveFile file(path_);
    if (!file.open(QIODevice::WriteOnly)) return false;
    if (file.write(QJsonDocument(windows_.saveLayout()).toJson()) < 0) return false;
    return file.commit();
}

} // namespace muxora
