#include "file_chooser.hpp"

#include <QPointer>
#include <QUrl>
#include <QtGui/private/qguiapplication_p.h>
#include <QtGui/qpa/qplatformdialoghelper.h>
#include <QtGui/qpa/qplatformtheme.h>
#include <utility>

namespace muxora {

namespace {

// What QFileDialog does, without Qt Widgets.
void choose(QFileDialogOptions::FileMode mode, const QString& title, QWindow* window, QObject* context,
            std::function<void(const QStringList&)> done)
{
    auto* dialog = qobject_cast<QPlatformFileDialogHelper*>(
        QGuiApplicationPrivate::platformTheme()->createPlatformDialogHelper(QPlatformTheme::FileDialog));
    const auto finish = [dialog, context = QPointer(context), done = std::move(done)](bool accepted) {
        QStringList names;
        if (accepted) {
            for (const QUrl& url : dialog->selectedFiles())
                names << url.toLocalFile();
        }
        if (dialog)
            dialog->deleteLater();
        if (context)
            done(names);
    };
    if (dialog) {
        const auto options = QFileDialogOptions::create();
        options->setWindowTitle(title);
        options->setFileMode(mode);
        if (mode == QFileDialogOptions::AnyFile) {
            options->setAcceptMode(QFileDialogOptions::AcceptSave);
            options->setOption(QFileDialogOptions::DontConfirmOverwrite);
        }
        dialog->setOptions(options);
        QObject::connect(dialog, &QPlatformDialogHelper::accept, dialog, [finish] { finish(true); });
        QObject::connect(dialog, &QPlatformDialogHelper::reject, dialog, [finish] { finish(false); });
        if (dialog->show(Qt::Dialog, Qt::WindowModal, window))
            return;
    }
    QMetaObject::invokeMethod(context, [finish] { finish(false); }, Qt::QueuedConnection);
}

void chooseOne(QFileDialogOptions::FileMode mode, const QString& title, QWindow* window, QObject* context,
               std::function<void(const QString&)> done)
{
    choose(mode, title, window, context, [done = std::move(done)](const QStringList& names) { done(names.value(0)); });
}

} // namespace

void chooseFiles(const QString& title, QWindow* window, QObject* context, std::function<void(const QStringList&)> done)
{
    choose(QFileDialogOptions::ExistingFiles, title, window, context, std::move(done));
}

void chooseFile(const QString& title, QWindow* window, QObject* context, std::function<void(const QString&)> done)
{
    chooseOne(QFileDialogOptions::ExistingFile, title, window, context, std::move(done));
}

void chooseNewFile(const QString& title, QWindow* window, QObject* context, std::function<void(const QString&)> done)
{
    chooseOne(QFileDialogOptions::AnyFile, title, window, context, std::move(done));
}

void chooseFolder(const QString& title, QWindow* window, QObject* context, std::function<void(const QString&)> done)
{
    chooseOne(QFileDialogOptions::Directory, title, window, context, std::move(done));
}

} // namespace muxora
