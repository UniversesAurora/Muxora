// Time to draw a frame of a large terminal, and how fast it takes output.
// Draws into a texture, so that neither a display nor its refresh rate has a
// say. Prints JSON.
#include <terminal_view/terminal_view.hpp>

#include <QElapsedTimer>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQuickGraphicsDevice>
#include <QQuickRenderControl>
#include <QQuickRenderTarget>
#include <QQuickWindow>
#include <QThread>
#include <algorithm>
#include <cstdio>
#include <rhi/qrhi.h>
#include <vector>

using namespace terminal_core;
using terminal_view::TerminalView;

namespace {

constexpr int frames = 600;

class Stage {
public:
    explicit Stage(const QSize& size)
        : window_(&control_)
        , view_(window_.contentItem())
    {
        window_.setGeometry({{0, 0}, size});
        window_.contentItem()->setSize(size);
        QFont font(QStringLiteral("Cascadia Mono"));
        font.setPointSizeF(10);
        view_.setFont(font);
        view_.setSize(size);
        control_.initialize();
        QRhi* rhi = control_.rhi();
        texture_.reset(rhi->newTexture(QRhiTexture::RGBA8, size, 1,
                                       QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource));
        texture_->create();
        stencil_.reset(rhi->newRenderBuffer(QRhiRenderBuffer::DepthStencil, size));
        stencil_->create();
        QRhiTextureRenderTargetDescription description{QRhiColorAttachment(texture_.get())};
        description.setDepthStencilBuffer(stencil_.get());
        target_.reset(rhi->newTextureRenderTarget(description));
        pass_.reset(target_->newCompatibleRenderPassDescriptor());
        target_->setRenderPassDescriptor(pass_.get());
        target_->create();
        window_.setRenderTarget(QQuickRenderTarget::fromRhiRenderTarget(target_.get()));
        terminal_ = std::make_shared<SharedTerminal>(Options{});
        view_.setTerminal(terminal_);
    }

    ~Stage()
    {
        view_.setTerminal(nullptr);
        control_.invalidate();
    }

    // Milliseconds from the change to the finished commands. Waiting for the
    // graphics card is left out: that is not time anything else waits for.
    double drawFrame()
    {
        QElapsedTimer timer;
        timer.start();
        QCoreApplication::processEvents();
        control_.polishItems();
        control_.beginFrame();
        control_.sync();
        control_.render();
        control_.endFrame();
        return double(timer.nsecsElapsed()) / 1e6;
    }

    QImage image()
    {
        QImage result;
        drawFrame();
        control_.beginFrame();
        control_.sync();
        control_.render();
        QRhiReadbackResult read;
        QRhiResourceUpdateBatch* batch = control_.rhi()->nextResourceUpdateBatch();
        batch->readBackTexture({texture_.get()}, &read);
        control_.commandBuffer()->resourceUpdate(batch);
        control_.endFrame();
        control_.rhi()->finish();
        const QImage view(reinterpret_cast<const uchar*>(read.data.constData()), read.pixelSize.width(),
                          read.pixelSize.height(), QImage::Format_RGBA8888_Premultiplied);
        return view.copy();
    }

    SharedTerminal& terminal() { return *terminal_; }
    const Size& grid() const { return view_.gridSize(); }

private:
    QQuickRenderControl control_;
    QQuickWindow window_;
    std::unique_ptr<QRhiTexture> texture_;
    std::unique_ptr<QRhiRenderBuffer> stencil_;
    std::unique_ptr<QRhiTextureRenderTarget> target_;
    std::unique_ptr<QRhiRenderPassDescriptor> pass_;
    std::shared_ptr<SharedTerminal> terminal_;
    TerminalView view_;
};

// Text as compilers and listings print it, some of it in colour.
QByteArray line(int number, int columns)
{
    static const QByteArray words = "drwxr-xr-x build target compiling src/terminal.cpp warning: unused 0x7ffe ";
    QByteArray text = "\x1b[3" + QByteArray::number(1 + number % 6) + "m" + QByteArray::number(number) + "\x1b[0m ";
    int written = 8;
    for (int i = number; written < columns - 1; ++i, ++written) {
        if (i % 24 == 0)
            text += "\x1b[38;5;" + QByteArray::number(16 + i % 200) + "m";
        text += words.at(i % words.size());
    }
    return text;
}

QJsonObject summary(std::vector<double> times)
{
    std::sort(times.begin(), times.end());
    const auto at = [&](double part) { return times[size_t(double(times.size() - 1) * part)]; };
    return {{"p50Ms", at(0.5)}, {"p95Ms", at(0.95)}, {"maxMs", times.back()}};
}

} // namespace

int main(int argc, char* argv[])
{
    QGuiApplication application(argc, argv);
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Direct3D11);
    Stage stage({1920, 1080});
    const Size grid = stage.grid();
    QJsonObject report{{"columns", grid.columns}, {"rows", grid.rows}};
    int number = 0;
    const auto page = [&] {
        QByteArray text = "\x1b[H";
        for (int row = 0; row < grid.rows; ++row)
            text += line(++number * 7, grid.columns) + (row + 1 < grid.rows ? "\r\n" : "");
        return text;
    };
    const auto measure = [&](const char* name, auto change) {
        stage.terminal().write(page());
        for (int i = 0; i < 20; ++i)
            stage.drawFrame();
        std::vector<double> times;
        for (int i = 0; i < frames; ++i) {
            stage.terminal().write(change(i));
            times.push_back(stage.drawFrame());
        }
        report[QLatin1String(name)] = summary(std::move(times));
    };

    measure("wholeScreen", [&](int) { return page(); });
    measure("scrolledLine", [&](int) { return "\r\n" + line(++number * 7, grid.columns); });
    measure("typedCharacter", [&](int i) { return i % 100 ? QByteArray("x") : QByteArray("\r\x1b[K"); });
    if (argc > 1)
        stage.image().save(QString::fromLocal8Bit(argv[1]));

    // A flood from another thread while frames are drawn one after another.
    QByteArray block;
    while (block.size() < 64 * 1024)
        block += line(++number * 7, grid.columns) + "\r\n";
    constexpr int blocks = 8000;
    qint64 writing = 0;
    const std::unique_ptr<QThread> writer(QThread::create([&] {
        QElapsedTimer timer;
        timer.start();
        for (int i = 0; i < blocks; ++i)
            stage.terminal().write(block);
        writing = timer.nsecsElapsed();
    }));
    std::vector<double> times;
    writer->start();
    while (!writer->isFinished()) {
        times.push_back(stage.drawFrame());
        QThread::usleep(6000); // About 144 frames per second.
    }
    writer->wait();
    QJsonObject flood = summary(std::move(times));
    flood["megabytesPerSecond"] = double(block.size()) * blocks / 1e6 / (double(writing) / 1e9);
    report["flood"] = flood;

    std::puts(QJsonDocument(report).toJson().constData());
    return 0;
}
