#include "file_icon.hpp"
#include "file_icon_provider.hpp"
#include "workspace_host/file_icon_url.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QImage>
#include <QQuickImageProvider>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <latch>
#include <memory>
#include <thread>
#include <vector>

using namespace Qt::StringLiterals;
using namespace muxora;

namespace {

// Matches QQuickPixmapCache's imageId(url) extraction in qtdeclarative.
QString providerIdOf(const QUrl& url)
{
    return url.toString(QUrl::RemoveScheme | QUrl::RemoveAuthority).mid(1);
}

} // namespace

class FileIconTest final : public QObject {
    Q_OBJECT

private slots:
    // Has to be the first: only the first icons a process asks for were wrong.
    void firstIconsAskedForAtOnceAreRight()
    {
        const QDir system(qEnvironmentVariable("SystemRoot") + u"/System32"_s);
        QList<QString> paths;
        for (const QString& name : {u"cmd.exe"_s, u"notepad.exe"_s, u"mmc.exe"_s, u"WindowsPowerShell/v1.0/powershell.exe"_s})
            paths << system.filePath(name);
        QList<QImage> images(paths.size());
        std::latch ready(paths.size());
        std::vector<std::jthread> threads;
        for (qsizetype i = 0; i < paths.size(); ++i) {
            threads.emplace_back([&ready, path = paths[i], image = &images[i]] {
                ready.arrive_and_wait();
                *image = fileIconForLocalFile(path, 32);
            });
        }
        threads.clear();
        for (qsizetype i = 0; i < paths.size(); ++i)
            QVERIFY2(!images[i].isNull() && images[i] == fileIconForLocalFile(paths[i], 32), qPrintable(paths[i]));
    }

