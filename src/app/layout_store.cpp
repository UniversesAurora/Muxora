// SPDX-License-Identifier: MIT
#include "layout_store.hpp"

#include <window_system/window_manager.hpp>

#include <QCoreApplication>
#include <QDebug>
#include <utility>

namespace muxora {

LayoutStore::LayoutStore(window_system::WindowManager& windows, QString path, QObject* parent)
    : QObject(parent), windows_(windows), path_(std::move(path)), writer_(path_)
{
    timer_.setSingleShot(true); timer_.setInterval(700);
    connect(&timer_, &QTimer::timeout, this, [this] {
        if (!windows_.model().windows().isEmpty()) writer_.writeLater(windows_.saveLayout());
    });
    connect(&writer_, &JsonFileWriter::failed, this, [this](const QString& error) {
        qWarning().noquote() << path_ << error;
        windows_.setStatus(windows_.context().window, QCoreApplication::translate("Muxora", "Failed to save layout"));
    });
}

LayoutFileRestore LayoutStore::restore() { return restoreLayoutFile(windows_, path_); }

void LayoutStore::start()
{
    connect(&windows_, &window_system::WindowManager::lastWindowAboutToClose, this, [this] { if (!kept_) save(); });
    connect(&windows_, &window_system::WindowManager::layoutChanged, &timer_, qOverload<>(&QTimer::start));
    connect(&windows_, &window_system::WindowManager::paneStateChanged, &timer_, qOverload<>(&QTimer::start));
    timer_.start();
}

bool LayoutStore::save()
{
    return windows_.model().windows().isEmpty() || writer_.writeNow(windows_.saveLayout());
}

} // namespace muxora