    void extensionAndUrlRoundTrip_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QString>("expected");
        QTest::newRow("plain") << u"report.pdf"_s << u"pdf"_s;
        QTest::newRow("uppercase") << u"PHOTO.PNG"_s << u"png"_s;
        QTest::newRow("multiple dots") << u"archive.tar.gz"_s << u"gz"_s;
        QTest::newRow("consecutive dots") << u"a..b"_s << u"b"_s;
        QTest::newRow("no extension") << u"Makefile"_s << QString();
        QTest::newRow("empty") << QString() << QString();
        QTest::newRow("single dot") << u"."_s << QString();
        QTest::newRow("double dot") << u".."_s << QString();
        QTest::newRow("many dots") << u"..."_s << QString();
        QTest::newRow("trailing dot") << u"foo."_s << QString();
        QTest::newRow("dotfile") << u".bashrc"_s << QString();
        QTest::newRow("leading dots") << u"..txt"_s << QString();
        QTest::newRow("dotfile with extension") << u".env.local"_s << u"local"_s;
        QTest::newRow("chinese") << u"报告.文档"_s << u"文档"_s;
        QTest::newRow("percent encoded looking") << u"odd.a%20b"_s << u"a%20b"_s;
        QTest::newRow("percent trailing") << u"sale.100%"_s << u"100%"_s;
        QTest::newRow("slash in folder") << u"dir.d/Makefile"_s << QString();
        QTest::newRow("backslash in folder") << u"dir.d\\Makefile"_s << QString();
        QTest::newRow("slash with extension") << u"dir/sub/file.cpp"_s << u"cpp"_s;
        QTest::newRow("backslash with extension") << u"dir\\sub\\file.cpp"_s << u"cpp"_s;
        QTest::newRow("unc server name") << u"\\\\evil\\share\\app.exe"_s << u"exe"_s;
        QTest::newRow("very long extension") << u"file."_s + QString(300, u'a') << QString();
        QTest::newRow("colon rejected") << u"file.a:b"_s << QString();
        QTest::newRow("trailing space rejected") << u"file.txt "_s << QString();
    }

    void extensionAndUrlRoundTrip()
    {
        QFETCH(QString, name);
        QFETCH(QString, expected);
        QCOMPARE(fileIconExtension(name), expected);
        const QUrl url = fileIconUrl(name, {});
        QVERIFY(url.isValid());
        QCOMPARE(url.scheme(), u"image"_s);
        QCOMPARE(url.host(), u"file-icons"_s);
        const FileIconRequest parsed = parseFileIconId(providerIdOf(url));
        QCOMPARE(parsed.kind, FileIconRequest::Kind::Extension);
        QCOMPARE(parsed.value, expected);
    }

    void localOwnIconDiffersFromServer_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QString>("localPath");
        QTest::addColumn<QString>("extension");
        QTest::newRow("exe") << u"notepad.exe"_s << u"C:\\Windows\\notepad.exe"_s << u"exe"_s;
        QTest::newRow("lnk") << u"App.lnk"_s << u"C:\\Users\\u\\Desktop\\App.lnk"_s << u"lnk"_s;
        QTest::newRow("ico") << u"logo.ico"_s << u"C:\\icons\\logo.ico"_s << u"ico"_s;
        QTest::newRow("cur") << u"arrow.cur"_s << u"C:\\cursors\\arrow.cur"_s << u"cur"_s;
        QTest::newRow("url") << u"site.url"_s << u"C:\\links\\site.url"_s << u"url"_s;
        QTest::newRow("msi") << u"setup.msi"_s << u"C:\\install\\setup.msi"_s << u"msi"_s;
        QTest::newRow("special path chars")
            << u"app%20name.exe"_s << u"C:\\Users\\测试 100%\\a#b\\app%20name.exe"_s << u"exe"_s;
    }

    void localOwnIconDiffersFromServer()
    {
        QFETCH(QString, name);
        QFETCH(QString, localPath);
        QFETCH(QString, extension);
        const QUrl localUrl = fileIconUrl(name, localPath);
        const QUrl serverUrl = fileIconUrl(name, {});
        QVERIFY(localUrl != serverUrl);

        const FileIconRequest localRequest = parseFileIconId(providerIdOf(localUrl));
        QCOMPARE(localRequest.kind, FileIconRequest::Kind::LocalFile);
        QCOMPARE(localRequest.value, localPath);

        const FileIconRequest serverRequest = parseFileIconId(providerIdOf(serverUrl));
        QCOMPARE(serverRequest.kind, FileIconRequest::Kind::Extension);
        QCOMPARE(serverRequest.value, extension);
    }

    void localSharedExtensionMatchesServer()
    {
        QCOMPARE(fileIconUrl(u"notes.txt"_s, u"C:\\dir\\notes.txt"_s), fileIconUrl(u"notes.txt"_s, {}));
        QCOMPARE(fileIconUrl(u"NOTES.TXT"_s, u"C:\\dir\\NOTES.TXT"_s), fileIconUrl(u"other.txt"_s, {}));
    }

    void thumbnailUrlUsesModifiedStampForLocalAndFallsBackForServer()
    {
        const QUrl first = fileThumbnailUrl(u"photo.png"_s, u"C:\\dir\\photo.png"_s, 100);
        const QUrl updated = fileThumbnailUrl(u"photo.png"_s, u"C:\\dir\\photo.png"_s, 200);
        QVERIFY(first != updated);
        const FileIconRequest parsed = parseFileIconId(providerIdOf(first));
        QCOMPARE(parsed.kind, FileIconRequest::Kind::Thumbnail);
        QCOMPARE(parsed.value, u"C:\\dir\\photo.png"_s);

        const QUrl remote = fileThumbnailUrl(u"photo.png"_s, {}, 100);
        QCOMPARE(remote, fileIconUrl(u"photo.png"_s, {}));
        const FileIconRequest remoteParsed = parseFileIconId(providerIdOf(remote));
        QCOMPARE(remoteParsed.kind, FileIconRequest::Kind::Extension);
        QCOMPARE(remoteParsed.value, u"png"_s);
    }

    void malformedIdsFallBackToUnknownFile()
    {
        for (const QString& bad : {QString(), u"bogus/txt"_s, u"ext/..%2Ffoo"_s, u"ext/a%3Ab"_s,
                                   u"ext/"_s + QString(300, u'a'), u"file/"_s, u"thumb/"_s, u"thumb/123/"_s, u"thumb/no-slash"_s}) {
            const FileIconRequest parsed = parseFileIconId(bad);
            QCOMPARE(parsed.kind, FileIconRequest::Kind::Extension);
            QVERIFY(parsed.value.isEmpty());
        }
    }

#ifdef Q_OS_WIN
    void windowsIconsHaveRequestedSizes_data()
    {
        QTest::addColumn<QString>("extension");
        QTest::addColumn<int>("pixels");
        for (const QString& ext : {QString(), u"exe"_s}) {
            for (const int pixels : {16, 24, 32, 48, 96, 256}) {
                const QByteArray label = (ext.isEmpty() ? "unknown"_ba : ext.toUtf8()) + '_' + QByteArray::number(pixels);
                QTest::newRow(label.constData()) << ext << pixels;
            }
        }
    }

    void windowsIconsHaveRequestedSizes()
    {
        QFETCH(QString, extension);
        QFETCH(int, pixels);
        const QImage image = fileIconForExtension(extension, pixels);
        QVERIFY(!image.isNull());
        QCOMPARE(image.size(), QSize(pixels, pixels));
    }

    void windowsAssociatedAndLocalFilesReturnIcons()
    {
        for (const int pixels : {16, 32, 48, 96, 256}) {
            const QImage txt = fileIconForExtension(u"txt"_s, pixels);
            QVERIFY(!txt.isNull());
            QCOMPARE(txt.width(), txt.height());
            QVERIFY(txt.width() > 0 && txt.width() <= pixels);
            if (pixels <= 48)
                QCOMPARE(txt.width(), pixels);
        }

        const QImage unknown = fileIconForExtension(u"zzznosuchext123"_s, 32);
        QVERIFY(!unknown.isNull());
        QCOMPARE(unknown.size(), QSize(32, 32));

        const QImage self = fileIconForLocalFile(QCoreApplication::applicationFilePath(), 32);
        QVERIFY(!self.isNull());
        QCOMPARE(self.size(), QSize(32, 32));

        const QImage missing = fileIconForLocalFile(u"Z:\\no-such-path\\missing.exe"_s, 32);
        QVERIFY(!missing.isNull());
        QCOMPARE(missing.size(), QSize(32, 32));
    }

    void providerDeliversIconsAsynchronously()
    {
        std::unique_ptr<QQuickImageResponse> response;
        {
            FileIconProvider provider;
            response.reset(provider.requestImageResponse(u"ext/exe"_s, QSize(48, 48)));
            QSignalSpy done(response.get(), &QQuickImageResponse::finished);
            QTRY_COMPARE(done.size(), 1);
            const std::unique_ptr<QQuickTextureFactory> factory(response->textureFactory());
            QVERIFY(factory);
            QCOMPARE(factory->textureSize(), QSize(48, 48));
        }
    }

    void windowsThumbnailsRenderImagesAndFallBackToIcon()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString pngPath = dir.filePath(u"sample.png"_s);
        QImage source(128, 128, QImage::Format_ARGB32);
        source.fill(QColor(0x20, 0x80, 0xe0));
        QVERIFY(source.save(pngPath, "PNG"));

        const QImage thumb = fileThumbnailForLocalFile(pngPath, 96);
        QVERIFY(!thumb.isNull());
        QVERIFY(thumb.width() > 0 && thumb.width() <= 96);
        QVERIFY(thumb.height() > 0 && thumb.height() <= 96);

        // Missing or non-thumbnail file falls back to the system icon.
        const QImage fallback = fileThumbnailForLocalFile(dir.filePath(u"missing.zzznosuchext123"_s), 64);
        QVERIFY(!fallback.isNull());
        QVERIFY(fallback.width() > 0 && fallback.width() <= 64);

        FileIconProvider provider;
        const QUrl url = fileThumbnailUrl(u"sample.png"_s, pngPath, 42);
        std::unique_ptr<QQuickImageResponse> response(provider.requestImageResponse(providerIdOf(url), QSize(96, 96)));
        QSignalSpy done(response.get(), &QQuickImageResponse::finished);
        QTRY_COMPARE(done.size(), 1);
        const std::unique_ptr<QQuickTextureFactory> factory(response->textureFactory());
        QVERIFY(factory);
        QVERIFY(factory->textureSize().width() > 0 && factory->textureSize().width() <= 96);
    }
#endif
};

QTEST_MAIN(FileIconTest)
#include "file_icon_test.moc"
